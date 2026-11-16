#!/usr/bin/env python3
# tools/tournament_report.py —— 读 tools/tournament 产出的 JSONL，出胜率表与对账结果。
#
# 用法（工作目录是仓库根）：
#   python tools/tournament_report.py                        # 最新一份 build/winrate/*/rows.jsonl
#   python tools/tournament_report.py --rows build/winrate/<hash>/rows.jsonl
#   python tools/tournament_report.py --verify 20            # 抽 20 局和 orbduel.exe --headless 对账
#
# 只读 JSONL，不重跑对局；对账模式才会起 orbduel.exe 子进程。
# 不引第三方库：统计量（Wilson / bootstrap）都在这里手写。

import argparse
import glob
import json
import math
import os
import pathlib
import random
import re
import subprocess
import sys

EXE = pathlib.Path("build/bin/orbduel.exe")


# ---------------------------------------------------------------------------
# 读数据
# ---------------------------------------------------------------------------
def load_rows(path):
    meta = None
    rows = []
    with open(path, "r", encoding="utf-8") as stream:
        for line in stream:
            line = line.strip()
            if not line:
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError:
                continue  # 上次被中断，最后一行可能写了一半
            if obj.get("kind") == "meta":
                meta = obj
            elif obj.get("kind") == "row":
                rows.append(obj)
    return meta, rows


def newest_rows():
    files = glob.glob("build/winrate/**/rows.jsonl", recursive=True)
    if not files:
        return None
    return max(files, key=lambda p: os.path.getmtime(p))


def winner_char(row):
    """这一局谁赢了：返回角色 id / None（平局）。未打完由调用方先过滤。"""
    winner = row.get("winner")
    if winner is None or winner < 0:
        return None
    return row["lineup"][winner]


# ---------------------------------------------------------------------------
# 统计
# ---------------------------------------------------------------------------
def wilson(wins, n, z=1.96):
    if n <= 0:
        return (0.0, 0.0)
    p = wins / n
    d = 1.0 + z * z / n
    c = p + z * z / (2 * n)
    r = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n))
    return ((c - r) / d * 100.0, (c + r) / d * 100.0)


def bootstrap_ci(by_seed, seeds, reps=2000):
    """按 seed 重采样：同一颗种子跑过的所有格子一起进出，保留格子之间的相关性。"""
    if not seeds or reps <= 0:
        return (0.0, 0.0)
    rng = random.Random(20261116)
    stats = []
    for _ in range(reps):
        wins = 0.0
        played = 0
        for _ in range(len(seeds)):
            seed = seeds[rng.randrange(len(seeds))]
            win, count = by_seed.get(seed, (0.0, 0))
            wins += win
            played += count
        if played > 0:
            stats.append(wins / played * 100.0)
    if not stats:
        return (0.0, 0.0)
    stats.sort()
    lo = stats[max(0, int(0.025 * len(stats)))]
    hi = stats[min(len(stats) - 1, int(0.975 * len(stats)))]
    return (lo, hi)


def fmt_pct(value):
    return f"{value:.1f}%"


# ---------------------------------------------------------------------------
# 1v1
# ---------------------------------------------------------------------------
def collect_1v1(rows, excluded):
    """返回 (格局, 每角色 by_seed)。格局键 = (先手, 对手)。

    excluded 里的角色仍然出现在矩阵里，但不进「每角色边际」——
    木人桩没有伤害源、1000 血，和它对局基本等于判别人输，混进边际会把所有人拉平。
    """
    cells = {}
    per_char = {}
    for char in {c for row in rows for c in row["lineup"]}:
        per_char[char] = {}
    for row in rows:
        if row["mode"] != "1v1" or not row["finished"]:
            continue
        left, right = row["lineup"][0], row["lineup"][1]
        seed = row["seed"]
        if row["draw"]:
            left_win = 0.5
        else:
            left_win = 1.0 if row["winner"] == 0 else 0.0
        cells.setdefault((left, right), []).append(left_win)
        if left != right and left not in excluded and right not in excluded:
            for char, win in ((left, left_win), (right, 1.0 - left_win)):
                slot = per_char.setdefault(char, {}).setdefault(seed, [0.0, 0])
                slot[0] += win
                slot[1] += 1
    return cells, per_char


