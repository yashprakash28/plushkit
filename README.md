# Plush Studio

A Windows app that makes plush characters from a prompt, keeps them in a library, and animates any of them from a prompt, on the fly. Written in C++. It exists to answer one question for a proof of concept: **how good can AI-generated motion for a character get, and by which route?**

## Start

1. Unzip `PlushStudio-win64.zip` anywhere, for example `C:\PlushStudio`.
2. Double-click **PlushStudio.exe**. Nothing is installed.
3. Pick a character on the left, type what it should do, press **Animate**.

It runs with no keys at all, using built-in shapes and built-in motions. To get free-form prompts and AI-made characters, press **Settings** (bottom right) and connect a language model and a 3D service. See [docs/PROVIDERS.md](docs/PROVIDERS.md).

For what the PoC found and how the AI part works, read [docs/POC_REPORT.md](docs/POC_REPORT.md) (also as `.txt`).

## The screen

| Step | Where | What happens |
|---|---|---|
| 1. Create | **+ New character**, top left | Describe a character. A 3D service builds the model. The app finds which way it faces, fits the skeleton, binds the skin and adds an animated face, then saves it to the library. |
| 2. Select | Library, left | Click a character. Right-click for flip, turn, export and delete. |
| 3. Animate | Right | Type a prompt and choose **how**: "AI generates the motion directly" or "AI drives a 3D tool (Blender)". The motion plays, then the character settles into a matching idle. |
| Compare | **Compare both side by side** | Runs the same prompt both ways and plays the two results next to each other. Can be saved as one video. |

The **Advanced** box (bottom right) shows everything else: the other two engines, the vision check, reference video, motion files, the full Create and Compare screens, and view switches.

## The motion engines

All four produce motion for the same skeleton, so any engine works on any character.

| Engine | How it works | The brief's approach | Typical time |
|---|---|---|---|
| **Direct generation** | A language model writes the motion itself, as key poses on a control rig. Optionally a vision model looks at the rendered result and corrects it. | 2: generative AI, no tool | One model call |
| **AI drives Blender** | A language model sends commands to Blender, which does the keyframing, easing, IK and noise. The app reads back the baked result. If Blender reports problems the model gets one chance to fix them. | 1: AI controls an existing 3D tool | Model calls plus about 2 s of Blender |
| **Motion model** | A text-to-motion model returns a human-skeleton motion (BVH). The app retargets it onto the plush. Also works from a `.bvh` file. | 2: generative AI, no tool | Depends on the service |
| **Built-in** | Keyword match against 17 hand-made motions. No AI. | Baseline | Instant |

Both language-model engines can also take a **reference video**: the app sends 8 frames to a vision model, which recreates the performance.

On top of every engine the app adds an **alive layer**: breathing, blinking, a slow head drift, and ears and tail on springs.

## Outputs

- **Export GLB**: the character and a motion in one standard file. Opens in Blender, Unity, Unreal or any glTF viewer.
- **Save video**: an MP4 of one motion, or of a side-by-side comparison.
- Everything in `library/<character>/` is plain files: `model.glb`, `meta.json`, `clips/*.json`.

## What was tested, and what was not

Tested on the build PC on 22 Dec 2026, with Gemini as the language, vision and image model and Tripo as the 3D service.

| Part | Status |
|---|---|
| App, renderer, library, built-in motions, GLB and MP4 export | Tested |
| Text → 3D and image → 3D with Tripo, then automatic rigging | Tested live: 3 characters (bunny test, fox, chick) |
| Direct generation, called live from the app | Tested with `gemini-pro-latest` (about 40 s a motion) and `gemini-3.8-flash` (about 20 s, less expressive) |
| AI drives Blender, called live | Tested with Blender 4.2.23 (about 40 s a motion) |
| Vision check of a finished motion | Tested live. Slow: about 2.5 minutes in total |
| Reference video as input | Tested live with one video |
| Concept picture from the image model | Tested live with `gemini-3.1-flash-image` |
| The Anthropic wire format | Reached Anthropic's API and was accepted as far as the billing check (the test account had no credit). Otherwise checked against a local stand-in server only |
| Motion model route | Tested with motion-capture BVH files, **not with a live text-to-motion service** |

The demo motions for the three example prompts were made earlier, with Claude answering the app's exact prompts outside the app. Each says so under "What happened".

## Building from source

Needs Visual Studio 2022 (or its Build Tools) with the C++ workload, and CMake. No other installs: every library is in `third_party/`.

    build.bat

The exe lands in `build\PlushStudio.exe` and uses the `assets`, `config` and `library` folders next to the project.

## Folders

| Path | What it is |
|---|---|
| `app/src/` | The C++ source. Start with `studio.h` for the map |
| `assets/motions/builtin.json` | Built-in motions. Edit without rebuilding |
| `assets/blender/plush_bridge.py` | The script Blender runs |
| `config/providers.json` | Which AI service does which job |
| `library/` | Characters and their motions |
| `docs/` | Providers, the motion script format, findings for the brief |
| `third_party/` | GLFW, Dear ImGui, cgltf, nlohmann/json, stb (all MIT, zlib or public domain) |
| `tools/blender/` | Portable Blender, not in git |
| `legacy/` | The earlier Python kit, kept for reference |

## If something goes wrong

| Symptom | Likely cause |
|---|---|
| "does not offer OpenGL 3.3" at start | Very old or missing graphics driver. Update the driver |
| A new character faces backwards or sideways | The automatic guess was wrong. Use **Flip front and back** or **Turn 90 degrees** in the Create tab |
| Arms stretch the body when they move | The source model's arms were stuck to its body. Ask for "arms held out to the sides" |
| "no answer" from a service | Check the address in Settings, and whether the office network needs a proxy or blocks the site |
| The model's reply is rejected three times | The model is too small to follow the script format. Use a stronger model |

## Licences

GLFW (zlib), Dear ImGui (MIT), cgltf (MIT), nlohmann/json (MIT), stb (public domain / MIT). Blender (GPL) is a separate program the app starts; it is not linked in. No AI model weights are included.
