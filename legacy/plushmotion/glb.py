"""Small GLB writer/reader (numpy + struct only)."""
import json, struct
import numpy as np
CT = {5120: "i1", 5121: "u1", 5122: "i2", 5123: "u2", 5125: "u4", 5126: "f4"}; NC = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

class Buf:
    def __init__(self, js=None, data=b""): self.js = js or {"asset": {"version": "2.0", "generator": "plushmotion"}, "accessors": [], "bufferViews": []}; self.b = bytearray(data)
    def add(self, a, ct, typ, target=None, minmax=False, norm=False):
        a = np.asarray(a).astype("<" + CT[ct]); self.b += b"\0"*(-len(self.b) % 4)
        v = {"buffer": 0, "byteOffset": len(self.b), "byteLength": a.nbytes}
        if target: v["target"] = target
        self.js.setdefault("bufferViews", []).append(v); self.b += a.tobytes()
        x = {"bufferView": len(self.js["bufferViews"])-1, "componentType": ct, "count": len(a), "type": typ}
        if norm: x["normalized"] = True
        if minmax: q = a.reshape(len(a), -1); x["min"] = q.min(0).tolist(); x["max"] = q.max(0).tolist()
        self.js.setdefault("accessors", []).append(x); return len(self.js["accessors"])-1
    def save(self, path):
        self.b += b"\0"*(-len(self.b) % 4); self.js["buffers"] = [{"byteLength": len(self.b)}]
        j = json.dumps(self.js, separators=(",", ":")).encode(); j += b" "*(-len(j) % 4)
        with open(path, "wb") as f: f.write(struct.pack("<III", 0x46546C67, 2, 28+len(j)+len(self.b)) + struct.pack("<II", len(j), 0x4E4F534A) + j + struct.pack("<II", len(self.b), 0x004E4942) + self.b)

def read(path):
    with open(path, "rb") as f: d = f.read()
    if len(d) < 28: raise ValueError(f"{path} is not a .glb file")
    m, _, _ = struct.unpack_from("<III", d)
    if m != 0x46546C67: raise ValueError(f"{path} is not a .glb file")
    n, _ = struct.unpack_from("<II", d, 12); js = json.loads(d[20:20+n]); o = 20+n
    k, _ = struct.unpack_from("<II", d, o); return Buf(js, d[o+8:o+8+k])
def accessor(g, i):
    a = g.js["accessors"][i]; v = g.js["bufferViews"][a["bufferView"]]; t = np.dtype("<" + CT[a["componentType"]]); nc = NC[a["type"]]
    st = v.get("byteStride", t.itemsize*nc); o = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    r = np.lib.stride_tricks.as_strided(np.frombuffer(bytes(g.b[o:o+st*(a["count"]-1)+t.itemsize*nc]), "u1"), (a["count"], t.itemsize*nc), (st, 1))
    r = np.frombuffer(r.tobytes(), t).reshape(a["count"], nc)
    if a.get("normalized"): r = r/np.iinfo(t).max
    return r

def add_animation(g, name, times, tracks, node):
    """tracks: {key: (T|None, Q|None, S|None)}, node: key -> node index. Constant channels are dropped to one key."""
    ti = g.add(times.astype("f4"), 5126, "SCALAR", minmax=True); t1 = None; A = {"name": name, "samplers": [], "channels": []}
    for k, trs in tracks.items():
        for v, path, typ in zip(trs, ("translation", "rotation", "scale"), ("VEC3", "VEC4", "VEC3")):
            if v is None: continue
            const = np.ptp(v, axis=0).max() < 1e-6
            if const and t1 is None: t1 = g.add(times[:1].astype("f4"), 5126, "SCALAR", minmax=True)
            A["samplers"].append({"input": t1 if const else ti, "output": g.add(v[:1] if const else v, 5126, typ), "interpolation": "LINEAR"})
            A["channels"].append({"sampler": len(A["samplers"])-1, "target": {"node": node[k], "path": path}})
    g.js.setdefault("animations", []).append(A)

