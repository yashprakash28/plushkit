# Plan: change an animation by talking to it

**Goal:** type a prompt, get a Blender-made motion, then refine it in plain words or with sliders, as many times as needed.
**Scope:** the animation half of the app. The character-creation half stays as it is.
**Status:** plan only. This branch changes no app code.

## 1. Decisions

| Topic | Decision |
|---|---|
| Motion engine | AI-driven Blender only |
| Direct AI generation, motion-model/BVH, keyword-matched motions, engine comparison | Deleted (step 6) |
| Reference video | Kept, under "More options" |
| Sound | Not included |
| Existing saved motions | Must still open and play |
| Character creation | Not touched |

## 2. What is in this branch

| Path | What it is | State |
|---|---|---|
| `docs/animation/PLAN.md` | This plan | |
| `docs/animation/img/` | The black box today, and five screen mockups | Mockups |
| `docs/animation/reference/motion_session.h` | IDs, edits, part strength, looping | Compiled with g++ and tested on Blender 5.1.2 |
| `docs/animation/reference/plush_bridge.patch` | Stable noise and Blender 5 support | Tested on Blender 5.1.2. Not yet run on 4.2 |
| `docs/animation/examples/` | Example model replies | Hand-written, not from a model. Both changes bake without errors |
| `tests/animation/rebake_check.py` | Safety net: re-bakes the 11 saved Blender motions | 11 of 11 match with the patch |

## 3. How it works today

![Today](img/0-black-box-today.png)

The model writes a list of commands. `plush_bridge.py` turns them into keyframes in Blender and bakes 30 frames a second. The rig already exists: it is made with the character and stored in `model.glb`. Each prompt starts from zero, so nothing can be refined. The command list is already saved in every clip file, and this plan builds on that.

## 4. The screens

| Screen | Behaviour |
|---|---|
| ![](img/1-new-motion.png) | **New motion.** Prompt box, example prompts, saved motions. No language model or no Blender: Animate is disabled and says which one is missing |
| ![](img/2-first-result.png) | **First result.** One sentence on what it does, one slider per part, a timeline, and a box that now asks "What should change?" |
| ![](img/3-applying-change.png) | **Applying a change.** The current version keeps playing. Steps shown: understood, changed, Blender, checked. Cancel works at once |
| ![](img/4-after-change.png) | **After the change.** What changed, what was kept, Undo, Compare |
| ![](img/5-compare.png) | **Compare.** Two versions in step. Continue from either one |

Rules that keep it predictable:

- With a motion open, the box always **changes** it. **+ New motion** is the only way to start another.
- Every applied change is a new version. Undo selects the parent version and deletes nothing.
- Changing an older version makes a new one: numbers only go up, `parent` records where it came from.
- Dragging a slider makes an unsaved draft and re-bakes on release. It then offers **Keep as version N** or **Discard**. Typing a change while a draft is open includes the draft.
- Motions from the deleted engines can be played and exported, not changed. The box says so.

## 5. Data

### 5.1 The motion plan
Stored in the clip's `script` field. The app fills in `id`, `seed` and `next_id`; the model never writes them.

```json
{
 "title": "Snoring", "summary": "Nods off, then three slow snores.",
 "idle": "sleepy", "duration": 8, "loop": true, "loop_start": 0.8,
 "parts": [{"id": "posture", "label": "Head droop"}, {"id": "snore", "label": "Snore breathing"}],
 "beats": [{"t": 0.8, "label": "Snore 1"}],
 "strengths": {"snore": 0.45},
 "next_id": 20,
 "commands": [{"id": "c1", "part": "posture", "op": "pose", "t": 0.8, "bones": {"head": [20, 0, 10]}}]
}
```

- **Part:** a named piece the user can talk about. 2 to 6 per motion. `posture` is reserved for the underlying body pose.
- **Strength:** 0 to 1.5, default 1. Stored apart from the commands, so 45% can always go back to exactly 100%.
- **Beats:** labels for the timeline only.

### 5.2 The clip file
Still `library/<character>/clips/NNN-name.json`, one file per version. Only new fields are added:

