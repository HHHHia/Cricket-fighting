# tools/probes/ablate.py —— 临时：关掉某一个伤害源跑对局，看熔岩的伤害主要来自哪。源码进仓库、产物不进。
import json
import pathlib
import subprocess

root = pathlib.Path("content/skills")
orb_p = root / "ember-ring.json"
met_p = root / "meteorfall.json"
orb0 = orb_p.read_text(encoding="utf-8")
met0 = met_p.read_text(encoding="utf-8")


def run(tag):
    for foe in ("lancer", "singularity", "cryo"):
        for seed in (42, 7, 2024):
            proc = subprocess.run(
                ["build/bin/orbduel.exe", "--headless", "--seconds", "60", "--speed", "8",
                 "--char", "magma", "--enemy", foe, "--seed", str(seed)],
                capture_output=True, encoding="utf-8", errors="replace")
            fin = [l for l in proc.stdout.splitlines() if "run finished" in l]
            line = fin[0].split("run finished: ")[-1] if fin else "?"
            print(tag, foe, seed, line)


def patch(path, text, key, **kv):
    d = json.loads(text)
    d[key] = dict(d[key], **kv)
    path.write_text(json.dumps(d, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


try:
    patch(orb_p, orb0, "orbit", damage=0.0)
    run("A-orbit0")

    orb_p.write_text(orb0, encoding="utf-8")
    patch(met_p, met0, "meteor", damage=0.0)
    run("B-meteor0")
finally:
    orb_p.write_text(orb0, encoding="utf-8")
    met_p.write_text(met0, encoding="utf-8")
    print("restored")
