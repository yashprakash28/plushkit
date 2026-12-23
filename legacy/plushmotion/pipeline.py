"""Prompt or image or mesh -> finished, animated character. A person only approves the result.

 concept -> mesh -> clean -> fit (rig + skin + face) -> quality gate -> [AI review] -> needs_review -> approved
A failed gate retries with other rig settings, then with a new mesh seed."""
import base64, json, os, re, shutil, subprocess, sys, threading, time, traceback, urllib.request, uuid
from . import engine, model, glb, fit, quality, director
from .rig import Rig
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); LIB = os.path.join(ROOT, "library")
CONCEPT = ("Studio product photo of one cute plush toy {what}, short soft fur, standing on four short legs that are clearly apart, head up, "
           "ears clear of the body, tail visible, facing the camera slightly from the side, plain white background, soft even light. "
           "The face is completely BLANK: no eyes, no eyebrows, no nose, no mouth.")

def config():
    with open(os.path.join(ROOT, "config.json"), encoding="utf-8") as f: return json.load(f)
def _id(name):
    s = re.sub(r"[^a-z0-9]+", "-", str(name).lower()).strip("-")[:40]
    return s or "plush"
def char_dir(i):
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,60}", str(i)): raise KeyError("bad id")
    return os.path.join(LIB, i)
def write(path, o):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f: json.dump(o, f, indent=1)
    os.replace(tmp, path)
def meta(i):
    try:
        with open(os.path.join(char_dir(i), "meta.json"), encoding="utf-8") as f: return json.load(f)
    except FileNotFoundError: raise KeyError(f"no character {i!r}")
def list_characters(status="approved"):
    out = [meta(d) for d in sorted(os.listdir(LIB)) if os.path.exists(os.path.join(LIB, d, "meta.json"))] if os.path.isdir(LIB) else []
    return [m for m in out if status is None or m["status"] == status]
_rigs = {}
def load_rig(i):
    f = os.path.join(char_dir(i), "rig.json")
    if not os.path.exists(f): raise KeyError(f"no character {i!r}")
    k = (i, os.path.getmtime(f))
    if k not in _rigs:
        with open(f, encoding="utf-8") as h: _rigs[k] = Rig.from_dict(json.load(h))
    return _rigs[k]

def clips_for(rig, names):
    out = []
    for e in names:
        s = director.validate({"emotion": e, "energy": director.offline(e)[0]["energy"], "loop": True, "phases": [{"do": x} for x in director.STORY[e]]}); out.append((e, *engine.bake(rig, s, loop=True)))
    return out
def save_character(i, rig, parts, info, source=None, clips=None):
    d = char_dir(i); os.makedirs(d, exist_ok=True); glb.write_model(os.path.join(d, "model.glb"), rig, parts, clips_for(rig, clips or config()["clips"]), source)
    write(os.path.join(d, "rig.json"), rig.to_dict()); write(os.path.join(d, "meta.json"), {"id": i, "created": time.time(), **info}); return d

def _run(cmd, log, **v):
    cmd = [re.sub(r"\{(input|output|seed|prompt|max)\}", lambda m: str(v.get(m.group(1), "")), c) for c in cmd]
    if cmd[0] == "python": cmd[0] = sys.executable
    log("run: " + " ".join(cmd)[:300]); r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=3600)
    if r.returncode: raise RuntimeError(f"{os.path.basename(cmd[0])} failed: {(r.stderr or r.stdout)[-600:]}")
def _post(url, body, key):
    h = {"Content-Type": "application/json", **({"Authorization": "Bearer " + key} if key else {})}
    with urllib.request.urlopen(urllib.request.Request(url, json.dumps(body).encode(), h), timeout=300) as r: return json.load(r)

def make_concept(c, prompt, out, seed, log):
    k = c["image"]; text = CONCEPT.format(what=prompt[:200])
    if k.get("command"): _run(k["command"], log, prompt=text, output=out, seed=seed)
    elif k.get("url"):
        r = _post(k["url"].rstrip("/") + "/images/generations", {"model": k["model"], "prompt": text, "n": 1, "size": "1024x1024", "response_format": "b64_json"}, os.environ.get(k.get("key_env") or ""))
        with open(out, "wb") as f: f.write(base64.b64decode(r["data"][0]["b64_json"]))
    else: return False
    return True
