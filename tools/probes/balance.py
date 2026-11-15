# tools/probes/balance.py —— 并行跑对局做平衡测量（源码进仓库、产物不进）。
#
# 用法：
#   python tools/probes/balance.py magma lancer,singularity,cryo 6
#   参数：主角、对手列表、每个对手跑几个 seed
#
# 输出：每个对手的 胜/负/平 与平均剩余血量占比。
import concurrent.futures
import json
import pathlib
import subprocess
import sys

EXE = "build/bin/orbduel.exe"
SPEED = "8"
MAXHP = {}


def one(char, foe, seed):
    proc = subprocess.run(
        [EXE, "--headless", "--seconds", "75", "--speed", SPEED,
         "--char", char, "--enemy", foe, "--seed", str(seed)],
        capture_output=True, encoding="utf-8", errors="replace")
    line = ""
    for l in proc.stdout.splitlines():
        if "run finished" in l:
            line = l
    if not line:
        return None
    # phase=2 elapsed=26s hits=3 hp0=175 hp1=0
    parts = dict(p.split("=") for p in line.split("finished: ")[-1].split())
    hp0 = float(parts["hp0"])
    hp1 = float(parts["hp1"])
    return {
        "elapsed": float(parts["elapsed"].rstrip("s")),
        "hp0": hp0,
        "hp1": hp1,
        "frac0": hp0 / max(1.0, MAXHP.get(char, 1.0)),
        "phase": int(parts["phase"]),
    }


def main():
    char = sys.argv[1] if len(sys.argv) > 1 else "magma"
    foes = (sys.argv[2] if len(sys.argv) > 2 else "lancer,singularity,cryo").split(",")
    times = int(sys.argv[3]) if len(sys.argv) > 3 else 6
    workers = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    seeds = [11, 42, 77, 2024, 31337, 8, 99, 1234, 3, 17, 555, 90210][:times]

    global MAXHP
    MAXHP = {}
    for c in [char] + foes:
        raw = pathlib.Path(f"content/characters/{c}/character.json").read_text(encoding="utf-8")
        MAXHP[c] = float(json.loads(raw)["stats"]["maxHp"])

    jobs = [(foe, seed) for foe in foes for seed in seeds]
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        futures = {pool.submit(one, char, foe, seed): (foe, seed) for foe, seed in jobs}
        rows = {key: fut.result() for fut, key in futures.items()}

    total_w = total_l = total_d = 0
    for foe in foes:
        wins = losses = draws = 0
        hp_frac = []
        for seed in seeds:
            r = rows.get((foe, seed))
            if r is None:
                continue
            # 只认「一方被打死」为胜/负；两边都活着 = 未决（游戏里没有超时判定）
            if r["hp1"] <= 0.0 and r["hp0"] > 0.0:
                wins += 1
            elif r["hp0"] <= 0.0 and r["hp1"] > 0.0:
                losses += 1
            else:
                draws += 1
            hp_frac.append(r["frac0"])
        total_w += wins
        total_l += losses
        total_d += draws
        avg = sum(hp_frac) / len(hp_frac) if hp_frac else 0.0
        print(f"{char} vs {foe:<13} {wins} W {losses} L {draws} D   avg hp {avg * 100:5.1f}%")
    print(f"TOTAL {total_w} W {total_l} L {total_d} D")


if __name__ == "__main__":
    main()
