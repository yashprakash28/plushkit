"""Track A bridge: put these motions on ANY rigged GLB (e.g. TRELLIS.2 mesh + SkinTokens rig).
Works on world-space rotation deltas, so the target bones may have any names or rest orientation.
The target must be Y up and stand on four legs in its rest pose; use yaw if it does not face +Z."""
import numpy as np
from . import glb
from .mathx import quat_to_mat, mat_to_quat, ry

BODY = ["hips", "chest", "neck", "head", "ear1_L", "ear2_L", "ear1_R", "ear2_R", "tail1", "tail2"] + [f"{a}_{l}{s}" for l in "FH" for s in "LR" for a in ("up", "lo", "paw")]

def _local(n):
    if "matrix" in n: return np.array(n["matrix"], float).reshape(4, 4).T
    m = np.eye(4); m[:3, :3] = quat_to_mat(n.get("rotation", (0, 0, 0, 1))) @ np.diag(n.get("scale", (1, 1, 1))); m[:3, 3] = n.get("translation", (0, 0, 0)); return m
class Target:
    def __init__(self, path):
        self.g = glb.read(path); N = self.g.js["nodes"]; self.N = N; self.par = [-1]*len(N)
        for i, n in enumerate(N):
            for c in n.get("children", []): self.par[c] = i
        self.L = [_local(n) for n in N]; self.order = []; self.W = [None]*len(N)
        def visit(i): self.order.append(i); self.W[i] = (self.W[self.par[i]] if self.par[i] >= 0 else np.eye(4)) @ self.L[i]; [visit(c) for c in N[i].get("children", [])]
        for i in range(len(N)):
            if self.par[i] < 0: visit(i)
        if not self.g.js.get("skins"): raise ValueError("This GLB has no skeleton. Rig it first.")
        self.joints = self.g.js["skins"][0]["joints"]; self.name = {N[i].get("name", f"node{i}"): i for i in range(len(N))}
    def bones(self): return [(self.N[i].get("name", f"node{i}"), self.W[i][:3, 3], self.N[self.par[i]].get("name") if self.par[i] >= 0 else None) for i in self.joints]
    def skin_points(self, k=2500):
        n = next(n for n in self.N if "skin" in n); P = []; J = []; Wt = []
        for p in self.g.js["meshes"][n["mesh"]]["primitives"]:
            a = p["attributes"]; P.append(glb.accessor(self.g, a["POSITION"])); J.append(glb.accessor(self.g, a["JOINTS_0"])); Wt.append(glb.accessor(self.g, a["WEIGHTS_0"]))
        P, J, Wt = map(np.concatenate, (P, J, Wt)); s = max(1, len(P)//k); sk = self.g.js["skins"][n["skin"]]
        ib = glb.accessor(self.g, sk["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1).astype(float); h = np.c_[P, np.ones(len(P))][::s]
        return np.einsum("vkij,vj->vki", ib[J[::s]], h), J[::s], Wt[::s], sk["joints"]

def apply(path_in, path_out, rig, clips, bone_map, yaw=0., ground=True):
    """bone_map: {template joint: target bone name}. clips: [(name, times, tracks)] from engine.bake"""
    T = Target(path_in); bad = [v for v in bone_map.values() if v not in T.name]
    if bad: raise ValueError(f"bones not in the GLB: {bad}")
    if (bad := [k for k in bone_map if k not in BODY]): raise ValueError(f"not template joints: {bad}")
    if "hips" not in bone_map: raise ValueError("map at least 'hips'")
    M = {T.name[v]: k for k, v in bone_map.items()}; Y = ry(yaw); hipi = T.name[bone_map["hips"]]
    k = T.W[hipi][1, 3]/rig.rest["hips"][1]; sk = T.skin_points() if ground else None
    if sk:
        v0 = np.einsum("vk,vki->vi", sk[2], np.einsum("vkij,vkj->vki", np.array([T.W[i] for i in sk[3]])[sk[1]], sk[0]))[:, 1].min()
    affected = set(M)
    for name, times, tr in clips:
        F = len(times); out = {i: ([], []) for i in affected}
        for f in range(F):
            R = {}; p = {}
            for n in rig.names:                                                   # template world pose
                q = rig.parent[n]; t, r = tr[n][0][f], quat_to_mat(tr[n][1][f])
                R[n] = R[q] @ r if q else r; p[n] = p[q] + R[q] @ t if q else t
            for lift in ((0., None) if sk else (0.,)):
                if lift is None:                                                  # second pass: stand on the floor again
                    m = np.array([W[i] for i in sk[3]])[sk[1]]; y = np.einsum("vk,vki->vi", sk[2], np.einsum("vkij,vkj->vki", m, sk[0]))[:, 1].min()
                    lift = v0 + tr["root"][0][f][1]*k - y
                W = [None]*len(T.N); loc = {}
                for i in T.order:
                    pw = W[T.par[i]] if T.par[i] >= 0 else np.eye(4); w = pw @ T.L[i]
                    if i in M:
                        sc = np.linalg.norm(T.W[i][:3, :3], axis=0); r = Y @ R[M[i]] @ Y.T @ (T.W[i][:3, :3]/sc); w[:3, :3] = r*sc
                        if i == hipi: w[:3, 3] = T.W[i][:3, 3] + Y @ ((p["hips"] - rig.rest["hips"])*k) + (0, lift, 0)
                        l = np.linalg.inv(pw) @ w; s = np.linalg.norm(l[:3, :3], axis=0); loc[i] = (l[:3, 3], mat_to_quat(l[:3, :3]/s))
                    W[i] = w
            for i in affected: out[i][0].append(loc[i][0]); out[i][1].append(loc[i][1])
        tracks = {}
        for i, (t, q) in out.items():
            q = np.array(q)
            for j in range(1, F):
                if q[j] @ q[j-1] < 0: q[j] = -q[j]
            tracks[i] = (np.array(t) if i == hipi else None, q, None)
        for i in affected:
            if "matrix" in T.N[i]:                                                # glTF forbids animating matrix nodes
                l = T.L[i]; s = np.linalg.norm(l[:3, :3], axis=0); del T.N[i]["matrix"]; T.N[i].update(translation=l[:3, 3].tolist(), rotation=mat_to_quat(l[:3, :3]/s).tolist(), scale=s.tolist())
        glb.add_animation(T.g, name, times, tracks, {i: i for i in tracks})
    T.g.save(path_out)
