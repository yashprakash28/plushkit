"""python tests/test_kit.py   (works offline; the C++ check runs only when g++ is available)"""
import base64, json, os, shutil, subprocess, sys, tempfile, threading, time, unittest, urllib.error, urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, R)
import numpy as np
from plushmotion import engine, model, director, fit, quality, glb, pipeline as pl, server, retarget
TMP = tempfile.mkdtemp(); pl.LIB = os.path.join(TMP, "lib"); os.makedirs(pl.LIB); CFG = json.load(open(os.path.join(R, "config.json"), encoding="utf-8")); pl.config = lambda: CFG
A = engine.load("animals"); BEAR = model.build(A["bear"], res=.007); LLM = []
def bare(turn=True, name=None):
    f = BEAR[1][0]; p = f["pos"]
    if turn: p = p @ np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0.]]).T * 3.1 + (5, 2, -1)
    g = glb.Buf(); g.js.update(nodes=[{"mesh": 0}], scenes=[{"nodes": [0]}], scene=0, materials=[{"name": "tex", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}], textures=[{"source": 0}])
    png = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="); g.js["images"] = [{"mimeType": "image/png", "bufferView": 0}]; g.js["bufferViews"].append({"buffer": 0, "byteOffset": 0, "byteLength": len(png)}); g.b += png
    g.js["meshes"] = [{"primitives": [{"material": 0, "indices": g.add(f["tri"].reshape(-1), 5125, "SCALAR"), "attributes": {"POSITION": g.add(p, 5126, "VEC3", minmax=True), "TEXCOORD_0": g.add(np.random.rand(len(p), 2), 5126, "VEC2")}}]}]
    path = os.path.join(TMP, name or f"bare{turn}.glb"); g.save(path); return path
class Mock(BaseHTTPRequestHandler):                       # plays both an LLM server and ComfyUI
    def log_message(self, *a): pass
    def send(self, b, ct="application/json"): self.send_response(200); self.send_header("Content-Length", str(len(b))); self.send_header("Content-Type", ct); self.end_headers(); self.wfile.write(b)
    def do_POST(self):
        b = self.rfile.read(int(self.headers["Content-Length"])); p = self.path
        if p.endswith("/chat/completions"): LLM.append(json.loads(b)); return self.send(json.dumps({"choices": [{"message": {"content": Mock.replies.pop(0)}}]}).encode())
        if p.endswith("/images/generations"): return self.send(json.dumps({"data": [{"b64_json": base64.b64encode(b"img").decode()}]}).encode())
        if p == "/upload/image": return self.send(b'{"name":"up.png"}')
        if p == "/prompt": Mock.wf = json.loads(b)["prompt"]; return self.send(b'{"prompt_id":"1"}')
    def do_GET(self):
        if self.path.startswith("/history"): return self.send(json.dumps({"1": {"status": {"status_str": "success"}, "outputs": {"9": {"3d": [{"filename": "m.glb", "type": "output"}]}}}}).encode())
        self.send(open(bare(), "rb").read(), "model/gltf-binary")