| Field | Meaning |
|---|---|
| `format` | `2` |
| `motion_id` | Groups the versions of one motion |
| `version`, `parent` | Version number, and the version it came from (0 = first) |
| `request`, `changes` | What the user typed, and the list shown on screen |
| `rig` | Hash of the rig it was baked for |

- A file without `format` is loaded as a motion with one version. `migratePlan()` fills in the missing IDs and parts in memory.
- `frames` holds the bake as Blender made it. `closeLoop()` runs after loading, so switching Loop on or off needs no new bake.
- The next file number must be **highest + 1**. Today it is the number of files + 1, which can overwrite a motion once one has been deleted.

## 6. How a change is applied

1. The app sends the instructions, the current plan and the request.
2. The model replies with **edits only** (section 7.2).
3. `applyEdits()` checks them. If anything is wrong the plan stays untouched and the problems go back to the model, at most 3 tries.
4. `compileCommands()` applies the part strengths and removes the bookkeeping fields.
5. Blender bakes. Errors go back to the model as in step 3, starting again from the plan before the edit.
6. The app compares the new bake with the old one and lists the parts that changed.
7. The version is saved and played.

A slider runs steps 4 to 7 only, so there is no model call.

**What guarantees "the rest stays the same":** commands of untouched parts are never sent through the model's hands, so they stay identical. Step 6 is a second check: compare each bone's local rotation, and log a warning if a bone moved more than 0.5 degrees although no changed part drives it. Leave out the legs when the hips changed, and an arm when its hand target or the torso changed, because IK moves those on purpose.

### Part strength

    value sent to Blender = posture strength x centre + part strength x (value - centre)

`centre` is what `posture` holds for that bone at that moment, or rest. This is what lets the snore shrink while the head stays drooped, although both move the same bone. Tested on the snoring example:

| Change | Bones that changed |
|---|---|
| Snore 45% | Spine, chest, head, brows, mouth |
| Ear twitch 150% | Left ear |
| One new tail command | Tail (before the noise fix, the head also moved by 1.7 degrees) |

## 7. Prompts

### 7.1 Creating
Keep `blenderSystemPrompt()` and add this after FORMAT:

```text
PARTS
- Split the motion into 2 to 6 parts a person would name, such as "snore" or "ear_twitch". List them in
  "parts": [{"id": short_snake_case, "label": 1 to 3 plain words}].
- Every command has "part": the id of the part it belongs to. One command never serves two parts.
- "posture" is always there. It holds the underlying body pose. Other parts move away from that pose and come back to it.
- Before a part moves a bone, key that bone at its posture value, so the move has a clear start.
- Face keys are complete faces. If a part has a face key, repeat the posture values it should keep, such as closed eyes.
- "summary": one short sentence saying what happens. "beats": [{"t", "label"}], 2 to 6 labels for the timeline.

LOOPING
- If the scene is something that goes on (snoring, breathing, dancing, waiting), set "loop": true and
  "loop_start": the second where the repeating section begins. Make the end pose match the pose at loop_start.
- Otherwise "loop": false.
```

### 7.2 Changing
Use the same system prompt, but replace FORMAT with this:

```text
You are changing an existing motion. You get its plan and a request. Reply with ONE JSON object holding only the differences:
{"summary": what you changed, in one short sentence,
 "strength": {part id: 0 to 1.5},
 "edit":   [{"id": "c7", "set": {fields to replace}}],
 "add":    [new commands, each with "part", without "id"],
 "remove": ["c9"],
 "parts":  [{"id", "label"}] only for new parts,
 "title", "idle", "duration", "loop", "loop_start", "beats": only when they change,
 "cannot": one sentence, only if part of the request is impossible here}

RULES
- Change as little as possible. Everything you leave out stays exactly as it is.
- Softer, stronger, less, more: use "strength". It multiplies the current look: 1 is as written.
- Different timing, a new gesture, a different pose: use "edit", "add" and "remove".
- Command values are as written at strength 1. Current strengths are listed in the plan.
- In "set", "bones" replaces only the bones you name.
- Moving something in time means moving every command of that beat, and "duration" if the end moves.
- There is no sound. If asked for sound, say so in "cannot".
```

The user message is:

```text
CURRENT MOTION
<the plan, without "frames">
REQUEST: "<text>"
```

