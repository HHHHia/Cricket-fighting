# tools/probes/sweep.py —— 小网格搜熔岩的数值（源码进仓库、产物不进）。
#
# 每个组合：改三份 JSON → 并行跑 3 个对手 × N 个 seed → 报胜负。
# 目标：对每个对手都尽量接近 4 胜 4 负（8 个 seed）。
import concurrent.futures
import json
import pathlib
import subprocess

EXE = "build/bin/orbduel.exe"
ROOT = pathlib.Path("content")
SEEDS = [11, 42, 77, 2024, 31337, 8, 99, 1234]
FOES = ["lancer", "singularity", "cryo"]


def patch(hp, m_count, m_damage, m_heal, o_damage, o_push, o_respawn):
    p = ROOT / "skills" / "meteorfall.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["meteor"].update({"count": m_count, "damage": float(m_damage), "selfHeal": float(m_heal)})
    p.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    p = ROOT / "skills" / "ember-ring.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["orbit"].update({"damage": float(o_damage), "push": float(o_push),
                       "respawn": float(o_respawn)})
    p.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    p = ROOT / "characters" / "magma" / "character.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["stats"]["maxHp"] = float(hp)
    p.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def one(foe, seed):
    proc = subprocess.run(
        [EXE, "--headless", "--seconds", "75", "--speed", "8",
         "--char", "magma", "--enemy", foe, "--seed", str(seed)],
        capture_output=True, encoding="utf-8", errors="replace")
    for line in proc.stdout.splitlines():
        if "run finished" in line:
            parts = dict(p.split("=") for p in line.split("finished: ")[-1].split())
            return foe, float(parts["hp0"]), float(parts["hp1"])
    return foe, -1.0, -1.0


def evaluate():
    jobs = [(foe, seed) for foe in FOES for seed in SEEDS]
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        results = list(pool.map(lambda job: one(*job), jobs))
    table = {}
    for foe, hp0, hp1 in results:
        w, l = table.get(foe, (0, 0))
        if hp1 <= 0.0 and hp0 > 0.0:
            w += 1
        elif hp0 <= 0.0 and hp1 > 0.0:
            l += 1
        table[foe] = (w, l)
    return table


COMBOS = [
    ("M hp170 m5/16 o7/4.5", (170, 5, 16, 4, 7, 70, 4.5)),
    ("N hp165 m5/16 o7/4.0", (165, 5, 16, 4, 7, 70, 4.0)),
    ("O hp165 m5/17 o7/4.5", (165, 5, 17, 4, 7, 70, 4.5)),
    ("P hp175 m5/16 o7/4.5", (175, 5, 16, 5, 7, 70, 4.5)),
]

for label, values in COMBOS:
    patch(*values)
    table = evaluate()
    line = " ".join(f"{foe}:{w}W{l}L" for foe, (w, l) in table.items())
    print(f"{label:<24} {line}", flush=True)
