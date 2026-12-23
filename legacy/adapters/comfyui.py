"""Image -> GLB through a running ComfyUI (works on Windows). Standard library only.
1. In ComfyUI load its TRELLIS.2 image-to-3D template and run it once by hand.
2. Export the workflow in API format to adapters/comfy_workflow.json.
3. config.json: "mesh": {"command": ["python","adapters/comfyui.py","{input}","{output}","{seed}"]}
This script puts your image into the LoadImage node, sets every seed, runs it and downloads the GLB."""
import json, os, sys, time, urllib.parse, urllib.request, uuid
URL = os.environ.get("COMFY_URL", "http://127.0.0.1:8188"); HERE = os.path.dirname(os.path.abspath(__file__))
def call(path, data=None, h=None):
    with urllib.request.urlopen(urllib.request.Request(URL + path, data, h or {}), timeout=60) as r: return r.read()
def main(inp, out, seed="1"):
    f = os.environ.get("COMFY_WORKFLOW", os.path.join(HERE, "comfy_workflow.json"))
    if not os.path.exists(f): sys.exit("Export your ComfyUI workflow in API format to adapters/comfy_workflow.json first")
    with open(f, encoding="utf-8") as h: wf = json.load(h)
    b = uuid.uuid4().hex; name = f"plush_{b[:8]}.png"
    with open(inp, "rb") as h: img = h.read()
    body = (f'--{b}\r\nContent-Disposition: form-data; name="image"; filename="{name}"\r\nContent-Type: image/png\r\n\r\n').encode() + img + f"\r\n--{b}--\r\n".encode()
    up = json.loads(call("/upload/image", body, {"Content-Type": f"multipart/form-data; boundary={b}"})); n = 0
    for node in wf.values():
        if node.get("class_type") == "LoadImage": node["inputs"]["image"] = up["name"]; n += 1
        for k in ("seed", "noise_seed"):
            if isinstance(node.get("inputs", {}).get(k), int): node["inputs"][k] = int(seed)
    if not n: sys.exit("the workflow has no LoadImage node")
    pid = json.loads(call("/prompt", json.dumps({"prompt": wf}).encode(), {"Content-Type": "application/json"}))["prompt_id"]
    for _ in range(1700):
        h = json.loads(call(f"/history/{pid}")).get(pid)
        if h:
            if h.get("status", {}).get("status_str") == "error": sys.exit("ComfyUI reported an error: " + json.dumps(h["status"])[-500:])
            files = [x for o in h["outputs"].values() for v in o.values() if isinstance(v, list) for x in v if isinstance(x, dict) and str(x.get("filename", "")).lower().endswith(".glb")]
            if files:
                x = files[-1]; q = urllib.parse.urlencode({"filename": x["filename"], "subfolder": x.get("subfolder", ""), "type": x.get("type", "output")})
                with open(out, "wb") as g: g.write(call("/view?" + q))
                return
            sys.exit("the workflow finished without a .glb output")
        time.sleep(2)
    sys.exit("timed out")
if __name__ == "__main__": main(*sys.argv[1:])