def report_1v1(matrix, per_char, chars, seeds, boot_reps, excluded):
    if not chars:
        return
    print("\n## 1v1 矩阵（行 = 先手，数字 = 行的胜率；平局算半胜，不含镜像）\n")
    print("| 先手 \\ 对手 | " + " | ".join(chars) + " |")
    print("|" + "---|" * (len(chars) + 1))
    for left in chars:
        cells = []
        for right in chars:
            if left == right:
                cells.append("—")
                continue
            values = matrix.get((left, right))
            if not values:
                cells.append("·")
                continue
            cells.append(f"{sum(values) / len(values) * 100.0:.1f}%")
        print(f"| **{left}** | " + " | ".join(cells) + " |")

    # 边序偏置 + 镜像校验
    left_wins = 0.0
    left_n = 0
    for (left, right), values in matrix.items():
        if left == right:
            continue
        left_wins += sum(values)
        left_n += len(values)
    print(f"\n先手总体胜率（含平局折半）：{left_wins / max(1, left_n) * 100.0:.1f}%  n={left_n}")

    mirrors = {k: v for k, v in matrix.items() if k[0] == k[1]}
    if mirrors:
        parts = []
        for (char, _), values in sorted(mirrors.items()):
            lo, hi = wilson(sum(values), len(values))
            parts.append(f"{char} {sum(values) / len(values) * 100.0:.1f}% [{lo:.1f}, {hi:.1f}]")
        print("镜像格（应≈50%）：" + "；".join(parts))

    print("\n## 每角色边际（1v1，两个顺序合并）\n")
    if excluded:
        print(f"> 已排除：{', '.join(sorted(excluded))} 参与的对局（矩阵里仍然显示）。\n")
    print("| 角色 | 胜率 | 95% Wilson | 95% bootstrap(按 seed) | n |")
    print("|---|---|---|---|---|")
    for char in chars:
        if char in excluded:
            continue
        by_seed = per_char.get(char, {})
        total_win = sum(win for win, _ in by_seed.values())
        total_n = sum(count for _, count in by_seed.values())
        lo, hi = wilson(total_win, total_n)
        blo, bhi = bootstrap_ci(by_seed, seeds, boot_reps)
        print(f"| {char} | {fmt_pct(total_win / max(1, total_n) * 100.0)} | "
              f"[{lo:.1f}, {hi:.1f}] | [{blo:.1f}, {bhi:.1f}] | {total_n} |")
    print("\n> 区间不重叠才有资格说「谁强于谁」；15 组对位同时比较，别拿 1~2% 的差当结论。")


# ---------------------------------------------------------------------------
# FFA
# ---------------------------------------------------------------------------
def collect_ffa(rows, excluded):
    """返回 (每阵容, 每角色 by (k, seed))。

    阵容表里所有组合都留着（看得见木人桩有多强），但含 excluded 的阵容不参与
    「每角色边际」—— 否则 1/k 的基线就不成立了。
    """
    lineups = {}
    per_char = {}
    for row in rows:
        if row["mode"] != "ffa" or not row["finished"]:
            continue
        members = tuple(sorted(row["lineup"]))
        k = len(members)
        seed = row["seed"]
        winner = winner_char(row)
        bucket = lineups.setdefault(members, {"n": 0, "draws": 0, "seconds": 0.0, "wins": {}})
        bucket["n"] += 1
        bucket["seconds"] += row["seconds"]
        if row["draw"]:
            bucket["draws"] += 1
        if set(members) & excluded:
            continue
        for member in members:
            won = 0.0
            if row["draw"]:
                won = 0.5
            elif member == winner:
                won = 1.0
            slot = per_char.setdefault((k, member), {}).setdefault(seed, [0.0, 0])
            slot[0] += won
            slot[1] += 1
            if member == winner:
                bucket["wins"][member] = bucket["wins"].get(member, 0) + 1
    return lineups, per_char


