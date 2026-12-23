"""Automatic rigging: static quadruped mesh -> template skeleton + skin weights + rigged face.
No bone names, no manual markers. Finds feet, legs, torso, head, ears and tail from the shape."""
import numpy as np
from . import glb
from .rig import Rig, SIDES
from .model import capsule, attach_face, fuzz
from .retarget import _local
from .mathx import ry

class FitError(ValueError): pass
HEIGHT = .36                                   # every character is normalised to this height without ears

def load_mesh(path):
    """Flatten any static or rigged GLB into parts (rest pose, world space)."""
    g = glb.read(path); N = g.js["nodes"]; parts = []
    if any(e in g.js.get("extensionsRequired", []) for e in ("KHR_draco_mesh_compression", "EXT_meshopt_compression")): raise FitError("compressed GLB: export it without Draco/Meshopt")
    def visit(i, W):
        W = W @ _local(N[i])
        if "mesh" in N[i]:
            for p in g.js["meshes"][N[i]["mesh"]]["primitives"]:
                if p.get("mode", 4) != 4: continue
                a = p["attributes"]; V = glb.accessor(g, a["POSITION"]).astype(float) @ W[:3, :3].T + W[:3, 3]
                T = glb.accessor(g, p["indices"]).reshape(-1, 3).astype(int) if "indices" in p else np.arange(len(V)//3*3).reshape(-1, 3)
                if np.linalg.det(W[:3, :3]) < 0: T = T[:, ::-1]
                uv = glb.accessor(g, a["TEXCOORD_0"]).astype(float) if "TEXCOORD_0" in a else None
                c = glb.accessor(g, a["COLOR_0"])[:, :3].astype(float)**(1/2.2) if "COLOR_0" in a else np.ones((len(V), 3))
                parts.append(dict(name=f"body{len(parts)}", pos=V, tri=T, uv=uv, col=c, src_mat=p.get("material"), rough=1., sheen=False))
        for c in N[i].get("children", []): visit(c, W)
    kids = {c for n in N for c in n.get("children", [])}
    for i in (g.js.get("scenes", [{}])[g.js.get("scene", 0)].get("nodes") or [i for i in range(len(N)) if i not in kids]): visit(i, np.eye(4))
    if not parts: raise FitError("no triangles in the GLB")
    return g, parts

def edt(M):
    """Exact distance (in cells) from inside voxels to the nearest outside voxel."""
    D = np.where(M, 1e6, 0.)
    for ax in range(3):
        A = np.moveaxis(D, ax, -1); n = A.shape[-1]; k = (np.arange(n)[:, None] - np.arange(n)[None])**2.; o = np.empty_like(A)
        for i in range(n): o[..., i] = (A + k[i]).min(-1)
        D = np.moveaxis(o, -1, ax)
    return np.sqrt(D)

def label2(m):
    L = np.where(m, np.arange(1, m.size+1).reshape(m.shape), 0)
    while True:
        n = np.pad(L, 1); q = np.max([n[1:-1, 1:-1], n[2:, 1:-1], n[:-2, 1:-1], n[1:-1, 2:], n[1:-1, :-2]], 0)*m
        if (q == L).all(): return L
        L = q

class Volume:
    def __init__(self, V, T, n=84, seed=0):
        rng = np.random.default_rng(seed); A = V[T]; ar = np.linalg.norm(np.cross(A[:, 1]-A[:, 0], A[:, 2]-A[:, 0]), axis=1); k = 700000
        t = rng.choice(len(T), k, p=ar/ar.sum()); u = rng.random((k, 2)); f = u.sum(1) > 1; u[f] = 1 - u[f]
        P = A[t, 0] + u[:, :1]*(A[t, 1]-A[t, 0]) + u[:, 1:]*(A[t, 2]-A[t, 0]); self.P = P
        self.h = (V[:, 1].max() - V[:, 1].min())/n; self.lo = V.min(0) - 3*self.h; dim = np.ceil((V.max(0) - self.lo)/self.h).astype(int) + 4
        S = np.zeros(dim, bool); S[tuple(((P - self.lo)/self.h).astype(int).T)] = True
        out = np.zeros(dim, bool); out[0] = True                          # flood from outside: tolerant to messy topology
        while True:
            q = out.copy()
            for ax in range(3):
                a = np.moveaxis(q, ax, 0); b = np.moveaxis(out, ax, 0); a[1:] |= b[:-1]; a[:-1] |= b[1:]
            q &= ~S
            if (q == out).all(): break
            out = q
        self.M = ~out; self.D = edt(self.M)*self.h
    def pos(self, i): return self.lo + (np.asarray(i) + .5)*self.h
    def ball(self, mask):
        D = np.where(mask, self.D, 0); m = D.max()
        if m <= 0: return None, 0.
        w = np.argwhere(D > m*.97); return self.pos(w.mean(0)), m         # average the plateau, not one voxel
    def grid(self): return [self.lo[i] + (np.arange(self.M.shape[i]) + .5)*self.h for i in range(3)]

def feet_and_hips(vol):
    """4 separate leg columns near the floor, and the height at which they join the body."""
    X, Y, Z = vol.grid(); ys = [i for i in range(len(Y)) if vol.M[:, i].any()]; y0 = ys[0]; H = len(ys); best = None; join = None
    for i in ys[2:int(H*.45)]:
        L = label2(vol.M[:, i]); ids, n = np.unique(L[L > 0], return_counts=True); ids = ids[n >= 6]
        if len(ids) == 4:
            c = np.array([[X[np.where(L == k)[0]].mean(), Z[np.where(L == k)[1]].mean()] for k in ids])
            if best is None: best = c
            join = i
        elif best is not None: break
    if best is None: raise FitError("could not find four separate legs. The plush must stand on four legs with visible gaps between them")
    return best, Y[join] + vol.h, Y[y0]

def front_caster(parts):
    A = np.concatenate([p["pos"][p["tri"]] for p in parts])
    def front(x, y):
        a, b, c = A[:, 0], A[:, 1], A[:, 2]; d = (b[:, 1]-c[:, 1])*(a[:, 0]-c[:, 0]) + (c[:, 0]-b[:, 0])*(a[:, 1]-c[:, 1]); ok = np.abs(d) > 1e-14; d = np.where(ok, d, 1)
        u = ((b[:, 1]-c[:, 1])*(x-c[:, 0]) + (c[:, 0]-b[:, 0])*(y-c[:, 1]))/d; v = ((c[:, 1]-a[:, 1])*(x-c[:, 0]) + (a[:, 0]-c[:, 0])*(y-c[:, 1]))/d
        h = ok & (u >= -1e-6) & (v >= -1e-6) & (u+v <= 1+1e-6)
        if not h.any(): raise FitError("the face area is not closed, cannot attach a face")
        return np.array([x, y, (u*a[:, 2] + v*b[:, 2] + (1-u-v)*c[:, 2])[h].max()])
    return front

def fit(parts, grid=104, tau=.008, fur=(.6, .45, .32), nose=(.14, .08, .07), face=True, strands=0, smooth_iters=4):
    """-> (rig, parts, report). Positions are normalised: metres, feet on y=0, facing +Z."""
    parts = [dict(p) for p in parts]; allV = np.concatenate([p["pos"] for p in parts]); lo, hi = allV.min(0), allV.max(0); s = HEIGHT/(hi[1]-lo[1]); c = (lo+hi)/2; c[1] = lo[1]
    for p in parts: p["pos"] = (p["pos"] - c)*s
    def merged():
        k = np.cumsum([0] + [len(p["pos"]) for p in parts]); return np.concatenate([p["pos"] for p in parts]), np.concatenate([p["tri"] + a for p, a in zip(parts, k)])
    vol = Volume(*merged(), n=grid); feet, yj, _ = feet_and_hips(vol)
    # the head is the highest of the big inscribed balls; it also tells which way is forward
    g = np.stack(np.meshgrid(*vol.grid(), indexing="ij"), -1); balls = []; mask = vol.M.copy()
    for _ in range(12):
        q, r = vol.ball(mask)
        if q is None or (balls and r < .42*balls[0][1]): break
        balls.append((q, r)); mask &= np.linalg.norm(g - q, axis=-1) > r*1.15
    big = [b for b in balls if b[1] > .55*max(r for _, r in balls)]; head, hr = max(big, key=lambda b: b[0][1]); fc = feet.mean(0)
    d = np.array([head[0]-fc[0], head[2]-fc[1]])
    if np.linalg.norm(d) < .03*HEIGHT: raise FitError("cannot tell front from back: the head should sit forward of the body")
    turn = -90*round(np.degrees(np.arctan2(d[0], d[1]))/90)
    if turn % 360:
        for p in parts: p["pos"] = p["pos"] @ ry(turn).T
        r = fit(parts, grid, tau, fur, nose, face, strands, smooth_iters); r[2]["turned"] = turn; return r
    cx = np.median([(feet[:, 0].min()+feet[:, 0].max())/2, head[0]])
    if abs(cx) > 1e-4:
        for p in parts: p["pos"] = p["pos"] - (cx, 0, 0)
        feet = feet - (cx, 0); head = head - (cx, 0, 0); g = g - (cx, 0, 0); vol.lo = vol.lo - (cx, 0, 0); vol.P = vol.P - (cx, 0, 0)
    head[0] = 0; o = feet[np.argsort(feet[:, 1])]; hind, fore = o[:2], o[2:]
    if hind[:, 0].min() > 0 or fore[:, 0].min() > 0 or hind[:, 0].max() < 0 or fore[:, 0].max() < 0: raise FitError("legs are not left/right pairs: the plush should face straight forward")
    zf, zh = fore[:, 1].mean(), hind[:, 1].mean(); xf, xh = np.abs(fore[:, 0]).mean(), np.abs(hind[:, 0]).mean()
    dh = np.linalg.norm(g - head, axis=-1); body = vol.M & (dh > hr*1.02) & (g[..., 1] > yj*.8) & (g[..., 1] < head[1] + hr*.4) & (np.abs(g[..., 0]) < max(xf, xh)*.6)
    L = zf - zh; hb, rh = vol.ball(body & (g[..., 2] < zh + .45*L)); cb, rc = vol.ball(body & (g[..., 2] > zh + .55*L)); mb, rm = vol.ball(body & (np.abs(g[..., 2] - (zf+zh)/2) < .2*L))
    if hb is None or cb is None or mb is None: raise FitError("could not find the torso")
    b = float(np.clip((yj + rm)/.135*.55 + (zf-zh)/.150*.45, .5, 1.6))
    # ears and tail
    P = vol.P; up = (np.linalg.norm(P - head, axis=1) > hr*1.10) & (P[:, 1] > head[1] - hr*.75) & (np.abs(P[:, 2]-head[2]) < hr*1.1); tips = {}
    for n, x in SIDES:
        q = P[up & (P[:, 0]*x > hr*.12) & ((P[:, 1] > head[1] + hr*.55) | (np.abs(P[:, 0]) > hr*1.02))]
        if len(q) > 60:
            e = np.linalg.norm(q - head, axis=1); t = q[e > np.quantile(e, .97)].mean(0)
            r0 = q[e < np.quantile(e, .25)].mean(0); tips[n] = (r0, t)
    ear = len(tips) == 2
    if ear:
        r0 = np.mean([a*(x, 1, 1) for (a, _), x in zip(tips.values(), (1, -1))], 0); t = np.mean([a*(x, 1, 1) for (_, a), x in zip(tips.values(), (1, -1))], 0)
        dv = r0 - head; r0 = head + dv/np.linalg.norm(dv)*hr*.98; ln = float(np.linalg.norm(t - r0)); kind = "floppy" if t[1] < r0[1] else "long" if ln > hr*.95 else "round"
    else: r0 = head + np.array([.6, .75, -.1])*hr; ln = hr*.05; t = r0 + (0, ln, 0); kind = "round"
    ez = (t - r0)[:2]; splay = float(np.degrees(np.arctan2(max(ez[0], 0), ez[1])))
    bt = P[(P[:, 2] < hb[2] - rh*1.12) & (np.abs(P[:, 0]) < rh*.6) & (P[:, 1] > yj)]; has_tail = len(bt) > 40
    td = np.array([0, .62, -.78]); tb = hb + td*rh*.95; tt = tb + td*.01
    if has_tail:
        e = np.linalg.norm(bt - hb, axis=1); tt = bt[e > np.quantile(e, .95)].mean(0); tt[0] = 0; dv = tt - hb; tb = hb + dv/np.linalg.norm(dv)*rh*.95
    tr = .02*b
    if has_tail:                                                          # real tail thickness, measured around its axis
        ax = (tt - tb)/(np.linalg.norm(tt - tb) + 1e-9); q = bt - tb; tr = float(np.clip(np.quantile(np.linalg.norm(q - np.outer(q @ ax, ax), axis=1), .8), .012*b, .045*b))
    sp = {"fur": list(fur), "accent": list(fur), "nose": list(nose), "head_r": float(hr), "body": b, "ear": {"kind": kind, "len": ln, "r": hr*.3, "x": float(r0[0]-head[0]), "y": float(r0[1]-head[1]), "z": float(r0[2]-head[2]), "splay": splay}, "snout": [hr*.4, hr*.2], "tail": {"len": float(np.linalg.norm(tt-tb)), "r": tr}}
    rig = Rig(sp); mv = rig.move; old = rig.head_c.copy(); hb[0] = cb[0] = mb[0] = 0; mb[1] = min(mb[1], (hb[1]+cb[1])/2 - .003)
    for n, q in (("hips", hb), ("hips_skin", hb), ("belly", mb), ("chest", cb), ("chest_skin", cb)): mv(n, q)
    dv = head - cb; mv("neck", cb + dv*np.clip(rc*.55/np.linalg.norm(dv), .15, .6))
    for n in rig.names:
        if n.split("_")[0] in ("head", "eye", "glint", "brow", "cheek", "mouth", "ear1", "ear2"): mv(n, rig.rest[n] + head - old)
    rig.head_c = head
    for n, x in SIDES:
        tip = t*(x, 1, 1); base = r0*(x, 1, 1); mv("ear1_"+n, base); mv("ear2_"+n, (base+tip)/2); setattr(rig, "ear_tip_"+n, tip)
    mv("tail1", tb); mv("tail2", (tb+tt)/2); rig.tail_tip = tt; rig.torso = [(a, z, float(r)) for (a, z, _), r in zip(rig.torso, (rh, rm, rc))]; legr = {}
    for leg, f, R0, ball in (("F", fore, rc, cb), ("H", hind, rh, hb)):
        for n, x in SIDES:
            q = f[np.argmax(f[:, 0]*x)]; col = P[(np.hypot(P[:, 0]-q[0], P[:, 2]-q[1]) < .055*b) & (P[:, 1] < yj*.75)]; r = float(np.median(np.hypot(col[:, 0]-q[0], col[:, 2]-q[1]))); legr[leg+n] = r; py = min(r*.92, yj*.8); sy = max(yj + .35*(ball[1]-yj), py*2.4)
            mv(f"up_{leg}{n}", (q[0]*.96, sy, q[1])); mv(f"lo_{leg}{n}", (q[0], (sy+py)/2, q[1] + (.004 if leg == "H" else -.004))); mv(f"paw_{leg}{n}", (q[0], py, q[1]))
    rig.paw_r = float(np.mean(list(legr.values())))
    # skin weights from fitted capsules, then smoothed over the welded mesh
    bl = [(j, rig.rest[j], rig.rest[j], r) for j, _, r in rig.torso] + [("neck", rig.rest["neck"], rig.rest["neck"] + (head-cb)*.12, rc*.62), ("head", head, head, hr)]
    R = rig.rest
    for n, _ in SIDES:
        if ear:
            er = max(hr*.22, .010); bl += [("ear1_"+n, R["ear1_"+n], R["ear2_"+n], er), ("ear2_"+n, R["ear2_"+n], getattr(rig, "ear_tip_"+n), er)]
        for leg in "FH": k = leg+n; r = legr[k]; bl += [("up_"+k, R["up_"+k], R["lo_"+k], r), ("lo_"+k, R["lo_"+k], R["paw_"+k], r), ("paw_"+k, R["paw_"+k], R["paw_"+k] + (0, 0, r*.4), r*1.05)]
    if has_tail: bl += [("tail1", tb, R["tail2"], tr*.9), ("tail2", R["tail2"], tt, tr*.9)]
    V, T = merged(); D = np.stack([capsule(V, np.asarray(a, float), np.asarray(c, float), r, r) for _, a, c, r in bl], 1); W = np.exp(-(D - D.min(1, keepdims=True))/tau)
    _, wi = np.unique(np.round(V, 5), axis=0, return_inverse=True); wi = wi.ravel(); nw = wi.max()+1; cnt = np.bincount(wi, minlength=nw)[:, None]
    Wm = np.stack([np.bincount(wi, W[:, i], nw) for i in range(W.shape[1])], 1)/cnt; Wm /= Wm.sum(1, keepdims=True); E = wi[np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]])]; dg = np.bincount(E.ravel(), minlength=nw)[:, None]
    for _ in range(smooth_iters):
        q = np.stack([np.bincount(E[:, 0], Wm[E[:, 1], i], nw) + np.bincount(E[:, 1], Wm[E[:, 0], i], nw) for i in range(Wm.shape[1])], 1); Wm = .5*Wm + .5*q/np.maximum(dg, 1)
    W = Wm[wi]; J = np.argsort(-W, 1)[:, :4]; w = np.take_along_axis(W, J, 1); w /= w.sum(1, keepdims=True); J = np.array([rig.idx[x[0]] for x in bl])[J]
    fn = np.cross(V[T[:, 1]]-V[T[:, 0]], V[T[:, 2]]-V[T[:, 0]]); N = np.zeros((nw, 3))
    for i in range(3):
        for a in range(3): N[:, a] += np.bincount(wi[T[:, i]], fn[:, a], nw)
    N = (N/(np.linalg.norm(N, axis=1)[:, None]+1e-12))[wi]; k = 0
    for p in parts: e = k + len(p["pos"]); p.update(joints=J[k:e], weights=w[k:e], nrm=N[k:e]); k = e
    body_parts = list(parts); rig.set_support(max(body_parts, key=lambda p: len(p["pos"])))
    if face: parts += attach_face(rig, front_caster(body_parts), fur, nose)
    if strands: parts.append(fuzz(body_parts[0], strands, np.random.default_rng(0)))
    return rig, parts, dict(turned=0, ears=kind if ear else "none", tail=has_tail, head_radius=float(hr), body_scale=b, triangles=int(len(T)))
