"""Automatic checks that replace manual rig inspection. Every number is measured on the final skinned mesh."""
import numpy as np
from .engine import Runtime, EMO
from .director import offline
from .mathx import quat_to_mat
FACE = {"eye", "glint", "brow", "nose", "mouth", "mouth_in", "fuzz"}
# limits were set by eye on the three built-in animals: tune them on your own approved characters
LIMITS = {"stretch_p999": (3.8, "skin tears or stretches"), "floor_mm": (7., "body sinks into the floor"), "slide_mm": (3., "feet slide while planted"), "triangles": (150000, "too heavy for TV: lower the decimation target")}

def matrices(rig, trs):
    M = {}; X = []
    for n in rig.names:
        t, q, s = trs[n]; m = np.eye(4); m[:3, :3] = quat_to_mat(q)*s; m[:3, 3] = t; p = rig.parent[n]; M[n] = M[p] @ m if p else m
        b = np.eye(4); b[:3, 3] = -rig.rest[n]; X.append(M[n] @ b)
    return np.array(X), M
def skin(p, X): return np.einsum("vk,vkij,vj->vi", p["weights"], X[p["joints"]], np.c_[p["pos"], np.ones(len(p["pos"]))])[:, :3]

def check(rig, parts, emotions=("happy", "sad", "sulky", "full", "scared", "sleepy")):
    body = [p for p in parts if p["name"] not in FACE]; r = {k: 0. for k in ("stretch_p999", "floor_mm", "slide_mm")}; worst = {}
    for p in body:
        E = np.unique(np.sort(np.concatenate([p["tri"][:, [0, 1]], p["tri"][:, [1, 2]]]), 1), axis=0); E = E[::max(1, len(E)//30000)]; l = np.linalg.norm(p["pos"][E[:, 0]]-p["pos"][E[:, 1]], axis=1); ok = l > 5e-4; p["_e"] = (E[ok], l[ok])
    for e in emotions:
        rt = Runtime(rig, 3); rt.play(offline(e)[0]); prev = None
        for f in range(150):
            trs = rt.update(1/30); X, M = matrices(rig, trs); air = rt.hop + rt.hop_res
            if max(rt.y[0], rt.y[1]) < .02 and air < 1e-4 and abs(rt.v[6]) < 2:         # standing: paws must stay put
                now = np.array([M["paw_"+k][:3, 3] for k in ("HL", "HR")])
                if prev is not None: r["slide_mm"] = max(r["slide_mm"], float(np.abs(now-prev)[:, [0, 2]].max())*1000)
                prev = now
            else: prev = None
            if f % 10: continue
            for p in body:
                v = skin(p, X); E, l = p["_e"]
                if not np.isfinite(v).all(): return dict(ok=False, score=1e9, problems=["animation produced invalid numbers"], metrics=r)
                q = float(np.quantile(np.linalg.norm(v[E[:, 0]]-v[E[:, 1]], axis=1)/l, .999)); fl = max(0., air-float(v[:, 1].min()))*1000
                if q > r["stretch_p999"]: r["stretch_p999"] = q; worst["stretch_p999"] = e
                if fl > r["floor_mm"]: r["floor_mm"] = fl; worst["floor_mm"] = e
    for p in body: p.pop("_e")
    r["triangles"] = int(sum(len(p["tri"]) for p in parts)); bad = [f"{m} ({k} = {r[k]:.4g}, limit {lim}{', worst in ' + worst[k] if k in worst else ''})" for k, (lim, m) in LIMITS.items() if r[k] > lim]
    return dict(ok=not bad, score=float(sum(r[k]/LIMITS[k][0] for k in LIMITS)), problems=bad, metrics={k: round(float(v), 3) for k, v in r.items()})
