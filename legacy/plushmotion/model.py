"""Track B model generation: a plush built from soft blobs, no AI tool needed.
Smooth-union SDF -> surface nets -> automatic skin weights from the same blobs."""
import numpy as np
from .rig import Rig, SIDES

def capsule(P, a, b, ra, rb):
    a = np.asarray(a, float); ab = np.asarray(b, float) - a; L = ab @ ab
    t = np.clip(((P - a) @ ab) / L, 0, 1) if L > 1e-12 else np.zeros(len(P))
    return np.linalg.norm(P - a - t[:, None]*ab, axis=1) - (ra + (rb - ra)*t)

def blobs(rig):
    sp = rig.sp; b = sp["body"]; hr = sp["head_r"]; R = rig.rest; H = rig.head_c
    fur, acc = sp["fur"], sp["accent"]; earc = sp.get("ear_color", fur); e = sp["ear"]; t = sp["tail"]
    o = []  # joint, a, b, ra, rb, colour
    def B(j, a, c, ra, rb=None, col=fur): o.append((j, np.array(a, float), np.array(c, float), ra, ra if rb is None else rb, col))
    for j, off, r in rig.torso: B(j, R[j], R[j], r)
    B("neck", R["neck"], R["neck"] + (0, .02*b, .005), .058*b)
    B("head", H, H, hr); B("head", H + (0, -.12*hr, .1*hr), H + (0, -.12*hr, .1*hr), hr*.98)
    sr, sd = sp["snout"]; B("head", H + (0, -hr*.30, hr*.72), H + (0, -hr*.30, hr*.80 + sd*.6), sr, sr*.9, acc)
    for s, x in SIDES:
        B("cheek_"+s, R["cheek_"+s], R["cheek_"+s], hr*.42)
        m, tip = R["ear2_"+s], getattr(rig, "ear_tip_"+s); r = e["r"]
        w = (.75, 1, .8) if e["kind"] != "round" else (.9, 1, .95)
        B("ear1_"+s, R["ear1_"+s], m, r*w[0], r*w[1], earc); B("ear2_"+s, m, tip, r*w[1], r*w[2], earc)
        for leg in "FH":
            k = leg + s; pr = rig.paw_r
            B("up_"+k, R["up_"+k], R["lo_"+k], .037*b, .032*b); B("lo_"+k, R["lo_"+k], R["paw_"+k], .032*b, .030*b)
            B("paw_"+k, R["paw_"+k], R["paw_"+k] + (0, 0, .016*b), pr*1.05, pr*.95)
    B("tail1", R["tail1"], R["tail2"], t["r"]); B("tail2", R["tail2"], rig.tail_tip, t["r"], t["r"]*.85, acc if t["len"] < .05 else fur)
    return o

def field(P, bl, k=.016):
    d = np.stack([capsule(P, a, c, ra, rb) for _, a, c, ra, rb, _ in bl], 1)
    s = d[:, 0].copy()
    for i in range(1, d.shape[1]):
        h = np.clip(.5 + .5*(s - d[:, i])/k, 0, 1); s = s*(1-h) + d[:, i]*h - k*h*(1-h)
    return s, d

def surface_nets(V, lo, h):
    """Minimal naive surface nets. V: scalar grid, returns verts, tris (outward facing)."""
    I = V < 0; n = np.array(V.shape) - 1
    c = np.stack([V[dx:V.shape[0]-1+dx, dy:V.shape[1]-1+dy, dz:V.shape[2]-1+dz] for dx in (0,1) for dy in (0,1) for dz in (0,1)], -1)
    ins = (c < 0).sum(-1); act = (ins > 0) & (ins < 8); ids = -np.ones(act.shape, int); ids[act] = np.arange(act.sum())
    cc = c[act]; corner = np.array([(x, y, z) for x in (0,1) for y in (0,1) for z in (0,1)], float)
    acc = np.zeros((len(cc), 3)); cnt = np.zeros(len(cc))
    for a in range(8):
        for ax in (4, 2, 1):
            if a & ax: continue
            b = a | ax; va, vb = cc[:, a], cc[:, b]; m = (va < 0) != (vb < 0)
            t = va[m]/(va[m]-vb[m]); acc[m] += corner[a] + t[:, None]*(corner[b]-corner[a]); cnt[m] += 1
    verts = lo + (np.argwhere(act) + acc/cnt[:, None])*h
    quads = []
    for ax in range(3):
        u, v = (ax+1) % 3, (ax+2) % 3; s0 = [slice(1, n[i]) for i in range(3)]; s0[ax] = slice(0, n[ax]); s1 = list(s0); s1[ax] = slice(1, n[ax]+1)
        A, B = I[tuple(s0)], I[tuple(s1)]; g = np.argwhere(A != B); off = np.array([1, 1, 1]); off[ax] = 0; g = g + off
        flip = ~I[tuple(g.T)]; eu, ev = np.eye(3, dtype=int)[u], np.eye(3, dtype=int)[v]
        q = np.stack([ids[tuple((g - d).T)] for d in (eu+ev, ev, 0*eu, eu)], 1); q[flip] = q[flip][:, ::-1]; quads.append(q)
    q = np.concatenate(quads); return verts, np.concatenate([q[:, [0, 1, 2]], q[:, [0, 2, 3]]])

