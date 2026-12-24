"""Safety net: re-bakes every saved Blender motion and compares it with the saved frames.

    python tests/animation/rebake_check.py --blender tools/blender/blender.exe

Run it before and after any change to plush_bridge.py. Reads the library, changes nothing in it.
The tail and the face are skipped: the app adds to those after Blender.
"""
import argparse, glob, json, os, struct, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BODY = 22  # root .. foot_R
SPAN = {"hips": "spine", "spine": "chest", "chest": "neck", "neck": "head", "ear_L": "ear_L2", "ear_R": "ear_R2",
        "arm_L": "forearm_L", "forearm_L": "hand_L", "arm_R": "forearm_R", "forearm_R": "hand_R",
        "leg_L": "shin_L", "shin_L": "foot_L", "leg_R": "shin_R", "shin_R": "foot_R"}


def read_rig(path):
    with open(path, "rb") as f:
        f.read(12)
        size, _ = struct.unpack("<II", f.read(8))
        g = json.loads(f.read(size))
    nodes = g["nodes"]
    parent = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    names = [nodes[j]["name"] for j in g["skins"][0]["joints"]][:23]
    pos = {}
    for i, n in enumerate(names):
        t = nodes[i].get("translation", [0, 0, 0])
        p = pos[names[parent[i]]] if i in parent else [0, 0, 0]
        pos[n] = [a + b for a, b in zip(p, t)]
    tips = g["scenes"][0]["extras"]["plush"]["tips"]
    bones = []
    for i, n in enumerate(names):
        head, tail = pos[n], pos[SPAN[n]] if n in SPAN else tips[n]
        if n == "root":
            tail = [head[0], head[1] + .05, head[2]]
        if sum((a - b) ** 2 for a, b in zip(head, tail)) ** .5 < .01:
            tail = [head[0], head[1] + .02, head[2]]
        bones.append({"name": n, "parent": names[parent[i]] if i in parent else "", "head": head, "tail": tail})
    return bones


def mul(a, b):
    return [a[3]*b[0] + a[0]*b[3] + a[1]*b[2] - a[2]*b[1], a[3]*b[1] - a[0]*b[2] + a[1]*b[3] + a[2]*b[0],
            a[3]*b[2] + a[0]*b[1] - a[1]*b[0] + a[2]*b[3], a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2]]


def local(row, i, p):
    if p < 0:
        return row[i][:3], row[i][3:]
    inv = [-row[p][3], -row[p][4], -row[p][5], row[p][6]]
    d = [row[i][k] - row[p][k] for k in range(3)] + [0]
    return mul(mul(inv, d), [-inv[0], -inv[1], -inv[2], inv[3]])[:3], mul(inv, row[i][3:])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--blender", required=True, help="blender.exe, or a python that has the bpy module")
    ap.add_argument("--tolerance", type=float, default=0.04)
    a = ap.parse_args()
    bridge = os.path.join(ROOT, "assets", "blender", "plush_bridge.py")
    module = os.path.basename(a.blender).lower().startswith("python")
    start = [a.blender, bridge] if module else [a.blender, "--background", "--factory-startup", "--python", bridge]
    failed = count = 0
    for path in sorted(glob.glob(os.path.join(ROOT, "library", "*", "clips", "*.json"))):
        with open(path, encoding="utf-8") as f:
            clip = json.load(f)
        plan = clip.get("script") or {}
        if clip.get("engine") != "blender" or "frames" not in clip:
            continue
        count += 1
        bones = read_rig(os.path.join(os.path.dirname(os.path.dirname(path)), "model.glb"))
        names = [b["name"] for b in bones]
        with tempfile.TemporaryDirectory() as tmp:
            job, result = os.path.join(tmp, "job.json"), os.path.join(tmp, "result.json")
            with open(job, "w", encoding="utf-8") as f:
                json.dump({"bones": bones, "fps": 30, "duration": max(1, min(20, plan.get("duration", 6))), "commands": plan["commands"]}, f)
            run = subprocess.run(start + ["--", job, result], capture_output=True, text=True)
            data = json.load(open(result, encoding="utf-8")) if os.path.exists(result) else {"errors": [run.stderr[-300:]], "frames": []}
        worst = 9.0
        if len(data["frames"]) == len(clip["frames"]):
            worst = 0
            for new, old in zip(data["frames"], clip["frames"]):
                for i in range(BODY):
                    p, q = local(new, i, names.index(bones[i]["parent"]) if bones[i]["parent"] else -1)
                    o = old[i * 10:i * 10 + 7]
                    s = 1 if sum(x * y for x, y in zip(q, o[3:])) >= 0 else -1
                    worst = max([worst] + [abs(x - y) for x, y in zip(p, o)] + [abs(s * x - y) for x, y in zip(q, o[3:])])
        ok = worst <= a.tolerance and not data["errors"]
        failed += not ok
        print("%-4s %.4f  %s %s" % ("ok" if ok else "FAIL", worst, os.path.relpath(path, os.path.join(ROOT, "library")), data["errors"][:1] or ""))
    print("%d of %d motions match" % (count - failed, count))
    return 1 if failed or not count else 0


if __name__ == "__main__":
    sys.exit(main())