def find_blender(c):
    if c["clean"].get("blender"): return c["clean"]["blender"]
    if (b := shutil.which("blender")): return b
    import glob
    b = sorted(glob.glob(r"C:\Program Files\Blender Foundation\Blender *\blender.exe")); return b[-1] if b else None

def ai_review(c, d, log):
    """Optional vision-model opinion on preview.png (made only when Blender is available)."""
    k = c["vision"]; f = os.path.join(d, "preview.png")
    if not k.get("url") or not os.path.exists(f): return None
    with open(f, "rb") as h: b = base64.b64encode(h.read()).decode()
    q = 'These are poses of one plush toy character. Check: one head, four limbs, face on the front of the head, no torn or melted parts, cute. Reply only JSON {"ok": true|false, "issues": ["..."]}'
    r = _post(k["url"].rstrip("/") + "/chat/completions", {"model": k["model"], "messages": [{"role": "user", "content": [{"type": "text", "text": q}, {"type": "image_url", "image_url": {"url": "data:image/png;base64," + b}}]}]}, os.environ.get(k.get("key_env") or ""))
    try: o = json.loads(re.search(r"\{.*\}", r["choices"][0]["message"]["content"], re.S).group(0)); return {"ok": o.get("ok") is True, "issues": [str(x)[:200] for x in o.get("issues", [])][:10]}
    except (AttributeError, ValueError): return None

def builtin_species(prompt, seed):
    """Fallback when no 3D model is configured: vary a built-in animal. Not generative AI."""
    import numpy as np
    A = engine.load("animals"); p = prompt.lower(); r = np.random.default_rng(seed)
    n = next((k for k, w in (("bunny", ("bunny", "rabbit", "hare")), ("puppy", ("puppy", "dog", "pup")), ("bear", ("bear", "cub", "panda"))) if any(x in p for x in w)), list(A)[int(r.integers(3))]); s = json.loads(json.dumps(A[n]))
    C = {"pink": (.95, .62, .70), "blue": (.45, .62, .88), "white": (.94, .93, .90), "black": (.16, .15, .17), "grey": (.55, .55, .58), "gray": (.55, .55, .58), "green": (.50, .74, .48), "yellow": (.95, .80, .38), "purple": (.66, .52, .84), "red": (.82, .28, .26), "orange": (.93, .55, .25), "brown": (.55, .36, .22)}
    c = next((v for k, v in C.items() if re.search(rf"\b{k}\b", p)), None)
    if c: s["fur"] = list(c); s.pop("ear_color", None); s["accent"] = [1-(1-x)*.35 for x in c]
    s["head_r"] *= float(r.uniform(.94, 1.08)); s["body"] *= float(r.uniform(.95, 1.06)); s["ear"]["len"] *= float(r.uniform(.85, 1.15)); return s

