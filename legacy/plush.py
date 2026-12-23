#!/usr/bin/env python3
"""Command line for the kit.  python plush.py -h"""
import argparse, json, os, sys
from plushmotion import engine, model, glb, director, retarget, pipeline

def main():
    ap = argparse.ArgumentParser(description=__doc__); sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("presets", help="build every animal with its emotion clips"); p.add_argument("--out", default="out"); p.add_argument("--animals", nargs="*"); p.add_argument("--emotions", nargs="*", default=["neutral", "happy", "sad", "sulky", "full"]); p.add_argument("--res", type=float, default=.0055, help="mesh cell size in metres, bigger = fewer triangles"); p.add_argument("--fur", type=int, default=0, help="fuzz strands, e.g. 60000")
    p = sub.add_parser("prompt", help="any text prompt -> animated GLB"); p.add_argument("text"); p.add_argument("--animal", default="bear"); p.add_argument("--out", default="out/prompt.glb"); p.add_argument("--llm-url"); p.add_argument("--llm-model")
    p.add_argument("--script", help="use this motion script JSON instead of the prompt"); p.add_argument("--target", help="apply to your own rigged GLB"); p.add_argument("--map", help="bone map JSON for --target"); p.add_argument("--yaw", type=float, default=0)
    p = sub.add_parser("bones", help="list the bones of a rigged GLB, to write a bone map"); p.add_argument("glb")
    p = sub.add_parser("studio", help="start the REST API and browser studio"); p.add_argument("--host", default="127.0.0.1"); p.add_argument("--port", type=int, default=8760); p.add_argument("--no-browser", action="store_true")
    p = sub.add_parser("create", help="prompt, image or mesh -> finished character, waiting for approval"); p.add_argument("name"); p.add_argument("--prompt", default=""); p.add_argument("--image"); p.add_argument("--mesh"); p.add_argument("--seed", type=int, default=1); p.add_argument("--keep-face", action="store_true", help="the mesh already has a painted face")
    p = sub.add_parser("review", help="approve or reject a character"); p.add_argument("id"); p.add_argument("decision", choices=["approve", "reject"])
    sub.add_parser("doctor", help="show what is connected and what is still a fallback")
    sub.add_parser("system-prompt", help="print the LLM system prompt")
    a = ap.parse_args(); animals = engine.load("animals")
    if a.cmd == "system-prompt": return print(director.system_prompt())
    if a.cmd == "studio":
        from plushmotion import server
        import webbrowser
        pipeline.ensure_presets(); s = None
        for port in range(a.port, a.port + 10):
            try: s = server.serve(a.host, port); a.port = port; break
            except OSError: print(f"port {port} is busy, trying the next one")
        if s is None: sys.exit("no free port, use --port")
        u = f"http://{'127.0.0.1' if a.host == '0.0.0.0' else a.host}:{a.port}/"; print("Plush studio is running at", u, "\nClose this window to stop.", flush=True)
        if not a.no_browser: webbrowser.open(u)
        try: s.serve_forever()
        except KeyboardInterrupt: pass
        return
    if a.cmd == "doctor":
        import platform, urllib.request
        c = pipeline.config(); b = pipeline.find_blender(c); print("Python", platform.python_version(), platform.system(), platform.machine())
        def reach(u):
            if not u: return "not set, using the built-in fallback"
            try: urllib.request.urlopen(u.rstrip("/") + "/models", timeout=5); return "connected: " + u
            except urllib.error.HTTPError as e: return f"server answers with {e.code}: {u}"
            except Exception as e: return f"CANNOT REACH {u} ({e})"
        print("Motion LLM     :", reach(c["llm"]["url"] or os.environ.get("PLUSH_LLM_URL"))); print("Image model    :", "command set" if c["image"]["command"] else reach(c["image"]["url"])); print("3D mesh model  :", " ".join(c["mesh"]["command"]) or "not set, using built-in shapes")
        print("Blender        :", b or "not found (optional: mesh cleanup and AI review)"); print("Vision reviewer:", reach(c["vision"]["url"])); print("Characters     :", ", ".join(m["id"] for m in pipeline.list_characters()) or "none yet, start the studio once"); return
    if a.cmd == "create":
        j = pipeline.Job(a.name, a.prompt, a.image, a.mesh, a.seed, not a.keep_face).run(); i = j.info(); print("\n".join(i["log"])); print(json.dumps({k: i[k] for k in ("id", "status", "error")})); return sys.exit(j.status == "failed")
    if a.cmd == "review": return print(json.dumps(pipeline.review(a.id, a.decision == "approve"), indent=1))
    if a.cmd == "bones":
        for n, q, par in retarget.Target(a.glb).bones(): print(f"{n:28s} x={q[0]:+.3f} y={q[1]:+.3f} z={q[2]:+.3f}  parent={par}")
        return print("\nTemplate joints to map:", ", ".join(retarget.BODY))
    if a.cmd == "presets":
        os.makedirs(a.out, exist_ok=True)
        for n in a.animals or animals:
            rig, parts = model.build(animals[n], a.res, fur=a.fur); clips = []
            for e in a.emotions:
                s = director.validate({"emotion": e, "energy": director.offline(e)[0]["energy"], "loop": True, "phases": [{"do": x} for x in director.STORY[e]]})
                clips.append((e, *engine.bake(rig, s, loop=True)))
            f = os.path.join(a.out, n + ".glb"); glb.write_model(f, rig, parts, clips); print(f, f"{sum(len(q['tri']) for q in parts)} triangles, {len(rig.names)} joints, clips: {', '.join(a.emotions)}")
        return
    if a.script:
        with open(a.script, encoding="utf-8") as f: s, src = director.validate(json.load(f)), a.script
    else: s, src = director.direct(a.text, a.llm_url, a.llm_model)
    print("source:", src); print(json.dumps(s, indent=1)); os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    if a.target:
        if not a.map: sys.exit("--target needs --map (run 'plush.py bones file.glb' first)")
        from plushmotion.rig import Rig
        with open(a.map, encoding="utf-8") as f: mp = json.load(f)
        rig = Rig(animals[a.animal]); retarget.apply(a.target, a.out, rig, [("prompt", *engine.bake(rig, s))], mp, a.yaw)
    else: rig, parts = model.build(animals[a.animal]); glb.write_model(a.out, rig, parts, [("prompt", *engine.bake(rig, s))])
    print("wrote", a.out)
if __name__ == "__main__": main()
