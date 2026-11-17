# -*- coding: utf-8 -*-
"""tools/tune.py —— 一条命令跑一轮「改数值 → 全对阵矩阵 → 每角色边际」，也能自动调平。

为什么要有它：手工调平衡的时间不在矩阵（96 seed 一轮单进程 35 秒），而在
「改十几个 character.json + 跑 + 读表 + 算斜率」。这个脚本把这一段压成一次调用。

用法（在仓库根跑，PowerShell）：

    # 只测当前内容（基线）
    python tools/tune.py --baseline

    # 绝对值：把巨像血量改成 316，猎手改成 128
    python tools/tune.py --hp "colossus=316,hunter=128"

    # 相对值：在现有数值上 -5% / +3%
    python tools/tune.py --hp "hunter=-5%,lumen=+8%"

    # 技能里的数值（路径相对 content/，点号取嵌套键，叶子必须唯一）
    python tools/tune.py --set "skills/ground-slam.json:slam.damage=24"

    # 自动调平：自己找每个角色的 maxHp，把边际压到 50% 附近
    python tools/tune.py --auto

    # 收尾复核
    python tools/tune.py --baseline --seeds 384 --shard 8

增量：只改 `maxHp` 时，只有「阵容里含这个角色」的 25 个格要重跑（2 400 局，约 1.5 秒），
其余格直接复用上一轮的结果（同 seed 同内容 = 同一场球）。判据是「内容指纹」——
把所有 `character.json` 的 `maxHp` 抹掉后算哈希；指纹一致才复用，改了技能/地图就自动跑全量。

输出：每角色边际（两个顺序合并、平局算半胜、不含镜像）、与上一轮的差、镜像胜率、当前血量；
历史追加到 build/winrate/tune/history.csv。
"""

import argparse
import hashlib
import json
import os
import pathlib
import re
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXE = ROOT / 'build' / 'bin' / 'orbduel_tournament.exe'
WORK = ROOT / 'build' / 'winrate' / 'tune'
HISTORY = WORK / 'history.csv'
CACHE = WORK / 'cache-rows.jsonl'
CACHE_META = WORK / 'cache-meta.json'
HP_RE = re.compile(r'"maxHp":\s*([0-9.]+)')
HP_MIN = 90.0
HP_MAX = 400.0

# 明明能赢、改数值时不该被翻掉的老克制（赢家>输家=底线胜率）。自动调参遇到「跌破底线」
# 的候选直接丢弃；手工调参不检查，只在这张表里记着为什么这么配。
PROTECTED = [
    ('hunter', 'leeches', 60.0),
    ('leeches', 'judge', 60.0),
    ('bastion', 'judge', 60.0),
    ('lumen', 'judge', 60.0),
    ('judge', 'urchin', 60.0),
    ('plague', 'leeches', 60.0),
    ('urchin', 'leeches', 60.0),
    ('bastion', 'singularity', 60.0),
    ('leeches', 'prism', 60.0),
    ('cryo', 'leeches', 60.0),
    ('lumen', 'singularity', 60.0),
    ('judge', 'hunter', 60.0),
    ('magma', 'bastion', 60.0),
]


def die(message):
    sys.exit(message)


def hp_of(cid):
    path = ROOT / 'content' / 'characters' / cid / 'character.json'
    return float(HP_RE.findall(path.read_text(encoding='utf-8'))[0])


def all_chars():
    """内容包实际加载的角色（和采集器的 --list 一致，hidden 的不算）。"""
    try:
        out = subprocess.run([str(EXE), '--list'], cwd=ROOT, capture_output=True,
                             text=True, timeout=60).stdout
        for line in out.splitlines():
            if line.startswith('characters ('):
                return line.split(':', 1)[1].split()
    except Exception:
        pass
    root = ROOT / 'content' / 'characters'
    return sorted(path.name for path in root.iterdir()
                  if (path / 'character.json').is_file())


def shape_fingerprint():
    """content 的指纹，但把所有 maxHp 抹掉：只有这个一致，才敢复用上一轮的胜负。"""
    digest = hashlib.sha1()
    for path in sorted((ROOT / 'content').rglob('*')):
        if not path.is_file():
            continue
        rel = path.relative_to(ROOT / 'content').as_posix()
        data = path.read_bytes()
        if path.name == 'character.json' and path.parent.parent.name == 'characters':
            data = HP_RE.sub('"maxHp": 0', data.decode('utf-8')).encode('utf-8')
        digest.update(rel.encode('utf-8'))
        digest.update(b'\0')
        digest.update(data)
    return digest.hexdigest()