def report_ffa(lineups, per_char, seeds, boot_reps, exclude):
    if not lineups:
        return
    sizes = sorted({len(members) for members in lineups})
    print("\n## FFA 每套阵容（胜率 = 该角色在这套阵容里夺冠的概率）\n")
    for size in sizes:
        subset = {m: v for m, v in lineups.items() if len(m) == size}
        print(f"\n### {size} 人局（{len(subset)} 套，基线 {100.0 / size:.1f}%）\n")
        members = sorted({c for lineup in subset for c in lineup})
        print("| 阵容 | n | 平局 | 平均时长 | " + " | ".join(members) + " |")
        print("|---|---|---|---|" + "---|" * len(members))
        for lineup in sorted(subset):
            bucket = subset[lineup]
            n = bucket["n"]
            cells = []
            for member in members:
                if member not in lineup:
                    cells.append("·")
                    continue
                wins = bucket["wins"].get(member, 0)
                cells.append(f"{wins / max(1, n) * 100.0:.0f}%")
            print(f"| {'+'.join(lineup)} | {n} | {bucket['draws']} | "
                  f"{bucket['seconds'] / max(1, n):.0f}s | " + " | ".join(cells) + " |")

    print("\n## FFA 每角色边际（按人数分层；含被排除角色的阵容已剔除，基线 1/k 才成立）\n")
    print("| k | 角色 | 胜率 | 基线 | 超出 | 95% Wilson | n |")
    print("|---|---|---|---|---|---|---|")
    for (k, char), by_seed in sorted(per_char.items()):
        if char in exclude:
            continue
        total_win = sum(w for w, _ in by_seed.values())
        total_n = sum(c for _, c in by_seed.values())
        lo, hi = wilson(total_win, total_n)
        baseline = 100.0 / k
        print(f"| {k} | {char} | {fmt_pct(total_win / max(1, total_n) * 100.0)} | "
              f"{baseline:.1f}% | {total_win / max(1, total_n) * 100.0 - baseline:+.1f}pp | "
              f"[{lo:.1f}, {hi:.1f}] | {total_n} |")
    excluded = sorted(exclude)
    if excluded:
        print(f"\n> 已从「每角色边际」里排除：{', '.join(excluded)}（它们不参与总胜率）。"
              f"需要看它们的格用 --include-dummy。")


# ---------------------------------------------------------------------------
# 对账：同一颗种子，采集器 vs orbduel --headless
# ---------------------------------------------------------------------------
WIN_RE = re.compile(r"round\.end winner=(draw|P(\d+)\()")
TIME_RE = re.compile(r"t=([\d.]+)s")
FINISH_RE = re.compile(r"run finished: phase=(\d+)")
LIST_RE = re.compile(r"^characters\s*\(\d+\):(.*)$")


def pack_order():
    try:
        out = subprocess.run([str(EXE), "--list"], capture_output=True, text=True,
                             encoding="utf-8", errors="replace", timeout=60).stdout
    except Exception:
        return []
    for line in out.splitlines():
        match = LIST_RE.match(line)
        if match:
            return match.group(1).split()
    return []


def run_headless(row, cap, speed):
    cmd = [str(EXE), "--headless", "--speed", str(speed), "--seconds", str(int(cap)),
           "--seed", str(row["seed"])]
    if row["mode"] == "1v1":
        cmd += ["--char", row["lineup"][0], "--enemy", row["lineup"][1]]
    else:
        cmd += ["--ffa", str(len(row["lineup"])), "--char", row["lineup"][0],
                "--enemy", row["lineup"][1]]
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                          errors="replace", timeout=300)
    text = proc.stdout
    winner = None
    seconds = None
    finished = False
    for line in text.splitlines():
        match = WIN_RE.search(line)
        if match:
            winner = -1 if match.group(1) == "draw" else int(match.group(2))
            time_match = TIME_RE.search(line)
            if time_match:
                seconds = float(time_match.group(1))
        if FINISH_RE.search(line):
            finished = True
    return {"winner": winner, "seconds": seconds, "finished": finished, "cmd": cmd}


def verify(rows, args, meta):
    order = pack_order()
    if not order:
        sys.exit("拿不到内容包角色顺序（先确认 build/bin/orbduel.exe 存在）")
    settings = pathlib.Path(os.environ.get("LOCALAPPDATA", "")) / "OrbDuel" / "events.json"
    if settings.is_file() or pathlib.Path("user/events.json").is_file():
        print(f"注意：{settings} 存在。--headless 会读它，采集器不会；"
              f"对账前最好把它挪开，否则两边的事件设置不同。\n")
    cap = (meta or {}).get("config", {}).get("cap", 180)

    picks = []
    for row in rows:
        if not row["finished"]:
            continue
        if row["mode"] == "ffa":
            lineup = row["lineup"]
            if list(lineup) != order[:len(lineup)]:
                continue  # 只有「内容包顺序前缀」的阵容能用 CLI 复现
        picks.append(row)
        if len(picks) >= args.verify:
            break
    if not picks:
        sys.exit("没有可对账的局（1v1 任意；FFA 需要阵容正好是内容包顺序前缀）")

    failures = 0
    for row in picks:
        expected_winner = row.get("winner")
        actual = run_headless(row, cap, args.speed)
        problems = []
        if actual["winner"] != expected_winner:
            problems.append(f"winner 采集器={expected_winner} exe={actual['winner']}")
        if not actual["finished"]:
            problems.append("exe 没打完")
        if actual["seconds"] is not None and abs(actual["seconds"] - row["seconds"]) > 0.2:
            problems.append(f"时长 采集器={row['seconds']} exe={actual['seconds']}")
        label = f"{row['mode']} {'+'.join(row['lineup'])} seed={row['seed']}"
        if problems:
            failures += 1
            print(f"FAIL {label}: " + "; ".join(problems))
        else:
            print(f"ok   {label}  winner={expected_winner}  {row['seconds']}s")
    print(f"\n对账 {len(picks) - failures}/{len(picks)} 通过")
    return 0 if failures == 0 else 1


