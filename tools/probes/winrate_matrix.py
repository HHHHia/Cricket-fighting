# tools/probes/winrate_matrix.py —— 批量测胜率（1v1 全对阵 + 多球混战）。
#
# 用法（工作目录必须是仓库根）：
#   python tools/probes/winrate_matrix.py --chars bastion,cryo,lumen,magma,singularity --seeds 50 --mode 1v1
#   python tools/probes/winrate_matrix.py --chars bastion,cryo,lumen,magma --seeds 50
#
# 每个对局都是独立进程、--headless 全速跑，结果只认日志里的 `round.end winner=`。
# 同一个 seed 在不同进程里结果完全一致（已实测 6 进程并发与串行一致），所以可以用线程池并发。
# 产物写 build/winrate/，不进仓库。
import argparse
import concurrent.futures
import json
import math
import pathlib
import re
import subprocess
import sys
import time

EXE = pathlib.Path("build/bin/orbduel.exe")
MATCH_CAP_SECONDS = "120"
SPEED = "8"
WIN_RE = re.compile(r"round\.end winner=(draw|P(\d+)\(([^)]+)\))")
FIN_RE = re.compile(r"run finished: phase=(\d+)")


def pack_order():
    out = subprocess.run([str(EXE), "--list"], capture_output=True, text=True,
                         encoding="utf-8", errors="replace").stdout
    for line in out.splitlines():
        if line.startswith("characters"):
            return line.split(":", 1)[1].split()
    return []


def run(args, seed):
    cmd = [str(EXE), "--headless", "--seconds", MATCH_CAP_SECONDS, "--speed", SPEED,
           "--seed", str(seed)] + args
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                          errors="replace")
    winner = None
    finished = False
    for line in proc.stdout.splitlines():
        m = WIN_RE.search(line)
        if m:
            winner = -1 if m.group(1) == "draw" else int(m.group(2))
        if FIN_RE.search(line):
            finished = True
    if winner is None:
        return {"seed": seed, "winner": None, "finished": finished, "cmd": cmd}
    return {"seed": seed, "winner": winner, "finished": finished}