Send only the current plan, not the chat history: the plan already holds the result of every earlier change. `cannot` is shown to the user. If it is set and there are no edits, no version is made.

## 8. Code changes

### 8.1 New files

| File | Holds |
|---|---|
| `app/src/motion_session.h/.cpp` | `migratePlan`, `applyEdits`, `compileCommands`, `loopTime`, `closeLoop`, `rigHash`. Start from the reference file. No Windows, no OpenGL |
| `app/src/ui_animate.cpp` | The five screens. The animate half of `ui_simple.cpp` moves out of it |
| `tests/animation/session_tests.cpp` | Unit tests for `motion_session` |

### 8.2 Engine interface (`studio.h`)

```cpp
MotionResult motionCreate(const Config&, const Rig&, const MotionRequest&, const Step&, const std::atomic<bool>* cancel);
MotionResult motionChange(const Config&, const Rig&, const json& plan, const std::string& request, const Step&, const std::atomic<bool>* cancel);
MotionResult motionRebake(const Config&, const Rig&, const json& plan, const Step&, const std::atomic<bool>* cancel);  // sliders, re-rigged characters
```

All three share one private `bakePlan()`, cut out of today's `motionBlender()`: job file, Blender, read back, face layer. The clip keeps the **stored** plan in `clip.script`, never the compiled commands.

### 8.3 Changes to existing files

| File | Change |
|---|---|
| `plush_bridge.py` | Apply `reference/plush_bridge.patch` |
| `engines.cpp` | The three functions above |
| `motion.h`, `player.cpp` | Add `float loopStart = 0` to `Clip`. Use `loopTime()` in both places that call `fmod(time_, d)`. At 0 it behaves as today |
| `app.h`, `app.cpp` | `ClipEntry` gets the version fields. `saveClip`/`loadClips` read and write them |
| `http.cpp` | Cancel at once: open WinHTTP with `WINHTTP_FLAG_ASYNC`, wait on an event in 50 ms steps, check `cancel` each time. Do not close a synchronous handle from another thread. `httpRequest()` keeps its signature |
| Export | Before `exportGlb()` and `saveVideo()`, run the clip through a `Player` at fixed steps so breathing, blinks and springs are in the frames, then `closeLoop()`. A looping motion exports to GLB as two animations: `<name>_intro` and `<name>_loop` |

### 8.4 Three traps found while testing

1. **Face keys silently vanish.** `validateScript()` rejects unknown names. If `id` or `part` reaches it, every face key is dropped and the character animates with a blank face. `compileCommands()` removes them.
2. **Two face keys at the same time.** The second is skipped today. With parts this becomes common, so `compileCommands()` merges them.
3. **Head droop at 50% opened the eyes halfway.** The posture slider therefore scales the body and leaves the face alone.

## 9. What gets deleted

Do this last, in its own commit.

| Delete | Where |
|---|---|
| `motionDirector`, `directorSystemPrompt`, `motionOffline`, `motionModel` | `engines.cpp`, `studio.h` |
| `retarget.cpp`, `retargetBvh`, `--bvh` | whole file, `studio.h`, `main.cpp` |
| `generateMotionBvh`, the `motion` role and its Settings row | `providers.*`, `ui_panels.cpp`, `config/providers.json` |
| `drawComparePanel`, `startCompare`, the engine list, `resolveEngine`, `runEngine`, BVH import | `ui_panels.cpp`, `ui_simple.cpp`, `ui.h` |
| `renderSheet`, `sheetService`, `SheetRenderer`, the vision check | `app.*`, `studio.h`. This also removes a hang when closing during a check |
| `MotionBank::match` and the 17 `action` motions | `library.cpp`, `builtin.json` |
| `--engine`, `--compare`, `--review`, the director half of `--dump-prompt` | `app.cpp` |

**Do not delete**, although it looks like part of the old engine:

| Keep | Because |
|---|---|
| `director.cpp` | Makes the face, tail wag and breathing for Blender motions, plays the idles, and opens old clips |
| The 6 `idle_*` entries and `MotionBank::load/find` | The character idles on them |
| `solvePose` and the controls in `rig.cpp` | Same, and thumbnails |
| The `vision` role | Reference video |
| `App::compare` and `drawStage` | Reused to compare two versions |