def parse_value(text):
    """'316' -> ('abs', 316.0)；'-5%' -> ('rel', -0.05)。"""
    text = text.strip()
    if text.endswith('%'):
        return 'rel', float(text[:-1]) / 100.0
    return 'abs', float(text)


def patch_number(path, pattern, new_value, label):
    """只替换一个数字，不重新序列化 JSON（保住原来的排版和中文）。"""
    body = path.read_text(encoding='utf-8')
    found = pattern.findall(body)
    if len(found) != 1:
        die(f'{path.relative_to(ROOT)}: {label} 命中 {len(found)} 处，拒绝盲改')
    body = pattern.sub(lambda m: m.group(0).replace(m.group(1), f'{new_value:.1f}'), body)
    path.write_text(body, encoding='utf-8')


def set_hp(cid, value):
    path = ROOT / 'content' / 'characters' / cid / 'character.json'
    patch_number(path, HP_RE, value, 'maxHp')


def apply_hp(spec):
    changes = []
    for item in spec.split(','):
        item = item.strip()
        if not item:
            continue
        if '=' not in item:
            die(f'--hp 的每一项要写成 id=数值，收到 {item!r}')
        cid, raw = item.split('=', 1)
        cid = cid.strip()
        old = hp_of(cid)
        kind, value = parse_value(raw)
        new = value if kind == 'abs' else old * (1.0 + value)
        set_hp(cid, new)
        changes.append((cid, old, new))
    return changes


def apply_set(spec):
    changes = []
    for item in spec.split(','):
        item = item.strip()
        if not item:
            continue
        if '=' not in item or ':' not in item:
            die(f'--set 要写成 路径:键=数值，收到 {item!r}')
        where, raw = item.split('=', 1)
        rel, key = where.rsplit(':', 1)
        path = ROOT / 'content' / rel
        if not path.is_file():
            die(f'找不到文件 {rel}')
        leaf = key.split('.')[-1]
        pattern = re.compile(rf'"{re.escape(leaf)}":\s*([0-9.]+)')
        old = float(pattern.findall(path.read_text(encoding='utf-8'))[0])
        kind, value = parse_value(raw)
        new = value if kind == 'abs' else old * (1.0 + value)
        patch_number(path, pattern, new, leaf)
        changes.append((f'{rel}:{key}', old, new))
    return changes