def sphere(c, r, n=14, m=20):
    th = np.linspace(0, np.pi, n); ph = np.linspace(0, 2*np.pi, m, endpoint=False)
    N = np.array([(np.sin(a)*np.cos(p), np.cos(a), np.sin(a)*np.sin(p)) for a in th for p in ph])
    F = [t for i in range(n-1) for j in range(m) for a, b in [(i*m+j, i*m+(j+1) % m)] for t in ((a, b, a+m), (b, b+m, a+m))]
    nn = N/np.asarray(r)*1.0; nn /= np.linalg.norm(nn, axis=1)[:, None]
    return np.asarray(c) + N*np.asarray(r), nn, np.array(F)

def tube(pts, r, m=8):
    P = np.array(pts); T = np.gradient(P, axis=0); T /= np.linalg.norm(T, axis=1)[:, None]; V = []; N = []; F = []
    for i, (p, t) in enumerate(zip(P, T)):
        a = np.cross(t, (0, 0, 1.)); a /= np.linalg.norm(a); b = np.cross(t, a); rr = r*(1 if 0 < i < len(P)-1 else .35)
        for j in range(m):
            w = 2*np.pi*j/m; d = a*np.cos(w) + b*np.sin(w); V.append(p + d*rr); N.append(d)
    for i in range(len(P)-1):
        for j in range(m):
            a, b = i*m+j, i*m+(j+1) % m; F += [(a, b, a+m), (b, b+m, a+m)]
    return np.array(V), np.array(N), np.array(F)