JOBS = {}; _lock = threading.Lock()
class Job:
    def __init__(self, name, prompt="", image=None, mesh=None, seed=1, face=True):
        self.id = f"{_id(name)}-{uuid.uuid4().hex[:6]}"; self.dir = os.path.join(LIB, self.id); os.makedirs(self.dir)
        self.a = dict(prompt=prompt, image=image, mesh=mesh, seed=int(seed), face=face); self.name = str(name)[:60]; self.status = "running"; self.stage = "queued"; self.log_ = []; self.error = None; self.result = None; JOBS[self.id] = self
    def log(self, m): self.log_.append(f"{time.strftime('%H:%M:%S')} {m}")
    def info(self): return dict(id=self.id, name=self.name, status=self.status, stage=self.stage, error=self.error, result=self.result, log=self.log_[-40:])
    def run(self):
        try:
            with _lock: self._run()
        except Exception as e:
            self.status = "failed"; self.error = str(e); self.log("FAILED: " + str(e))
            if not isinstance(e, (fit.FitError, RuntimeError, ValueError)): self.log(traceback.format_exc()[-1500:])
        return self
    def _run(self):
        c = config(); a = self.a; d = self.dir; P = lambda f: os.path.join(d, f); errs = []; tries = 1 if a["mesh"] else c["mesh_retries"]
        for t in range(tries):
            seed = a["seed"] + t; gen = "supplied mesh"; self.stage = "concept"; img = a["image"]
            try:
                if a["mesh"]: raw = a["mesh"]
                elif c["mesh"]["command"]:
                    if not img:
                        img = P("concept.png")
                        if not make_concept(c, a["prompt"] or self.name, img, seed, self.log): raise ValueError("no image given and no image model configured (config.json: image)")
                    self.stage = "mesh"; raw = P("raw.glb"); gen = "AI mesh"; _run(c["mesh"]["command"], self.log, input=img, output=raw, seed=seed)
                else:
                    if img: raise ValueError("an image needs a 3D model: set 'mesh' in config.json (see docs)")
                    self.stage = "mesh"; self.log("no 3D model configured: using the built-in procedural plush generator"); sp = builtin_species(a["prompt"] or self.name, seed); rig, parts = model.build(sp, fur=40000)
                    self.stage = "quality"; q = quality.check(rig, parts); self.finish(rig, parts, q, {"source": "built-in generator", "ai_generated_mesh": False}, None, c); return
                self.stage = "clean"; b = find_blender(c); use = raw
                if b: use = P("clean.glb"); _run([b, "--background", "--factory-startup", "--python", os.path.join("adapters", "blender_clean.py"), "--", "{input}", "{output}", "{max}"], self.log, input=raw, output=use, max=c["clean"]["max_triangles"])
                else: self.log("Blender not found: mesh used as is")
                if not os.path.exists(use): raise RuntimeError("the step finished but wrote no file")
                src, parts0 = fit.load_mesh(use); best = None; self.stage = "rig"
                for k in c["rig"]["attempts"]:
                    try: rig, parts, rep = fit.fit(parts0, face=a["face"], **k)
                    except fit.FitError as e: self.log(f"rig {k}: {e}"); errs.append(str(e)); continue
                    q = quality.check(rig, parts); self.log(f"rig {k}: score {q['score']:.2f} {'pass' if q['ok'] else q['problems']}")
                    if best is None or (q["ok"], -q["score"]) > (best[2]["ok"], -best[2]["score"]): best = (rig, parts, q, rep)
                    if q["ok"]: break
                if best and best[2]["score"] > 6: errs.append("automatic rigging does not fit this body (made for chunky plush shapes with short legs). Use the model's own rig with 'plush.py prompt --target'"); best = None
                if best and (best[2]["ok"] or t == tries-1): self.finish(best[0], best[1], best[2], {"source": gen, "ai_generated_mesh": gen == "AI mesh", "fit": best[3]}, src, c); return
            except (fit.FitError, RuntimeError) as e: errs.append(str(e)); self.log(str(e))
            if t < tries-1: self.log("trying again with a new seed")
        raise RuntimeError("no usable character after all attempts: " + "; ".join(dict.fromkeys(errs)))
    def finish(self, rig, parts, q, info, src, c):
        self.stage = "animate"; save_character(self.id, rig, parts, {"name": self.name, "status": "needs_review", "quality": q, **info}, src); b = find_blender(c)
        if b and c["vision"].get("url"):
            try: _run([b, "--background", "--factory-startup", "--python", os.path.join("adapters", "blender_preview.py"), "--", "{input}", "{output}"], self.log, input=os.path.join(self.dir, "model.glb"), output=os.path.join(self.dir, "preview.png")); info["ai_review"] = ai_review(c, self.dir, self.log)
            except Exception as e: self.log(f"AI review skipped: {e}")
        m = meta(self.id); m["ai_review"] = info.get("ai_review"); write(os.path.join(self.dir, "meta.json"), m); self.result = m; self.status = "needs_review"; self.stage = "waiting for approval"; self.log("ready for approval")

def review(i, approve, note=""):
    m = meta(i); m["status"] = "approved" if approve else "rejected"; m["review_note"] = str(note)[:300]; write(os.path.join(char_dir(i), "meta.json"), m)
    if i in JOBS: JOBS[i].status = m["status"]; JOBS[i].stage = "done"; JOBS[i].result = m
    return m
def ensure_presets(log=print):
    for n, sp in engine.load("animals").items():
        if not os.path.exists(os.path.join(LIB, n, "meta.json")):
            log(f"building preset {n} ..."); rig, parts = model.build(sp, fur=40000); save_character(n, rig, parts, {"name": n.title(), "status": "approved", "source": "built-in preset", "ai_generated_mesh": False, "quality": quality.check(rig, parts)})