def run_tournament(seeds, shards, only=None):
    """并行跑 N 个分片，返回 (逐局行, 用时秒, 输出路径)。"""
    WORK.mkdir(parents=True, exist_ok=True)
    outs = []
    procs = []
    start = time.time()
    for i in range(shards):
        out = WORK / f'shard-{i}.jsonl'
        outs.append(out)
        cmd = [str(EXE), '--mode', '1v1', '--seeds', str(seeds),
               '--shard', f'{i}/{shards}', '--out', str(out)]
        if only:
            cmd += ['--only', only]
        procs.append(subprocess.Popen(cmd, cwd=ROOT,
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    codes = [proc.wait() for proc in procs]
    if any(code != 0 for code in codes):
        die(f'采集器退出码 {codes}（先确认 {EXE.name} 存在且内容能加载）')
    rows = []
    for out in outs:
        for line in out.read_text(encoding='utf-8').splitlines():
            if line.startswith('{'):
                row = json.loads(line)
                if row.get('kind') == 'row':
                    rows.append(row)
        out.unlink(missing_ok=True)
    return rows, time.time() - start


def margins(rows):
    """{角色: (胜率%, 局数, 镜像胜率%)}；口径同 tournament_report.py。"""
    win, total, mwin, mtotal = {}, {}, {}, {}
    for row in rows:
        if not row.get('finished'):
            continue
        a, b = row['lineup']
        score = 0.5 if row['draw'] else (1.0 if row['winner'] == 0 else 0.0)
        if a == b:
            mwin[a] = mwin.get(a, 0.0) + score
            mtotal[a] = mtotal.get(a, 0) + 1
            continue
        win[a] = win.get(a, 0.0) + score
        total[a] = total.get(a, 0) + 1
        win[b] = win.get(b, 0.0) + (1.0 - score)
        total[b] = total.get(b, 0) + 1
    result = {}
    for name in total:
        mirror = 100.0 * mwin[name] / mtotal[name] if mtotal.get(name) else None
        result[name] = (100.0 * win[name] / total[name], total[name], mirror)
    return result


def pair_margin(rows, winner, loser):
    """先手视角合并两个顺序后 winner 的胜率。"""
    score, games = 0.0, 0
    for row in rows:
        if not row.get('finished'):
            continue
        a, b = row['lineup']
        if {a, b} != {winner, loser}:
            continue
        point = 0.5 if row['draw'] else (1.0 if row['winner'] == 0 else 0.0)
        score += point if a == winner else 1.0 - point
        games += 1
    return (100.0 * score / games) if games else None


def objective(rows):
    """(平方偏差和, 最大偏差, 违反的克制数)。用平方和当目标，避免「压掉最大的那个、把别人推远」。"""
    result = margins(rows)
    devs = [win - 50.0 for win, _, _ in result.values()]
    sse = sum(value * value for value in devs)
    worst = max(abs(value) for value in devs)
    broken = 0
    for winner, loser, floor in PROTECTED:
        value = pair_margin(rows, winner, loser)
        if value is not None and value < floor:
            broken += 1
    return sse, worst, broken


def cache_ok(seeds, chars):
    if not CACHE.is_file() or not CACHE_META.is_file():
        return False
    meta = json.loads(CACHE_META.read_text(encoding='utf-8'))
    return (meta.get('shape') == shape_fingerprint() and meta.get('seeds') == seeds
            and meta.get('chars') == sorted(chars))


def load_cache():
    rows = []
    for line in CACHE.read_text(encoding='utf-8').splitlines():
        if line.startswith('{'):
            rows.append(json.loads(line))
    return rows


def save_cache(rows, seeds, chars):
    WORK.mkdir(parents=True, exist_ok=True)
    with CACHE.open('w', encoding='utf-8') as handle:
        for row in rows:
            handle.write(json.dumps(row, ensure_ascii=False) + '\n')
    CACHE_META.write_text(json.dumps({'shape': shape_fingerprint(), 'seeds': seeds,
                                      'chars': sorted(chars)}), encoding='utf-8')


def refresh(rows, cid, seeds, shards):
    """只重跑涉及 cid 的格，替换进 rows（就地返回新列表）。"""
    fresh, _ = run_tournament(seeds, shards, only=cid)
    if not fresh:
        die(f'--only {cid} 没跑出任何对局')
    kept = [row for row in rows if cid not in row['lineup']]
    return kept + fresh


def table(result, last, chars):
    print(f'{"角色":<12}{"胜率":>7}{"与上轮":>8}{"镜像":>7}{"局数":>7}{"血量":>8}')
    for name in chars:
        win, count, mirror = result[name]
        delta = f'{win - last[name]:+.1f}' if name in last else '—'
        mirror_text = '—' if mirror is None else f'{mirror:.0f}%'
        print(f'{name:<12}{win:>6.1f}%{delta:>8}{mirror_text:>7}{count:>7}{hp_of(name):>8.0f}')


def save_history(result, seeds, shards, chars):
    WORK.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime('%Y%m%d-%H%M%S')
    new = not HISTORY.is_file()
    with HISTORY.open('a', encoding='utf-8', newline='') as handle:
        import csv
        writer = csv.writer(handle)
        if new:
            writer.writerow(['run', 'seeds', 'shards', 'char', 'win', 'mirror', 'maxHp'])
        for name in chars:
            win, _, mirror = result[name]
            writer.writerow([stamp, seeds, shards, name, f'{win:.1f}',
                             '' if mirror is None else f'{mirror:.1f}', f'{hp_of(name):.1f}'])
    return stamp


def auto(args, chars, last):
    """坐标下降：一次只动一个角色的血量，±step，接受变好的、否则回退；整轮无进展就 halve。"""
    if cache_ok(args.seeds, chars):
        rows = load_cache()
        print('复用缓存（同一份内容指纹）')
    else:
        rows, seconds = run_tournament(args.seeds, args.shard)
        print(f'全量基线 {len(rows)} 局 / {seconds:.1f}s')
        save_cache(rows, args.seeds, chars)

    best_sse, best_dev, broken = objective(rows)
    print(f'起始：最大偏差 {best_dev:.1f}pp，平方和 {best_sse:.0f}，违反克制 {broken} 条')
    if broken:
        print('注意：当前状态就有克制跌破底线，自动调参只会在「不恶化」的方向走')

    step = args.step
    evals = 0
    start = time.time()
    while step >= 0.01 and evals < args.max_evals and best_dev > args.tolerance:
        improved = False
        current = margins(rows)
        order = sorted(chars, key=lambda c: -abs(current[c][0] - 50.0))
        for cid in order:
            dev = abs(current[cid][0] - 50.0)
            if dev <= args.tolerance:
                continue
            for sign in (1.0, -1.0):
                if evals >= args.max_evals:
                    break
                base = hp_of(cid)
                trial = base * (1.0 + sign * step)
                if trial < HP_MIN or trial > HP_MAX:
                    continue
                set_hp(cid, trial)
                fresh_rows = refresh(rows, cid, args.seeds, args.shard)
                evals += 1
                trial_sse, trial_dev, trial_broken = objective(fresh_rows)
                better = trial_sse < best_sse - 1e-9 and trial_broken <= broken
                if better:
                    rows = fresh_rows
                    best_sse, best_dev, broken = trial_sse, trial_dev, trial_broken
                    improved = True
                    print(f'  {cid:<12} {base:6.1f} -> {trial:6.1f}  最大偏差 {best_dev:4.1f}pp')
                    break
                set_hp(cid, base)
        if not improved:
            step *= 0.5
        save_cache(rows, args.seeds, chars)
        print(f'  一轮结束：step={step * 100:.1f}%  最大偏差={best_dev:.1f}pp  '
              f'评估={evals}  {time.time() - start:.0f}s')
    return rows, best_dev, evals


def main():
    parser = argparse.ArgumentParser(description='一轮改数值 + 跑 1v1 全对阵 + 打印边际')
    parser.add_argument('--hp', default='', help='id=数值，逗号分隔；数值可写 -5%% 表示相对')
    parser.add_argument('--set', default='', help='content 相对路径:键=数值，逗号分隔')
    parser.add_argument('--baseline', action='store_true', help='不改任何数值，只测当前内容')
    parser.add_argument('--auto', action='store_true', help='自动找血量，把边际压到 50%% 附近')
    parser.add_argument('--seeds', type=int, default=96, help='每格局数，默认 96')
    parser.add_argument('--shard', type=int, default=0, help='并行分片数，默认按 CPU 核数（最多 6）')
    parser.add_argument('--tolerance', type=float, default=1.5, help='自动模式的目标精度（pp），默认 1.5')
    parser.add_argument('--step', type=float, default=0.06, help='自动模式初始步长，默认 6%%')
    parser.add_argument('--max-evals', type=int, default=200, help='自动模式最多评估几次，默认 200')
    args = parser.parse_args()

    if not EXE.is_file():
        die(f'找不到 {EXE}，先 .\\build.ps1 -SkipRun 或 cmake --build build --target orbduel_tournament')
    if not (args.baseline or args.auto or args.hp or args.set):
        die('要么 --baseline / --auto，要么给 --hp / --set')
    if args.shard <= 0:
        args.shard = min(6, os.cpu_count() or 1)

    chars = all_chars()
    last = {}
    if HISTORY.is_file():
        import csv
        runs = {}
        with HISTORY.open(encoding='utf-8', newline='') as handle:
            for row in csv.DictReader(handle):
                runs.setdefault(row['run'], {})[row['char']] = float(row['win'])
        if runs:
            last = runs[sorted(runs)[-1]]

    if args.auto:
        rows, dev, evals = auto(args, chars, last)
        print()
        table(margins(rows), last, chars)
        print(f'\n自动调参结束：最大偏差 {dev:.1f}pp，评估 {evals} 次')
        save_history(margins(rows), args.seeds, args.shard, chars)
        return 0

    changes = []
    if args.hp:
        changes += apply_hp(args.hp)
    if args.set:
        changes += apply_set(args.set)

    changed = [c for c, _, _ in changes if c in chars]
    if changed and cache_ok(args.seeds, chars):
        rows = load_cache()
        start = time.time()
        for cid in changed:
            rows = refresh(rows, cid, args.seeds, args.shard)
        seconds = time.time() - start
        print(f'增量：只重跑 {", ".join(changed)} 的格，{seconds:.1f}s（缓存里共 {len(rows)} 局）')
    else:
        rows, seconds = run_tournament(args.seeds, args.shard)
        print(f'全量：{len(rows)} 局 / {seconds:.1f}s / {args.shard} 片')
    save_cache(rows, args.seeds, chars)

    result = margins(rows)
    table(result, last, chars)
    lo = min(v[0] for v in result.values())
    hi = max(v[0] for v in result.values())
    print(f'\n范围 {lo:.1f}% ~ {hi:.1f}%')
    if changes:
        print('改动：')
        for label, old, new in changes:
            print(f'  {label:<28} {old:.1f} -> {new:.1f}')
    stamp = save_history(result, args.seeds, args.shard, chars)
    print(f'历史追加到 {HISTORY.relative_to(ROOT)}（run={stamp}）')
    return 0


if __name__ == '__main__':
    sys.exit(main())
