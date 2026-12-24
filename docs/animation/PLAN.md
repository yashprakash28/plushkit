# Animation plan: status

**Goal:** type a prompt, get a Blender-made motion, then refine it in plain words or with sliders.
**Status:** built on the branch `animation/iterative-blender-plan`. How it works now: [../ANIMATION.md](../ANIMATION.md).

## What was built

| Step | Work | State |
|---|---|---|
| 1 | Safety net: `tests/animation/rebake_check.py` | Done. 11 of 11 saved motions match |
| 2 | Engine fixes: stable noise, Blender 5 support, looping, immediate Cancel, export with breathing | Done |
| 3 | Refinement: parts, edits, strengths, versions, the two prompts | Done. 94 unit checks |
| 4 | Screens: new motion, change, versions, undo, compare, timeline | Done |
| 5 | Sliders with keep and discard | Done |
| 6 | Old engines deleted | Done |
| + | Internal tool keys: custom headers and paths | Done. See [../PROVIDERS.md](../PROVIDERS.md) |
| + | A command-line tool as the language model, no key | Done. See [../PROVIDERS.md](../PROVIDERS.md) |

## Decisions

| Topic | Decision |
|---|---|
| Motion engine | AI-driven Blender only |
| Direct AI generation, motion-model and BVH, keyword-matched motions, engine comparison | Deleted |
| Reference video | Kept, on the New motion screen |
| Sound | Not included |
| Existing saved motions | Still open and play |
| Character creation | Not touched |

## Where the build differs from the first plan

| Plan | Built | Why |
|---|---|---|
| Cancel through asynchronous WinHTTP | The request runs on a helper thread. Cancel returns at once and closes the request handle | Much less code for the same result. Closing the handle is how WinHTTP documents ending a blocked request |
| "Do not close a handle from another thread" | Withdrawn | It was wrong: see above |
| Sliders in the timeline row labels | Timeline shows beats and one bar per part | Reads better at this width |
| Motion plan fields | As planned, plus `summary` | For the line under the title |

## What was removed

`motionDirector`, `motionOffline`, `motionModel`, `retarget.cpp`, the `motion` role, the engine-comparison screen, the vision check, the 17 keyword-matched motions.

Kept on purpose, although it looks like part of the old engine: `director.cpp` and the controls in `rig.cpp` (they make the face, breathing and idles, and open old motions), the 6 idles in `builtin.json`, the `vision` role.

## Open

| Item | Detail |
|---|---|
| **A real language model has not been tried** | Everything ran with a stand-in that gives fixed replies. Try tests A to C in [../ANIMATION.md](../ANIMATION.md) with the office model before anything else |
| Not run on Windows, not built with Visual Studio | Cross-compiled with MinGW, run under Wine. Run `build.bat` and the tests on the office PC |
| Real Gemini CLI and Codex CLI | Tried with a stand-in tool only |
| If the model rewrites too much for "softer" | Reject a reply that edits most commands, and ask again |
| If the model often gets timing edits wrong | Add a `"shift": {"part", "seconds"}` edit |
| Wait time | One model call per text change. Sliders need none |

## Later, not now

Sound, blending two motions, editing keys on the timeline, moving the runtime to the TV.