# ---------------------------------------------------------------------------
# 入口
# ---------------------------------------------------------------------------
def main():
    parser = argparse.ArgumentParser(description="读 tools/tournament 的 JSONL 出胜率表")
    parser.add_argument("--rows", default=None, help="rows.jsonl；默认取 build/winrate 下最新的")
    parser.add_argument("--boot", type=int, default=2000, help="bootstrap 次数，0 = 不算")
    parser.add_argument("--include-dummy", action="store_true", help="木人桩也进每角色边际")
    parser.add_argument("--json", default=None, help="把汇总另存为 JSON")
    parser.add_argument("--verify", type=int, default=0, help="对账前 N 局（起 orbduel.exe）")
    parser.add_argument("--speed", type=float, default=8.0, help="对账时 exe 的倍速，默认 8")
    args = parser.parse_args()

    path = args.rows or newest_rows()
    if not path:
        sys.exit("找不到 rows.jsonl，先跑 build/bin/orbduel_tournament.exe")
    path = pathlib.Path(path)
    if path.is_dir():
        path = path / "rows.jsonl"
    if not path.is_file():
        sys.exit(f"文件不存在: {path}")

    meta, rows = load_rows(path)
    if not rows:
        sys.exit(f"{path} 里没有对局行")

    if args.verify:
        return verify(rows, args, meta)

    seeds = sorted({row["seed"] for row in rows})
    exclude = set() if args.include_dummy else {"wooden-dummy"}
    timeouts = sum(1 for row in rows if not row["finished"])
    draws = sum(1 for row in rows if row["draw"])
    finished = [row for row in rows if row["finished"]]
    mean_seconds = sum(row["seconds"] for row in finished) / max(1, len(finished))

    print(f"# 胜率报告\n")
    print(f"- 数据：`{path}`")
    print(f"- 内容哈希：`{(meta or {}).get('content_hash', '?')}`")
    print(f"- 对局：{len(rows)} 局（完成 {len(finished)}，超时 {timeouts}，平局 {draws}）")
    print(f"- 种子：{len(seeds)} 颗；平均时长 {mean_seconds:.0f}s")
    config = (meta or {}).get("config", {})
    hazards = config.get("hazards", {})
    if hazards:
        print(f"- 随机事件：每局 {hazards.get('max_per_match')} 个，间隔 "
              f"{hazards.get('interval')}s（0 = AUTO）")
    if timeouts:
        print(f"- **超时 {timeouts} 局已从所有胜率的分母里剔除**，它们不代表任何一方赢。")

    one_vs_one, per_char = collect_1v1(rows, exclude)
    chars = sorted({c for row in rows if row["mode"] == "1v1" for c in row["lineup"]})
    if chars:
        report_1v1(one_vs_one, per_char, chars, seeds, args.boot, exclude)

    lineups, ffa_per_char = collect_ffa(rows, exclude)
    report_ffa(lineups, ffa_per_char, seeds, args.boot, exclude)

    if args.json:
        summary = {
            "path": str(path),
            "matches": len(rows),
            "timeouts": timeouts,
            "draws": draws,
            "cells_1v1": {f"{a}|{b}": {"n": len(v), "win": sum(v)}
                          for (a, b), v in one_vs_one.items()},
            "ffa": {"+".join(lineup): bucket for lineup, bucket in lineups.items()},
        }
        pathlib.Path(args.json).write_text(json.dumps(summary, ensure_ascii=False, indent=2),
                                           encoding="utf-8")
        print(f"\n汇总写 {args.json}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
