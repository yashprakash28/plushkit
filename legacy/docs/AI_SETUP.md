# Connecting the AI models

Everything is set in `config.json`. Do one step at a time and run `Check Setup.bat` after each. Get your licence and security approval before downloading weights.

## 1. Motion LLM (do this first: it unlocks free-form prompts)

Any server with an OpenAI-compatible `/chat/completions` works: Ollama, vLLM, llama.cpp server or an internal gateway. No GPU is needed on this PC if you use a gateway.

    "llm": {"url": "http://127.0.0.1:11434/v1", "model": "<your model>", "key_env": "PLUSH_LLM_KEY"}

Put the key, if there is one, in the environment variable `PLUSH_LLM_KEY`, never in the file. The LLM only returns JSON. Each script is checked against a fixed vocabulary and limits, retried once with the error, then replaced by the offline fallback. Nothing it writes is executed.

## 2. Image model (concept art from text)

An OpenAI-compatible `/images/generations` endpoint in `image.url`, or a command in `image.command` using `{prompt}`, `{output}` and `{seed}`. You can skip this and upload an image instead.

The kit asks for a plush with a **blank face**. This matters: a generated face is painted into the texture and cannot blink or frown, so the kit adds its own animated eyes, brows and mouth.

## 3. 3D model (image to mesh)

**On Windows: ComfyUI.** Its TRELLIS.2 support avoids the two non-commercial NVIDIA libraries of the original pipeline.

1. Install ComfyUI, load its TRELLIS.2 image-to-3D template and run it once by hand. It must save a `.glb`.
2. Export the workflow in API format to `adapters/comfy_workflow.json`.
3. Set `"mesh": {"command": ["python", "adapters/comfyui.py", "{input}", "{output}", "{seed}"]}`

**On Linux or WSL2:** `adapters/trellis2.py` follows the TRELLIS.2 model card (24 GB GPU). Point the command at that environment's Python. Its NVIDIA dependencies are non-commercial.

Do not use Hunyuan3D for this project: its licence excludes South Korea, the EU and the UK.

## 4. Blender (optional)

If Blender is installed it is found automatically and used to weld, fill holes and reduce triangles. Or set `clean.blender` to the path of `blender.exe`.

## 5. AI reviewer (optional)

Set `vision` to a model that accepts images. It looks at a rendered contact sheet and adds its opinion to the character. You still approve.

## What was tested

Steps 1, 2 and 3 (ComfyUI) were tested against stand-in servers that speak the same protocol, not against real models. The Blender scripts were run with Blender 5.3 as a Python module. `trellis2.py` has not been run. Expect some adjustment on first connection.