def _q16(w):
    q = np.floor(w*65535 + .5); i = q.argmax(1); q[np.arange(len(q)), i] += 65535 - q.sum(1); return q

def copy_materials(dst, src):
    """Carry materials, textures and images of a source GLB over. Returns the number of materials."""
    s = src.js
    for k in ("materials", "textures", "samplers", "extensionsUsed", "extensionsRequired"):
        if s.get(k): dst.js[k] = json.loads(json.dumps(s[k]))
    for im in s.get("images", []):
        im = dict(im)
        if "bufferView" in im:
            v = s["bufferViews"][im["bufferView"]]; o = v.get("byteOffset", 0); dst.b += b"\0"*(-len(dst.b) % 4)
            dst.js["bufferViews"].append({"buffer": 0, "byteOffset": len(dst.b), "byteLength": v["byteLength"]}); dst.b += src.b[o:o+v["byteLength"]]; im["bufferView"] = len(dst.js["bufferViews"])-1
        dst.js.setdefault("images", []).append(im)
    return len(dst.js.get("materials", []))

def write_model(path, rig, parts, clips, source=None):
    """clips: [(name, times, tracks)]. source: Buf whose materials are used by parts with 'src_mat'."""
    g = Buf(); js = g.js; prims = []
    if source: copy_materials(g, source)
    mats = js.setdefault("materials", []); node = {n: i for i, n in enumerate(rig.names)}
    for p in parts:
        if p.get("src_mat") is not None: mi = p["src_mat"]
        else: mi = len(mats); mats.append({})
        m = {"name": p["name"], "pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": p["rough"]}}
        if p["sheen"]: m["extensions"] = {"KHR_materials_sheen": {"sheenColorFactor": [.45, .40, .36], "sheenRoughnessFactor": .55}}
        if p.get("two"): m["doubleSided"] = True
        if p.get("src_mat") is None: mats[mi] = m
        lin = np.clip(p["col"], 0, 1)**2.2
        prims.append({"attributes": {"POSITION": g.add(p["pos"], 5126, "VEC3", 34962, True), "NORMAL": g.add(p["nrm"], 5126, "VEC3", 34962),
            "COLOR_0": g.add(np.round(np.c_[lin, np.ones(len(lin))]*65535), 5123, "VEC4", 34962, norm=True), "JOINTS_0": g.add(p["joints"], 5121, "VEC4", 34962), "WEIGHTS_0": g.add(_q16(p["weights"]), 5123, "VEC4", 34962, norm=True)},
            "indices": g.add(p["tri"].reshape(-1), 5125, "SCALAR", 34963), "material": mi})
        if p.get("uv") is not None: prims[-1]["attributes"]["TEXCOORD_0"] = g.add(p["uv"], 5126, "VEC2", 34962)
    ib = np.tile(np.eye(4), (len(rig.names), 1, 1))
    for n, i in node.items(): ib[i, 3, :3] = -rig.rest[n]                   # column major
    js["nodes"] = [{"name": n, "translation": rig.offset[n].tolist()} for n in rig.names]
    for n in rig.names:
        if rig.parent[n]: js["nodes"][node[rig.parent[n]]].setdefault("children", []).append(node[n])
    js["skins"] = [{"joints": list(range(len(rig.names))), "skeleton": 0, "inverseBindMatrices": g.add(ib.reshape(-1, 16), 5126, "MAT4")}]
    js["nodes"].append({"name": "plush", "mesh": 0, "skin": 0}); js["meshes"] = [{"name": "plush", "primitives": prims}]; 
    js["scenes"] = [{"nodes": [0, len(js["nodes"])-1]}]; js["scene"] = 0; js["extensionsUsed"] = sorted({*js.get("extensionsUsed", []), "KHR_materials_sheen"})
    for name, t, tr in clips: add_animation(g, name, t, tr, node)
    g.save(path)
