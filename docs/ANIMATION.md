# Animation: describe a motion, then change it

Type what the character should do. A language model plans the motion, Blender makes it. Then say what should change, or move a slider, as often as needed. Every change is a new version, and no version is ever overwritten.

Screenshots are from the app itself, run with a stand-in language model (see [What was tested](#what-was-tested)).

## Using it

| Screen | What you do |
|---|---|
| ![](animation/img/1-new-motion.png) | **New motion.** Type a description and press **Animate** (or Enter). Saved motions are listed with their number of versions. A reference video is optional |
| ![](animation/img/2-first-result.png) | **First result.** The motion plays. The panel shows one slider per part, and the timeline shows what happens when |
| ![](animation/img/3-applying-change.png) | **Changing it.** Type what should change and press **Apply change**. The current version keeps playing. **Cancel** stops at once |
| ![](animation/img/4-after-change.png) | **After the change.** A card lists what changed and what was kept. **Undo** goes back one version. The version buttons on the timeline jump to any version |
| ![](animation/img/5-compare.png) | **Compare.** Two versions play in step. Continue from either one |
| ![](animation/img/6-slider-change.png) | **Sliders.** Let go of a slider and Blender makes the motion again, without the language model. **Keep as version N** or **Discard** |
| ![](animation/img/7-not-possible.png) | **Something it cannot do.** The app says so and makes no new version |
| ![](animation/img/8-no-model.png) | **Nothing connected.** Animate is disabled and the reason is shown |

Good to know:

- With a motion open, the text box always changes that motion. **+ New motion** starts another.
- Changing an older version makes a new one. Numbers only go up.
- A slider at 100% plays the part as the language model wrote it. The range is 0 to 150%.
- **Loop** repeats the motion. A motion made to repeat (snoring) loops from its own loop point.
- **Export GLB** and **Save video** include breathing and blinking. A looping motion exports as two animations, `<name>_intro` and `<name>_loop`.
- Motions made before this version still open. Blender-made ones can be changed. Ones from the removed engines only play and export.

## What happens inside

![](animation/img/0-black-box-today.png)

**The language model never makes an animation.** It writes a plan: a list of commands such as "at 0.8 s bend the head 20 degrees", each tagged with the part it belongs to.

| Step | Who | What |
|---|---|---|
| 1 | App | Builds the request: fixed instructions, this character's coordinates, your text |
| 2 | Language model | Replies with a plan (new motion) or a few edits to the plan (change) |
| 3 | App | Checks the reply. Problems go back to the model, at most 3 tries |
| 4 | App | Applies part strengths, writes `library/.blender/job.json` with the commands and the 23 body bones |
| 5 | Blender | `plush_bridge.py` builds a temporary skeleton, sets keyframes, solves hands and feet, bakes 30 frames a second into `result.json` |
| 6 | App | Adds the face, tail wag and breathing data, from the plan's `face` commands |
| 7 | App | After a change: compares with the version before and notes anything that moved without being asked |
| 8 | App | Saves `library/<character>/clips/NNN-name.json` and plays it |

The rig is not made here. It is made with the character and stored in `model.glb`.

To read the exact instructions the model gets, run `PlushStudio.exe --dump-prompt <folder>`. It writes `create_prompt.txt` and `change_prompt.txt`. "How it was made" in the app shows the commands and the log of each version.

### A change in detail

1. The model gets the current plan and your request, and replies with **edits only**: `strength`, `edit`, `add`, `remove`.
2. Commands it does not mention stay identical. That is what keeps the rest of the motion the same.
3. If an edit names a command or part that does not exist, or Blender reports an error, the plan is left as it was and the model is asked again.
4. "Softer" and "stronger" become a part strength:

       value sent to Blender = posture strength x centre + part strength x (value - centre)

   `centre` is what the `posture` part holds for that bone at that moment. So a softer snore shrinks around the drooped head, and the droop stays.

### Files

| File | Holds |
|---|---|
| `library/<character>/clips/NNN-name.json` | One version: the plan (`script`), the baked frames, `motion_id`, `version`, `parent`, `request`, `changes`, `rig` |
| `library/.blender/job.json`, `result.json`, `blender.log` | The last Blender run. Overwritten each time |
| `library/.cli/request.txt`, `reply.txt`, `errors.txt` | The last request to a command-line tool, when one is used |

A plan looks like this (shortened):

```json
{"title": "Snoring", "idle": "sleepy", "duration": 8, "loop": true, "loop_start": 0.8,
 "parts": [{"id": "posture", "label": "Head droop"}, {"id": "snore", "label": "Snore breathing"}],
 "beats": [{"t": 0.8, "label": "Snore 1"}],
 "strengths": {"snore": 0.45},
 "commands": [{"id": "c1", "part": "posture", "op": "pose", "t": 0.8, "bones": {"head": [20, 0, 10]}}]}
```

### Code

| File | Role |
|---|---|
| `app/src/motion_session.*` | Plans: check, edit, strengths, looping, rig hash. No Windows, no Blender |
| `app/src/engines.cpp` | `motionCreate`, `motionChange`, `motionRebake`, and the two prompts |
| `assets/blender/plush_bridge.py` | What Blender runs |
| `app/src/ui_animate.cpp` | The Animate panel and the timeline |
| `app/src/process.*` | Runs Blender or a command-line tool hidden, and ends it on Cancel |
| `app/src/providers.cpp` | Language model access: API, office gateway, command-line tool. See [PROVIDERS.md](PROVIDERS.md) |
| `app/src/director.cpp` | The face, breathing and idles. Also opens old motions |

## Working next to character creation

The contract between the two halves is `model.glb`: the same 30 bone names and parents, no rest rotations, height 1, facing +Z, feet on the floor, and `extras.plush` with `tips`, `height` and `faceSize`.

If a character is rigged again, its motions no longer fit. The app notices (the `rig` hash differs), bakes the motion again from its plan when it is opened, and saves it.

## Tests

| Test | Command | Needs |
|---|---|---|
| Unit tests, 94 checks | `cmake -S . -B build-tests -DPLUSH_TESTS_ONLY=ON`, `cmake --build build-tests`, `ctest --test-dir build-tests` | A C++ compiler, any system |
| Saved motions still bake the same | `python tests/animation/rebake_check.py --blender tools/blender/blender.exe` | Blender |
| The whole flow, by hand | The table below | A language model |

| | Do this | Expect |
|---|---|---|
| A | "do snoring", then "make the snoring softer" | Smaller snore, same timing, head still drooped |
| B | "twitch the ear more often" | Only the ear changes |
| C | "make it longer" | More snores, the loop has no jump |
| D | Undo twice, then "sleepier" | A new version, made from the older one |
| E | "add a snoring sound" | A polite "no sound", no new version |
| F | Cancel in the middle of a change | Old version still selected, nothing saved |
| G | Rig the character again, open the motion | It is baked again and looks right |

The app can also run steps by itself, which is how the screenshots were made:

    PlushStudio.exe --select bear-156a --do "animate:do snoring;change:make the snoring softer;state;shot:after.png"

Steps are listed in `App::runTestStep()` in `ui_animate.cpp`.

## What was tested

| What | How | Result |
|---|---|---|
| Plan logic | Unit tests | 94 of 94 |
| The 11 saved Blender motions | Re-baked with Blender 5.1.2 and the new bridge | All match within 0.026 |
| The whole flow in the app, A to G and more | The Windows build under Wine, a stand-in model with fixed replies, Blender 5.1.2 | 37 of 37 checks |
| Command-line tool and gateway key | Same, with a stand-in tool | 13 of 13 checks |

**Not tested, because it could not be done here:**

- A real language model. The stand-in gives fixed, well-formed replies. How well Gemini or another model follows the two prompts is the main open question. Try tests A to C first.
- A real Windows PC and a build with Visual Studio. The app was cross-compiled with MinGW and run under Wine.
- Blender 4.2, the version the saved motions were made with.
- Real Gemini CLI or Codex CLI.
- Saving MP4 and reading a reference video: Wine has no Media Foundation codecs. That code changed little.