def http(p, b=None, h=None, raw=False):
    q = urllib.request.Request(URL + p, None if b is None else (b if raw else json.dumps(b).encode()), h or {"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(q, timeout=60) as r: d = r.read(); return r.status, json.loads(d) if "json" in r.headers["Content-Type"] else d
    except urllib.error.HTTPError as e: return e.code, json.loads(e.read())
def setUpModule():
    global URL, MOCK
    m = HTTPServer(("127.0.0.1", 0), Mock); threading.Thread(target=m.serve_forever, daemon=True).start(); MOCK = f"http://127.0.0.1:{m.server_port}"
    pl.save_character("bear", *BEAR, {"name": "Bear", "status": "approved"}, clips=["neutral"]); s = server.serve(port=0); threading.Thread(target=s.serve_forever, daemon=True).start(); URL = f"http://127.0.0.1:{s.server_port}"
def tearDownModule(): shutil.rmtree(TMP, ignore_errors=True)

class Kit(unittest.TestCase):
    def test_prompts(self):
        for p, e in (("it is sulking", "sulky"), ("ate too much, full tummy", "full"), ("so happy!", "happy"), ("sad and crying", "sad"), ("not happy", "sad"), ("unhappy bear", "sad"), ("xyzzy plugh", "curious"), ("", "curious")): self.assertEqual(director.offline(p)[0]["emotion"], e, p)
        self.assertIn("spin", [x["do"] for x in director.offline("excited, spins around with a twirl")[0]["phases"]])
    def test_validator(self):
        for bad in ([], {"emotion": "x"}, {"code": "rm"}, {"phases": [{"do": "nope"}]}, {"phases": [{"do": "custom", "keys": [{"t": 1}, {"t": 0}]}]}, {"overrides": {"sit": "1"}}, {"overrides": {"bogus": 1}}, {"energy": float("nan")}, {"phases": [{"do": "nod"}]*13}, {"emotion": []}):
            with self.assertRaises(director.ScriptError): director.validate(bad)
        self.assertEqual(director.validate({"energy": 99, "overrides": {"sit": 50}})["overrides"]["sit"], 1)
    def test_extreme_motion_is_finite(self):
        r = np.random.default_rng(0); rt = engine.Runtime(BEAR[0], 5)
        for _ in range(25):
            K = list(r.choice(engine.NAMES, 5)); s = director.validate({"emotion": str(r.choice(list(engine.EMO))), "energy": 1, "phases": [{"do": "custom", "amount": 1.5, "keys": [{"t": .1*i, **{k: float(r.uniform(-200, 200)) for k in K}} for i in range(1, 6)]}, {"do": "spin"}]}); rt.play(s)
            for _ in range(12):
                for t, q, sc in rt.update(.05).values(): self.assertTrue(np.isfinite(t).all() and np.isfinite(sc).all() and abs(np.linalg.norm(q)-1) < 1e-6 and np.abs(t).max() < 1)
    def test_loop_has_no_seam(self):
        t, tr = engine.bake(BEAR[0], director.validate({"emotion": "happy", "loop": True, "phases": [{"do": "small_hop"}]}), loop=True)
        for T, Q, S in tr.values(): self.assertLess(np.abs(T[0]-T[-1]).max() + np.abs(S[0]-S[-1]).max() + min(np.abs(Q[0]-Q[-1]).max(), np.abs(Q[0]+Q[-1]).max()), 1e-6)
    def test_rig_save_load(self):
        r = pl.Rig.from_dict(json.loads(json.dumps(BEAR[0].to_dict()))); a, b = (engine.bake(x, {"emotion": "full"}, 2)[1] for x in (r, BEAR[0]))
        self.assertLess(max(np.abs(a[j][0]-b[j][0]).max() for j in a), 1e-4)
    def test_switching_script_never_jumps(self):
        rt = engine.Runtime(BEAR[0], 2); prev = None; big = 0
        for e in ("happy", "sulky", "excited", "full", "sleepy", "angry"):
            rt.play({"emotion": e, "energy": .5})
            for _ in range(40):
                p = rt.update(1/60)["hips"][0]
                if prev is not None: big = max(big, np.abs(p-prev).max())
                prev = p
        self.assertLess(big, .02)
    def test_autorig(self):
        g, parts = fit.load_mesh(bare()); rig, out, rep = fit.fit(parts); self.assertEqual((abs(rep["turned"]), rep["ears"]), (90, "round"))
        q = quality.check(rig, out); self.assertTrue(q["ok"], q); self.assertGreater(q["metrics"]["stretch_p999"], 1)                       # >1 proves that the mesh was measured
        k = fit.HEIGHT/np.ptp(BEAR[1][0]["pos"][:, 1]); self.assertLess(abs(rig.rest["head"][1] - (BEAR[0].rest["head"][1]-BEAR[1][0]["pos"][:, 1].min())*k), .015); self.assertAlmostEqual(rig.rest["paw_FL"][0]/k, BEAR[0].rest["paw_FL"][0], delta=.01)
        w = out[0]["weights"]; self.assertTrue(np.allclose(w.sum(1), 1))
    def test_quality_gate_catches_bad_skin(self):
        g, parts = fit.load_mesh(bare()); rig, out, _ = fit.fit(parts); out[0]["joints"] = np.random.default_rng(0).permutation(out[0]["joints"]); self.assertFalse(quality.check(rig, out)["ok"])
    def test_unriggable_mesh_is_refused(self):
        from plushmotion.model import sphere
        v, n, t = sphere((0, 0, 0), (1, 1, 1))
        with self.assertRaises(fit.FitError): fit.fit([dict(name="x", pos=v, tri=t, col=np.ones_like(v), uv=None, src_mat=None, rough=1, sheen=False)])
    def test_llm_repair_and_fallback(self):
        Mock.replies = ['{"emotion":"grumpy"}', 'Sure!\n```json\n{"emotion":"sulky","phases":[{"do":"huff"}]}\n```']; s, src = director.direct("sulk", MOCK + "/v1", "m"); self.assertEqual((s["emotion"], src), ("sulky", "llm")); self.assertIn("unknown emotion", LLM[-1]["messages"][-1]["content"])
        s, src = director.direct("so happy", "http://127.0.0.1:9", "m"); self.assertEqual(s["emotion"], "happy"); self.assertIn("LLM failed", src)
    def test_api(self):
        c, r = http("/v1/motions", {"character": "bear", "prompt": "it is sulking"}); self.assertEqual((c, r["script"]["emotion"]), (200, "sulky")); self.assertEqual(len(r["motion"]["joints"]), 38)
        c, d = http("/v1/motions", {"prompt": "happy", "format": "glb"}); self.assertEqual(d[:4], b"glTF")
        for p, b, code in (("/v1/motions", {"character": "../x", "prompt": "a"}, 404), ("/v1/motions", {}, 400), ("/v1/motions", {"script": {"emotion": "zz"}}, 400), ("/v1/motions", {"character": "none", "prompt": "a"}, 404), ("/v1/zz", {}, 404), ("/v1/characters/bear%2f..%2fx/review", {"approve": True}, 404)): self.assertEqual(http(p, b)[0], code, p)
        self.assertEqual(http("/v1/motions", b"{bad", raw=True)[0], 400); self.assertEqual(http("/v1/motions", b"a=1", {"Content-Type": "text/plain"}, True)[0], 415); self.assertEqual(http("/../config.json")[0], 404)
        os.environ["PLUSH_TOKEN"] = "t"
        try: self.assertEqual(http("/v1/characters")[0], 401); self.assertEqual(http("/v1/characters", None, {"Authorization": "Bearer t"})[0], 200)
        finally: del os.environ["PLUSH_TOKEN"]
    def test_job_from_uploaded_mesh_and_review(self):
        c, j = http("/v1/jobs", {"name": "Up", "mesh_base64": base64.b64encode(open(bare(), "rb").read()).decode()}); self.assertEqual(c, 202)
        while j["status"] == "running": time.sleep(.2); j = http("/v1/jobs/" + j["id"])[1]
        self.assertEqual(j["status"], "needs_review", j); self.assertNotIn(j["id"], [m["id"] for m in http("/v1/characters")[1]])
        g = glb.read(os.path.join(pl.LIB, j["id"], "model.glb")); self.assertEqual(g.js["materials"][0]["name"], "tex"); self.assertIn("TEXCOORD_0", g.js["meshes"][0]["primitives"][0]["attributes"]); im = g.js["bufferViews"][g.js["images"][0]["bufferView"]]; self.assertEqual(bytes(g.b[im["byteOffset"]:im["byteOffset"]+4]), b"\x89PNG")
        http(f"/v1/characters/{j['id']}/review", {"approve": True}); self.assertIn(j["id"], [m["id"] for m in http("/v1/characters")[1]])
    def test_full_ai_chain_with_mock_models(self):
        old = json.loads(json.dumps(CFG)); wf = os.path.join(TMP, "wf.json"); json.dump({"1": {"class_type": "LoadImage", "inputs": {"image": "x"}}, "2": {"class_type": "K", "inputs": {"seed": 0}}}, open(wf, "w")); os.environ.update(COMFY_URL=MOCK, COMFY_WORKFLOW=wf)
        CFG["image"].update(url=MOCK + "/v1", model="i"); CFG["mesh"]["command"] = ["python", "adapters/comfyui.py", "{input}", "{output}", "{seed}"]
        try: j = pl.Job("chain", "a fox", seed=7).run().info()
        finally: CFG.clear(); CFG.update(old)
        self.assertEqual(j["status"], "needs_review", j); self.assertTrue(j["result"]["ai_generated_mesh"]); self.assertEqual((Mock.wf["1"]["inputs"]["image"], Mock.wf["2"]["inputs"]["seed"]), ("up.png", 7), j["log"])
    def test_failed_model_is_reported(self):
        CFG["mesh"]["command"] = ["python", "-c", "raise SystemExit('gpu out of memory')"]; img = os.path.join(TMP, "i.png"); open(img, "wb").write(b"x")
        try: j = pl.Job("bad", image=img).run().info()
        finally: CFG["mesh"]["command"] = []
        self.assertEqual(j["status"], "failed"); self.assertIn("gpu out of memory", j["error"])
    def test_retarget(self):
        src = os.path.join(TMP, "own.glb"); g0 = glb.write_model(src, *BEAR, []); g = glb.read(src); m = {}
        for i, n in enumerate(g.js["nodes"][:38]):
            if n["name"] in retarget.BODY: m[n["name"]] = f"Bone_{i}"
            n["name"] = f"Bone_{i}"
        g.save(src); out = os.path.join(TMP, "rt.glb"); clip = engine.bake(BEAR[0], {"emotion": "sad"}, 2); retarget.apply(src, out, BEAR[0], [("sad", *clip)], m); g = glb.read(out); a = g.js["animations"][0]
        ch = next(c for c in a["channels"] if c["target"] == {"node": int(m["head"][5:]), "path": "rotation"}); q = glb.accessor(g, a["samplers"][ch["sampler"]]["output"]); self.assertLess(np.abs(np.abs((q*clip[1]["head"][1]).sum(1))-1).max(), 1e-4)
        with self.assertRaises(ValueError): retarget.apply(src, out, BEAR[0], [], {"hips": "missing"})
    @unittest.skipUnless(shutil.which("g++"), "no g++")
    def test_cpp_matches_python(self):
        exe = os.path.join(TMP, "ex"); subprocess.run(["g++", "-std=c++17", "-O2", os.path.join(R, "sdk/cpp/example.cpp"), "-o", exe], check=True); worst = 0
        for animal in A:
            rig = pl.Rig.from_dict(json.loads(json.dumps(model.Rig(A[animal]).to_dict()))); rj = os.path.join(TMP, "r.json"); json.dump(rig.to_dict(), open(rj, "w"))
            for e in engine.EMO:
                s = director.validate({"emotion": e, "energy": .7, "loop": e == "happy", "phases": [{"do": "spin"}, {"do": "wave", "repeat": 2}, {"do": "custom", "keys": [{"t": 0}, {"t": .5, "arm_eyes": 1, "sit": 1}, {"t": 1}]}] if e in ("happy", "sad") else []}); sj = os.path.join(TMP, "s.json"); json.dump(s, open(sj, "w"))
                o = subprocess.run([exe, os.path.join(R, "sdk/plush_data.json"), rj, sj, "300", "4"], capture_output=True, text=True, check=True); C = np.array([l.split() for l in o.stdout.splitlines()], float).reshape(300, -1, 10)
                rt = engine.Runtime(rig, 4); rt.play(s)
                for f in range(300):
                    P = rt.update(1/30); p = np.array([np.r_[P[n][0], P[n][1], P[n][2]] for n in rig.names]); sg = np.sign((p[:, 3:7]*C[f, :, 3:7]).sum(1)); p[:, 3:7] *= sg[:, None]; worst = max(worst, np.abs(p-C[f]).max())
        print(f"\n  C++ vs Python, 3 animals x {len(engine.EMO)} emotions x 10 s: worst difference {worst:.2e}; C++ {o.stderr.strip()}"); self.assertLess(worst, 1e-4)
if __name__ == "__main__": unittest.main(verbosity=1)
