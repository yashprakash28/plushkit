# Plush Motion Kit

Cute plush animals that act out any prompt. Runs on a Windows desktop with no install and no internet.

## Start

1. Unzip to a short path, for example `C:\PlushKit`.
2. Double-click **Start Plush Studio.bat**. The studio opens in your browser.
3. Pick a character, type what happens, press **Animate**.

`Check Setup.bat` shows what is connected and runs the self-test.

## What works straight away, and what needs a model

| Part | Out of the box | To get the full version |
|---|---|---|
| Animation from prompts | Keyword matching: 11 emotions, 29 actions. Unknown prompts get a "curious" reaction | Connect an LLM (docs/AI_SETUP.md, step 1) |
| New characters from text | Variations of three built-in shapes. This is **not** generative AI | Connect an image model and a 3D model (steps 2 and 3) |
| New characters from a GLB mesh | Automatic rig, skin, animated face and checks | Works already. Blender (optional) adds cleanup |
| Approval | You press Approve or Reject | Optional AI reviewer (step 5) |

Automatic rigging is made for chunky plush animals standing on four separate legs. It refuses slim, realistic animals. For those, use the model's own skeleton with `prompt --target`.

## Command line

Use `runtime\python.exe` in place of `python`.

    python plush.py prompt "sulking after losing a game" --animal bear --out out/sulk.glb
    python plush.py create "Mochi" --mesh mochi.glb
    python plush.py review mochi-1a2b3c approve
    python plush.py bones other_rig.glb
    python plush.py prompt "happy dance" --target other_rig.glb --map bones.json --out out/dance.glb
    python plush.py doctor

## Folders

| Path | What it is |
|---|---|
| `plushmotion/data/` | Emotions, actions, controls and animals as JSON. Tune the acting here, no code needed |
| `plushmotion/engine.py` | Motion runtime: springs, breathing, blinking, IK |
| `plushmotion/fit.py`, `quality.py`, `pipeline.py` | Automatic rigging, checks and the character pipeline |
| `adapters/` | Connectors for ComfyUI, TRELLIS.2 and Blender |
| `sdk/cpp/` | TV runtime in C++17 with a C interface. No dependencies |
| `library/` | Characters: `model.glb`, `rig.json`, `meta.json` |
| `docs/` | AI setup, API and TV integration |

After editing `plushmotion/data/`, run `python sdk/make_data.py` so the C++ runtime gets the same data.

## If something goes wrong

- **Windows blocks the .bat or python.exe:** office security may not allow programs from a zip. Install Python 3.11 or newer from your software centre, run `pip install numpy`, then delete the `runtime` folder. The same .bat will use the installed Python.
- **The page is empty:** use Chrome or Edge with hardware acceleration on.
- **A character is rejected by the checks:** the message says why. Usually the legs touch each other or the body is not a plush shape.

## Licences

Three.js (MIT), Python (PSF) and NumPy (BSD) are included with their licence files. No AI model weights are included.