## 10. Working next to the character-creation work

| Owner | Files |
|---|---|
| Animation | `engines.cpp`, `plush_bridge.py`, `player.cpp`, `director.cpp`, `motion.h`, `video.cpp`, `motion_session.*`, `ui_animate.cpp` |
| Character | `fit.*`, `skin.cpp`, `face.cpp`, `meshgen.cpp`, `voxel.h`, the create dialog and Create tab |
| Shared: small commits, tell each other first | `rig.*`, `character.h`, `studio.h`, `app.*`, `library.cpp`, `providers.*`, `http.*`, `glbio.cpp`, `render.*`, `ui_simple.cpp`, `ui_panels.cpp` |

**The contract is `model.glb`:**

- the same 30 bone names and parents, no rest rotations
- height 1 (floor to top of head), facing +Z, feet on the floor
- `extras.plush` with `tips`, `height` and `faceSize`

If a character is rigged again, `rigHash()` no longer matches. Selecting such a motion re-bakes it from its commands and shows "Updating for the new rig".

## 11. Build order

One commit or more per step. The app works after every step.

| Step | Work | Done when |
|---|---|---|
| **1. Safety net** | Run `rebake_check.py` with the office Blender on the untouched code | 11 of 11 match. If not, stop and find out why |
| **2. Engine fixes** | Bridge patch, looping in the player, immediate Cancel, export with breathing | Step 1 still passes. Cancel returns within 1 s. An exported motion breathes in Blender |
| **3. Refinement, no new UI** | `motion_session`, the three engine functions, version fields, prompts. A `--change "text"` option for testing | The unit tests pass, and test A below works from the command line |
| **4. Screens** | `ui_animate.cpp`: create, change, versions, undo, compare | Tests A to F on three characters |
| **5. Sliders** | Drafts, re-bake on release | A slider change finishes without a model call. Back at 100%, the bake is identical |
| **6. Delete and tidy** | Section 9, README, PROVIDERS, rebuilt `PlushStudio.exe` | Every old clip still opens. All tests pass |

Steps 1 to 3 carry the risk. The screens only pay off once a text change works reliably.

## 12. Tests

**Unit tests** (`session_tests.cpp`):

- `applyEdits` with a bad ID leaves the plan unchanged and reports the problem
- all strengths at 1 give back the stored commands
- strength 0.45 and then 1 gives back the original commands
- compiled face keys contain no `id`, `part` or `seed`
- migrating twice gives the same result as migrating once
- `loopTime` with `loopStart` 0 equals today's `fmod`

**By hand, with the real model:**

| | Do this | Expect |
|---|---|---|
| A | "do snoring", then "make the snoring softer" | Smaller snore, same timing, head still drooped |
| B | then "twitch the ear more often" | Only the ear changes |
| C | then "make it longer" | More snores, the loop has no jump |
| D | Undo twice, then "sleepier" | Version 5, made from version 2 |
| E | "add a snoring sound" | A polite "no sound", no new version |
| F | Cancel in the middle of a change | Old version still selected, nothing saved |
| G | Rig the character again, open the motion | It re-bakes and looks right |

Run A to C on 5 different prompts and note how often the model stays within the parts it was asked to change. That number tells you whether the prompt in 7.2 needs work.

## 13. Risks

| Risk | What to do |
|---|---|
| **The model has not been tried on section 7.** Everything here was tested with hand-written replies | Try the two prompts with the real model early in step 3, before building any UI |
| It rewrites too much, or groups parts badly | Reject a reply that edits most commands for a "softer/stronger" request, and ask again |
| Wait time: one model call per text change. Earlier runs took about 40 s for a full motion. A short edit may be faster, not measured | Offer sliders for amounts. Show the steps while waiting |
| Commands are absolute, so moving a beat means editing several of them | Add a `"shift": {"part", "seconds"}` edit if the model often gets this wrong |
| Blender 4.2 and 5.1 bakes differ slightly (up to 0.026 in the saved frames, not visible) | Use one version in the office. The check allows 0.04 |

## 14. Later, not now

Sound, blending two motions, editing keys on the timeline, moving the runtime to the TV.