def wilson(wins, n, z=1.96):
    if n == 0:
        return (0.0, 0.0)
    p = wins / n
    d = 1.0 + z * z / n
    c = p + z * z / (2 * n)
    r = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n))
    return ((c - r) / d * 100.0, (c + r) / d * 100.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--chars", default="bastion,cryo,lumen,magma")
    ap.add_argument("--seeds", type=int, default=50)
    ap.add_argument("--workers", type=int, default=8)
    ap.add_argument("--mode", choices=["both", "1v1", "ffa"], default="both")
    ap.add_argument("--seed-base", type=int, default=1000)
    a = ap.parse_args()

    chars = [c.strip() for c in a.chars.split(",") if c.strip()]
    order = pack_order()
    missing = [c for c in chars if c not in order]
    if missing:
        sys.exit(f"内容包里没有这些角色: {missing}；现有 {order}")
    seeds = [a.seed_base + i * 977 for i in range(a.seeds)]

    # 多球混战只能通过 --char/--enemy 指定前两个球，第 3 个之后按内容包顺序补，
    # 所以一套阵容的 P2..Pn 必须正好是内容包顺序的那几个。
    lineups = []
    if a.mode in ("both", "ffa"):
        assert len(chars) == 4, "FFA 部分假定 4 个角色"
        left = [c for c in chars if c not in order[2:4]]
        if len(left) < 2:
            sys.exit("--chars 的前两个之后无法用内容包补位，请直接传 4 个角色")
        lineups = [[left[0], left[1]] + order[2:4], [left[1], left[0]] + order[2:4]]

    tasks = []
    if a.mode in ("both", "1v1"):
        for x in chars:
            for y in chars:
                if x != y:
                    for s in seeds:
                        tasks.append(("1v1", (x, y), ["--char", x, "--enemy", y], s))
    for i, lu in enumerate(lineups):
        for s in seeds:
            tasks.append(("ffa", tuple(lu), ["--ffa", "4", "--char", lu[0],
                                             "--enemy", lu[1]], s))

    t0 = time.time()
    results = {}
    done = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=a.workers) as pool:
        futures = {pool.submit(run, args, seed): (kind, key, seed)
                   for kind, key, args, seed in tasks}
        for fut in concurrent.futures.as_completed(futures):
            kind, key, seed = futures[fut]
            results[(kind, key, seed)] = fut.result()
            done += 1
            if done % 50 == 0:
                print(f"  {done}/{len(tasks)}  {time.time() - t0:.0f}s", flush=True)

    report = {"chars": chars, "seeds": seeds, "elapsed_sec": round(time.time() - t0, 1),
              "cells": {}, "ffa": {}, "characters": {}}

    if a.mode in ("both", "1v1"):
        print("\n== 1v1 有序对（P0 = --char，W 从 P0 视角）==")
        per_char = {c: {"w": 0.0, "n": 0, "p0": [0.0, 0], "p1": [0.0, 0]} for c in chars}
        durations = []
        unfinished = 0
        for x in chars:
            for y in chars:
                if x == y:
                    continue
                w = d = l = 0
                for s in seeds:
                    r = results[("1v1", (x, y), s)]
                    if r["winner"] is None:
                        unfinished += 1
                        continue
                    if r["winner"] == 0:
                        w += 1
                    elif r["winner"] == 1:
                        l += 1
                    else:
                        d += 1
                n = w + l + d
                report["cells"][f"{x}|{y}"] = {"w": w, "l": l, "d": d}
                per_char[x]["w"] += w + 0.5 * d
                per_char[x]["n"] += n
                per_char[x]["p0"][0] += w + 0.5 * d
                per_char[x]["p0"][1] += n
                per_char[y]["w"] += l + 0.5 * d
                per_char[y]["n"] += n
                per_char[y]["p1"][0] += l + 0.5 * d
                per_char[y]["p1"][1] += n
                print(f"  {x:<12} vs {y:<12} {w:3d}W {l:3d}L {d:3d}D   "
                      f"{100.0 * (w + 0.5 * d) / max(1, n):5.1f}%")
        print("\n== 1v1 每角色总胜率（平局算半胜；括号是 95% Wilson 区间）==")
        for c in chars:
            v = per_char[c]
            lo, hi = wilson(v["w"], v["n"])
            report["characters"][c] = {"winrate": 100.0 * v["w"] / max(1, v["n"]),
                                       "n": v["n"], "ci": [lo, hi]}
            print(f"  {c:<12} {100.0 * v['w'] / max(1, v['n']):5.1f}%  "
                  f"[{lo:4.1f}, {hi:4.1f}]  n={v['n']}  "
                  f"P0 {100.0 * v['p0'][0] / max(1, v['p0'][1]):5.1f}% / "
                  f"P1 {100.0 * v['p1'][0] / max(1, v['p1'][1]):5.1f}%")
        if unfinished:
            print(f"  未决（120 s 没打出结果）: {unfinished}")
        report["unfinished_1v1"] = unfinished

    if lineups:
        for lu in lineups:
            print(f"\n== 4 球混战 阵容 {lu} ==")
            agg = {c: 0.0 for c in lu}
            n = 0
            draws = 0
            for s in seeds:
                r = results[("ffa", tuple(lu), s)]
                if r["winner"] is None:
                    continue
                n += 1
                if r["winner"] < 0:
                    draws += 1
                    for c in lu:
                        agg[c] += 0.5
                else:
                    agg[lu[r["winner"]]] += 1.0
            for c in lu:
                lo, hi = wilson(agg[c], n)
                print(f"  {c:<12} {100.0 * agg[c] / max(1, n):5.1f}%  "
                      f"[{lo:4.1f}, {hi:4.1f}]  n={n}")
            print(f"  平局 {draws}/{n}")
            report["ffa"]["+".join(lu)] = {"n": n, "draws": draws,
                                           "winrate": {c: 100.0 * agg[c] / max(1, n)
                                                       for c in lu}}

    # 每局明细也存下来：查「同一 seed 换个顺序结果一不一样」时用得到。
    report["rows"] = {f"{k[0]}|{'+'.join(k[1])}|{k[2]}": results[k]["winner"]
                      for k in results}

    out = pathlib.Path("build/winrate")
    out.mkdir(parents=True, exist_ok=True)
    path = out / f"matrix-{int(t0)}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"\n总耗时 {report['elapsed_sec']}s，明细写 {path}")


if __name__ == "__main__":
    main()