def build(species, res=.0055, seed=0, fur=0):
    """-> (rig, parts). part: dict(name, pos, nrm, col, tri, joints(N,4), weights(N,4), rough, sheen)
    fur: number of fuzz strands (0 = off, use shell fur in the engine instead)"""
    rig = Rig(species); bl = blobs(rig); ix = rig.idx; rng = np.random.default_rng(seed)
    ends = np.concatenate([np.array([a-ra, a+ra, c-rb, c+rb]) for _, a, c, ra, rb, _ in bl]); lo = ends.min(0) - 3*res; hi = ends.max(0) + 3*res
    dim = np.ceil((hi-lo)/res).astype(int) + 1
    G = np.stack(np.meshgrid(*[np.arange(d) for d in dim], indexing="ij"), -1).reshape(-1, 3)*res + lo
    V = np.concatenate([field(p, bl)[0] for p in np.array_split(G, max(1, len(G)//200000))]).reshape(dim)
    P, T = surface_nets(V, lo, res); _, d = field(P, bl)
    g = np.stack([field(P + e, bl)[0] - field(P - e, bl)[0] for e in np.eye(3)*1e-3], 1); N = g/np.linalg.norm(g, axis=1)[:, None]
    nj = len(rig.names); W = np.zeros((len(P), nj)); rel = np.exp(-(d - d.min(1, keepdims=True))/.010)
    for i, x in enumerate(bl): W[:, ix[x[0]]] = np.maximum(W[:, ix[x[0]]], rel[:, i])
    J = np.argsort(-W, 1)[:, :4]; w = np.take_along_axis(W, J, 1); w /= w.sum(1, keepdims=True)
    cw = np.exp(-(d - d.min(1, keepdims=True))/.0025); cw /= cw.sum(1, keepdims=True); C = cw @ np.array([x[5] for x in bl], float)
    acc = np.array(species["accent"]); H = rig.head_c
    def patch(m, col): C[:] = C*(1-m[:, None]) + np.array(col)*m[:, None]
    sm = lambda x: np.clip(x, 0, 1)**2*(3-2*np.clip(x, 0, 1))
    be = rig.rest["belly"]; hb = species["body"]      # tummy patch = underside when standing, front when sitting
    torso = d[:, :3].min(1) <= d[:, 3:].min(1) + .002
    patch(sm((-N[:, 1]-.55)*5)*torso*(np.abs(P[:, 0]) < .062*hb), acc)
    for i, x in enumerate(bl):
        near = d[:, i] <= d.min(1) + 1e-4
        if x[0].startswith("paw"): patch(near*sm((-N[:, 1]-.72)*8), acc)
        if x[0].startswith("ear") and species["ear"]["kind"] != "floppy": patch(near*sm((N[:, 2]-.62)*5), acc)
    C = np.clip(C*(1 + rng.normal(0, .035, (len(P), 1))), 0, 1)
    parts = [dict(name="fur", pos=P, nrm=N, col=C, tri=T, joints=J, weights=w, rough=1.0, sheen=True)]
    rig.set_support(parts[0])
    def front(x, y):               # march from the front on to the face
        p = np.array([x, y, .5])
        for _ in range(60): p[2] -= field(p[None], bl)[0][0]
        return p
    parts += attach_face(rig, front, species["fur"], species["nose"])
    if fur: parts.append(fuzz(parts[0], fur, rng))
    return rig, parts

def fuzz(p, count, rng, length=.0085, width=.0011):
    """Real geometry plush pile: one thin triangle per strand, skinned like the surface under it.
    Both windings share the vertices, so strands are lit like the skin from either side."""
    A = p["pos"][p["tri"]]; ar = np.linalg.norm(np.cross(A[:, 1]-A[:, 0], A[:, 2]-A[:, 0]), axis=1); t = p["tri"][rng.choice(len(ar), count, p=ar/ar.sum())]
    b = rng.dirichlet((1, 1, 1), count); mix = lambda x: (x[t]*b[..., None]).sum(1); P, N, C = mix(p["pos"]), mix(p["nrm"]), mix(p["col"])
    N /= np.linalg.norm(N, axis=1)[:, None]; k = t[np.arange(count), b.argmax(1)]
    d = N + rng.normal(0, .42, N.shape) + (0, -.25, 0); d /= np.linalg.norm(d, axis=1)[:, None]; s = np.cross(d, rng.normal(size=d.shape)); s /= np.linalg.norm(s, axis=1)[:, None]
    L = length*rng.uniform(.6, 1.1, (count, 1)); V = np.stack([P - s*width/2 - N*.0008, P + s*width/2 - N*.0008, P + d*L], 1).reshape(-1, 3); r3 = lambda x: np.repeat(x, 3, 0)
    tint = np.tile([1.0, 1.0, 1.22], count)[:, None]*r3(rng.normal(1, .05, (count, 1)))
    return dict(name="fuzz", pos=V, nrm=r3(N), col=np.clip(r3(C)*tint, 0, 1), tri=np.concatenate([(q := np.arange(3*count).reshape(-1, 3)), q[:, ::-1]]), joints=r3(p["joints"][k]), weights=r3(p["weights"][k]), rough=1., sheen=False)

def attach_face(rig, front, fur, nose):
    """Rigged bead eyes, brows, nose and mouth. front(x, y) -> point on the face surface.
    Works on generated meshes too: ask the image model for a plush with a BLANK face."""
    parts = []; ix = rig.idx; H = rig.head_c; hr = rig.sp["head_r"]; er = hr*.135; hx = H[0]
    def rigid(name, m, j, col, rough):
        p, n, t = m; jj = np.zeros((len(p), 4), int); jj[:, 0] = ix[j]; ww = np.zeros((len(p), 4)); ww[:, 0] = 1
        parts.append(dict(name=name, pos=p, nrm=n, col=np.tile(np.array(col, float), (len(p), 1)), tri=t, joints=jj, weights=ww, rough=rough, sheen=False))
    for s, x in SIDES:
        c = front(*rig.rest["eye_"+s][:2]); rig.move("eye_"+s, c); rig.move("glint_"+s, c)
        rigid("eye", sphere(c, (er, er*1.18, er*.62)), "eye_"+s, (.02, .012, .012), .08)
        rigid("glint", sphere(c + (er*.30, er*.45, er*.52), er*.24, 8, 10), "glint_"+s, (1, 1, 1), .3)
        c = front(*rig.rest["brow_"+s][:2]); rig.move("brow_"+s, c)
        pts = [front(c[0]+q, c[1] - 1.2*q*q/hr) + (0, 0, .0025) for q in np.linspace(-hr*.15, hr*.15, 7)]
        rigid("brow", tube(pts, hr*.030), "brow_"+s, np.array(fur)*.38, .9)
    rigid("nose", sphere(front(hx, H[1] - hr*.17) + (0, 0, .001), (hr*.13, hr*.09, hr*.09)), "head", nose, .25)
    ww = hr*.24; my = H[1] - hr*.42; pts = [front(hx+q, my) + (0, 0, .0030) for q in np.linspace(-ww, ww, 13)]
    p, n, t = tube(pts, hr*.026); f = np.clip((p[:, 0]-hx)/ww, -1, 1)
    jj = np.zeros((len(p), 4), int); jj[:, 0] = ix["mouth"]; jj[:, 1] = np.where(f > 0, ix["mouth_L"], ix["mouth_R"])
    wt = np.zeros((len(p), 4)); wt[:, 1] = f*f; wt[:, 0] = 1 - f*f
    parts.append(dict(name="mouth", pos=p, nrm=n, col=np.tile(np.array(nose, float)*.8, (len(p), 1)), tri=t, joints=jj, weights=wt, rough=.8, sheen=False))
    c = front(hx, H[1] - hr*.56); rig.move("mouth_open", c); rigid("mouth_in", sphere(c, (hr*.15, hr*.13, hr*.05)), "mouth_open", (.42, .10, .12), .7)
    return parts
