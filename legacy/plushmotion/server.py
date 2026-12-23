"""REST API + browser studio. Standard library only.
Binds to this PC by default. Set PLUSH_TOKEN before exposing it with --host 0.0.0.0."""
import base64, hmac, json, mimetypes, os, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import numpy as np
from . import engine, director, pipeline as pl, glb
STUDIO = os.path.join(pl.ROOT, "studio"); MAX = 96*1024*1024

def motion_json(rig, times, tracks):
    """Compact clip: only channels that move. Same layout as glTF tracks."""
    J = {}
    for j, trs in tracks.items():
        o = {k: (v[:1] if np.ptp(v, axis=0).max() < 1e-5 else v).round(5).tolist() for k, v in zip("trs", trs)}
        if not np.allclose(trs[2], 1, atol=1e-5) or j.split("_")[0] in ("hips", "belly", "chest", "eye", "glint", "cheek", "mouth"): pass
        else: o.pop("s")
        J[j] = o
    return {"fps": 30, "frames": len(times), "joints": J}

def make_motion(b):
    t0 = time.perf_counter(); rig = pl.load_rig(b.get("character", "bear")); c = pl.config()["llm"]
    if b.get("script") is not None: s, src = director.validate(b["script"]), "script"
    else:
        p = str(b.get("prompt", "")).strip()
        if not p: raise ValueError("send 'prompt' or 'script'")
        s, src = director.direct(p, c.get("url") or None, c.get("model") or None, os.environ.get(c.get("key_env") or ""))
    t1 = time.perf_counter(); seed = int(b.get("seed", 1)); clip = engine.bake(rig, s, seed=seed, loop=bool(s.get("loop")))
    return rig, s, clip, {"source": src, "script_ms": round((t1-t0)*1e3), "motion_ms": round((time.perf_counter()-t1)*1e3), "seconds": round(float(clip[0][-1]), 2)}

class H(BaseHTTPRequestHandler):
    server_version = "PlushMotion/1.0"
    def log_message(self, *a): pass
    def out(self, code, body, ct="application/json"):
        if not isinstance(body, (bytes, bytearray)): body = json.dumps(body, separators=(",", ":"), default=float).encode()
        self.send_response(code); self.send_header("Content-Type", ct); self.send_header("Content-Length", str(len(body))); self.send_header("Cache-Control", "no-cache"); self.end_headers(); self.wfile.write(body)
    def ok(self):
        tok = os.environ.get("PLUSH_TOKEN")
        if tok and not hmac.compare_digest(self.headers.get("Authorization", "").encode(), ("Bearer " + tok).encode()): self.out(401, {"error": "missing or wrong token"}); return False
        return True
    def go(self, fn):
        try: fn()
        except KeyError as e: self.out(404, {"error": str(e).strip("'\"")})
        except (ValueError, TypeError) as e: self.out(400, {"error": str(e)})
        except (BrokenPipeError, ConnectionError): pass
        except Exception as e: self.out(500, {"error": f"{type(e).__name__}: {e}"})
    def do_GET(self): self.go(self.get)
    def do_POST(self): self.go(self.post)
    def get(self):
        p = self.path.split("?")[0]; q = p.strip("/").split("/")
        if q[0] == "v1":
            if not self.ok(): return
            if q[1:] == ["health"]:
                c = pl.config(); return self.out(200, {"ok": True, "llm": bool(c["llm"]["url"] or os.environ.get("PLUSH_LLM_URL")), "mesh_model": bool(c["mesh"]["command"]), "blender": bool(pl.find_blender(c))})
            if q[1:] == ["characters"]: return self.out(200, pl.list_characters(None if "all=1" in self.path else "approved"))
            if len(q) == 4 and q[1] == "characters" and q[3] in ("model.glb", "rig.json", "meta.json"):
                f = os.path.join(pl.char_dir(q[2]), q[3])
                if not os.path.exists(f): raise KeyError("not found")
                with open(f, "rb") as h: return self.out(200, h.read(), "model/gltf-binary" if q[3].endswith("glb") else "application/json")
            if len(q) == 3 and q[1] == "jobs":
                if q[2] not in pl.JOBS: raise KeyError("no such job")
                return self.out(200, pl.JOBS[q[2]].info())
            if q[1:] == ["vocabulary"]: return self.out(200, {"emotions": list(engine.EMO), "actions": list(engine.ACT), "controls": engine.CTL["controls"]})
            raise KeyError("unknown endpoint")
        f = os.path.realpath(os.path.join(STUDIO, p.strip("/") or "index.html"))
        if not f.startswith(os.path.realpath(STUDIO) + os.sep) or not os.path.isfile(f): raise KeyError("not found")
        with open(f, "rb") as h: self.out(200, h.read(), "text/javascript" if f.endswith(".js") else mimetypes.guess_type(f)[0] or "application/octet-stream")
    def post(self):
        if not self.ok(): return
        n = int(self.headers.get("Content-Length", 0))
        if n > MAX: self.close_connection = True; return self.out(413, {"error": "request too large"})
        if "application/json" not in self.headers.get("Content-Type", ""): self.close_connection = True; return self.out(415, {"error": "send application/json"})   # also stops cross-site form posts
        b = json.loads(self.rfile.read(n) or b"{}"); q = self.path.split("?")[0].strip("/").split("/")
        if not isinstance(b, dict): raise ValueError("send a JSON object")
        if q == ["v1", "motions"]:
            rig, s, clip, info = make_motion(b)
            if b.get("format") == "glb":                                  # animation-only GLB
                g = glb.Buf(); g.js["nodes"] = [{"name": k, "translation": rig.offset[k].tolist()} for k in rig.names]; ix = rig.idx
                for k in rig.names:
                    if rig.parent[k]: g.js["nodes"][ix[rig.parent[k]]].setdefault("children", []).append(ix[k])
                g.js["scenes"] = [{"nodes": [0]}]; g.js["scene"] = 0; glb.add_animation(g, "prompt", *clip, ix)
                fd, f = tempfile.mkstemp(".glb"); os.close(fd)
                try:
                    g.save(f)
                    with open(f, "rb") as h: return self.out(200, h.read(), "model/gltf-binary")
                finally: os.remove(f)
            return self.out(200, {"script": s, "info": info, **({} if b.get("format") == "script" else {"motion": motion_json(rig, *clip)})})
        if q == ["v1", "jobs"]:
            f = {}
            for k, ext in (("image", ".png"), ("mesh", ".glb")):
                if b.get(k + "_base64"):
                    fd, path = tempfile.mkstemp(ext)
                    with os.fdopen(fd, "wb") as h: h.write(base64.b64decode(b[k + "_base64"].split(",")[-1]))
                    f[k] = path
            j = pl.Job(b.get("name") or "plush", str(b.get("prompt", "")), f.get("image"), f.get("mesh"), b.get("seed", 1), b.get("face", True) is not False)
            threading.Thread(target=j.run, daemon=True).start(); return self.out(202, j.info())
        if len(q) == 4 and q[:2] == ["v1", "characters"] and q[3] == "review": return self.out(200, pl.review(q[2], b.get("approve") is True, b.get("note", "")))
        raise KeyError("unknown endpoint")

def serve(host="127.0.0.1", port=8760):
    if host not in ("127.0.0.1", "localhost") and not os.environ.get("PLUSH_TOKEN"): raise SystemExit("Set PLUSH_TOKEN before exposing the server to the network.")
    s = ThreadingHTTPServer((host, port), H); s.daemon_threads = True; return s
