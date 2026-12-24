# Plush Studio

A Windows app that makes plush characters from a prompt, keeps them in a library, and animates any of them from a prompt. Written in C++.

Animation works like a conversation: describe a motion, then say what should change, as often as needed. A language model plans the motion and Blender makes it.

![](docs/animation/img/4-after-change.png)

## Start

1. Double-click **PlushStudio.exe**. Nothing is installed.
2. Press **Settings** and connect a language model: an API key, an internal tool's key, or a command-line tool with no key. See [docs/PROVIDERS.md](docs/PROVIDERS.md).
3. Put a portable Blender (4.2 or newer) in `tools/blender` next to the app.
4. Pick a character, type what it should do, press **Animate**.
5. Type what should change, press **Apply change**. Or move a slider.

Without a language model or Blender the app still opens: characters, saved motions, export. Animate is disabled and says what is missing.

## Where things are

| Need | Go to |
|---|---|
| How animation works, the screens, what happens inside, tests | [docs/ANIMATION.md](docs/ANIMATION.md) |
| Connecting a language model: API key, internal key, command-line tool | [docs/PROVIDERS.md](docs/PROVIDERS.md) |
| What was built against the plan, and what is still open | [docs/animation/PLAN.md](docs/animation/PLAN.md) |
| The controls behind the face and the idles | [docs/MOTION_SCRIPT.md](docs/MOTION_SCRIPT.md) |
| The earlier PoC report (four engines, before this version) | [docs/POC_REPORT.md](docs/POC_REPORT.md), [docs/FINDINGS.md](docs/FINDINGS.md) |

## The screen

| Where | What |
|---|---|
| Left | The library. **+ New character** makes one. Right-click for flip, turn, export and delete |
| Middle | The character, and under it the timeline: play, loop, versions, what happens when |
| Right | The motion: what you asked, what changed, a slider per part, and the box for the next change |
| **Advanced** | Adds the full Create and Settings screens, and switches for fur, skeleton and the alive layer |

## Outputs

- **Export GLB**: the character and a motion in one file, breathing and blinking included. Opens in Blender, Unity, Unreal or any glTF viewer.
- **Save video**: an MP4 of one motion, or of two versions side by side.
- Everything in `library/<character>/` is plain files: `model.glb`, `meta.json`, `clips/*.json`.

## Building from source

Needs Visual Studio 2022 (or its Build Tools) with the C++ workload, and CMake. Every library is in `third_party/`.

    build.bat

The exe lands in `build\PlushStudio.exe` and uses the `assets`, `config` and `library` folders next to the project.

**About the `PlushStudio.exe` in this folder:** it was cross-compiled on Linux with MinGW and tested under Wine, not on Windows. Build your own with `build.bat` for real use.

## Tests

    cmake -S . -B build-tests -DPLUSH_TESTS_ONLY=ON
    cmake --build build-tests
    ctest --test-dir build-tests
    python tests/animation/rebake_check.py --blender tools/blender/blender.exe

What was and was not tested is in [docs/ANIMATION.md](docs/ANIMATION.md#what-was-tested).

## Folders

| Path | What it is |
|---|---|
| `app/src/` | The C++ source. Start with `studio.h` for the map |
| `assets/blender/plush_bridge.py` | The script Blender runs |
| `assets/motions/builtin.json` | The idles |
| `config/providers.json` | Which AI service does which job |
| `library/` | Characters and their motions |
| `tests/animation/` | Unit tests and the re-bake check |
| `third_party/` | GLFW, Dear ImGui, cgltf, nlohmann/json, stb |
| `tools/blender/` | Portable Blender, not in git |
| `legacy/` | The earlier Python kit, kept for reference |

## If something goes wrong

| Symptom | Likely cause |
|---|---|
| "does not offer OpenGL 3.3" at start | Very old or missing graphics driver |
| Animate is grey | No language model or no Blender. The panel says which |
| "No answer from the service" | Check the address in Settings, and whether the office network needs a proxy |
| "did not produce usable Blender commands after 3 tries" | The model is too small to follow the format, or a command-line tool answered with something else |
| A new character faces the wrong way | Right-click it: flip or turn |
| Arms stretch the body when they move | The source model's arms were stuck to its body. Ask for "arms held out to the sides" |

## Licences

GLFW (zlib), Dear ImGui (MIT), cgltf (MIT), nlohmann/json (MIT), stb (public domain / MIT). Blender (GPL) is a separate program the app starts. No AI model weights are included.
