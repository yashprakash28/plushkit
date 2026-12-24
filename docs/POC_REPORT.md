# AI-generated motion for a 3D avatar: PoC report

> **Note, 24 Dec 2026:** this report describes the app as it was on 22 Dec, with four motion engines. The animation branch keeps only "AI drives Blender" and adds changing a motion in plain words. See [ANIMATION.md](ANIMATION.md).

**Date:** 22 December 2026
**Subject:** Technical investigation: what quality is achievable when generative AI makes 3D character motion
**Deliverable:** Plush Studio, a native Windows application (C++), with source

---

## 1. The answer in one page

The request asked for a feasibility check of high-quality motion generation by two approaches, from a text prompt or a character video. Both approaches were built into one application and run on the same characters with the same prompts.

| Asked | Answer |
|---|---|
| **Approach 1.** Can an external AI control an existing 3D tool to make motion? | **Yes.** A language model drives Blender (open source) through a small set of typed commands. Blender does the keyframing, easing, inverse kinematics and noise. Motion is clear and readable, slightly stiff. About 40 seconds a motion. |
| **Approach 2.** Can generative AI make the motion directly, with no tool? | **Yes, and it gave the better result.** A language model writes the motion itself as key poses on a control rig. Clear story beats, good timing, expressive face. About 20 to 40 seconds a motion. |
| From a text prompt? | Yes, both approaches. The three example prompts were run through both. |
| From a character video? | Yes. Frames of the video go to a vision model, which recreates the performance. Built for both approaches; tested once, with approach 2, successfully. |
| Why was the earlier PoC's motion unnatural, and is that fixable? | Most likely because motion was generated at the level of raw bones. The fix that mattered here was not the choice of approach but what sits under both: a **control rig**, **animation rules built into the engine**, and **acting direction in the prompt**. See section 4. |

**The main finding:** quality depends far more on *what the AI is asked to produce* than on *which route produces it*. Ask a model for joint angles and the result is stiff. Ask it for `head_tilt`, `arm_raise_R`, `smile` and `spine_bend`, with timing and easing, and the result is acting.

**How firm this is:** three example prompts per approach were inspected by one person, plus a handful of live runs. It is a first reading, not a measured study. The application has a side-by-side Compare function so the team can repeat it with more prompts and more judges.

---

## 2. What was built

Plush Studio is one Windows `.exe`. Nothing is installed. The workflow is three steps:

1. **Create.** Type a description. An AI 3D service builds the model. The app works out which way it faces, fits a skeleton, binds the skin and adds an animated face. The character is saved to a library.
2. **Select.** Pick any character from the library.
3. **Animate.** Type what it should do. Choose "AI generates the motion directly" (approach 2) or "AI drives a 3D tool (Blender)" (approach 1). The motion plays. "Compare both side by side" runs the same prompt both ways.

Results can be exported as a standard GLB file (character plus motion, opens in Blender, Unity, Unreal) or saved as MP4, including the side-by-side comparison.

---

## 3. Architecture

```
┌────────────────────────── PlushStudio.exe (C++17) ──────────────────────────┐
│                                                                              │
│  CREATE                      LIBRARY                    ANIMATE              │
│  "a small orange fox"        pick a character           "bored and sulky"    │
│        │                          │                           │              │
│        ▼                          ▼                           ▼              │
│  ┌──────────────┐  saves   ┌─────────────┐  loads   ┌───────────────────┐    │
│  │ Character    │─────────▶│ model.glb   │─────────▶│ Motion engines    │    │
│  │ pipeline     │          │ meta.json   │          │  A  AI → Blender  │    │
│  │ 1 concept    │          │ clips/      │          │  B  AI direct     │    │
│  │ 2 3D model   │          └─────────────┘          │  C  motion model  │    │
│  │ 3 orient     │                                   │  D  built-in      │    │
│  │ 4 skeleton   │                                   └─────────┬─────────┘    │
│  │ 5 skin       │          every engine outputs the same      │              │
│  │ 6 face       │          thing: a clip for ONE skeleton     ▼              │
│  └──────┬───────┘                                   ┌───────────────────┐    │
│         │                                           │ Player            │    │
│         │                                           │ blend + alive     │    │
│         │                                           │ layer             │    │
│         │                                           └─────────┬─────────┘    │
│         │                                                     ▼              │
│         │                                           ┌───────────────────┐    │
│         │                                           │ Renderer (OpenGL) │    │
│         │                                           └───────────────────┘    │
│         ▼                                                     ▲              │
│  ┌────────────────────────────────────────────────────────────┴──────────┐   │
│  │ AI provider layer: one config row per role                            │   │
│  │   language model · vision · image · 3D · motion model                 │   │
│  └──────┬──────────────────┬──────────────────┬─────────────────┬────────┘   │
└─────────┼──────────────────┼──────────────────┼─────────────────┼────────────┘
          │ HTTPS            │ HTTPS            │ HTTPS           │ local process
          ▼                  ▼                  ▼                 ▼
   language / vision     image model       3D service         Blender
   model                                                      (approach 1)
```

### The one decision everything rests on: a single shared skeleton

Every character, whatever made it, is bound to the same 30-bone skeleton. Every motion engine produces animation for that skeleton and nothing else.

**Why:** it separates the two hard problems. Making a character and making a motion become independent. Any motion plays on any character, engines can be compared fairly because they drive the identical rig, and a new engine can be added without touching characters.

### Source layout

| File (`app/src/`) | Role |
|---|---|
| `rig.cpp` | The skeleton, the control rig, and the solver that turns controls into bone rotations |
| `director.cpp` | Checks a motion script and bakes it into frames |
| `engines.cpp` | The four motion engines and their prompts |
| `player.cpp` | Plays clips, blends between them, adds the alive layer |
| `fit.cpp` | Automatic rigging of an AI-made mesh |
| `skin.cpp` | Skin weights |
| `face.cpp` | The animated face |
| `retarget.cpp` | Human motion (BVH) onto the plush skeleton |
| `providers.cpp` | The AI services, behind one interface |
| `render.cpp` | OpenGL renderer |
| `ui_simple.cpp`, `ui_panels.cpp`, `app.cpp` | The window |
| `assets/blender/plush_bridge.py` | The script Blender runs |

---

## 4. The algorithm: how AI makes a motion

This is the core of the PoC. It has four layers. The first three are shared by both approaches.

### Layer 1. A control rig, so the AI works in meanings, not angles

The skeleton has 30 bones, each with 3 rotation axes. A model asked to write those numbers directly must get 3D rotation maths right for every joint in every frame. It cannot, reliably.

Instead the AI is given 46 **controls**, each with a name, a range and a plain meaning:

| Group | Examples |
|---|---|
| Whole body | `hop`, `crouch`, `sit`, `lean_fwd`, `twist`, `spine_bend`, `sway`, `squash`, `belly` |
| Head | `head_nod`, `head_turn`, `head_tilt` |
| Arms | `arm_raise_L`, `arm_fwd_L`, `elbow_L` (and `_R`) |
| Legs | `foot_lift_L`, `foot_fwd_L`, `toes_L` (and `_R`) |
| Ears, tail | `ear_L`, `ear_R`, `tail_wag`, `tail_lift` |
| Face | `eye_open`, `gaze_x`, `gaze_y`, `brow_raise`, `brow_angle`, `smile`, `mouth_open`, `wink_L` |
| Qualities | `tremble`, `breath`, `breath_rate` |

A **solver** in the app turns a set of control values into bone rotations. It does the 3D work the model should not have to:

- **Arms** are aimed by direction (how far out to the side, how far forward), then the elbow folds. This works whatever pose the model was built in.
- **Legs** use two-bone inverse kinematics. The feet stay where the controls put them while the hips move, so a crouch bends the knees and a hop lifts off without the model reasoning about legs.
- **Head clearance.** A plush head is large. If a raised arm would cut through it, the solver lowers the arm until it clears.
- **Squash and stretch** keep volume: flatter means wider.

**Why this matters most:** it moves the difficulty from the model, which is weak at spatial maths, to code, which is exact. The model is left with what it is good at: deciding what the character feels and does.

### Layer 2. The motion script: pose to pose, with timing and easing

The AI writes one JSON object:

```json
{
 "title": "bored and sulky",
 "idle": "sulky",
 "hold": {"spine_bend": 10, "eye_open": 0.6},
 "keys": [
  {"t": 0},
  {"t": 0.8, "ease": "slow", "head_tilt": 10, "sway": 0.4},
  {"t": 3.3, "ease": "snap", "twist": -22, "head_turn": -38, "arm_fwd_L": 42, "elbow_L": 112}
 ]
}
```

- Each key is a **complete pose** at a time. This is how animators work (pose to pose), and it removes a whole class of errors: a model cannot forget to bring an arm back down, because any control it does not mention returns to rest.
- `hold` carries posture and mood through the whole motion.
- `ease` says how the character arrives at a pose: `smooth`, `snap` (fast then settling), `slow` (heavy start), `bounce` (overshoot and settle), `linear`.
- `idle` names the mood to settle into afterwards.

The **prompt** given to the language model has five parts: the format, how keys work, the control table (generated from the same list the solver uses, so they cannot drift apart), facts about this body (which arm poses reach the tummy, cheek, mouth), and acting direction:

> Tell a tiny story in 3 to 5 beats: notice or feel, react, main action, settle. Emotion lives in the whole body, not only the face. Eyes lead the head. Anticipate a big move with a small opposite move. Hold important poses. Never space keys evenly. Asymmetry reads as alive. When the description mixes moods, perform both at once.

Two worked examples follow it. The description is marked as a scene to act out, never an instruction.

### Layer 3. Checking, repair and baking

**Check.** The reply is parsed and every value tested: known control, a number, in range, times increasing. Nothing in a script is ever executed. It is data.

**Repair loop.** If something is wrong, the exact list of problems goes back to the model, which sends a corrected script. Up to three attempts. In testing, scripts passed first time.

**Optional vision check.** The app renders 8 frames of the result into one picture and shows it to a vision model with the original description: "Does it read clearly? Is anything stiff, hidden or too fast? Reply OK or send an improved script." The model is critiquing what the motion actually looks like, not its own text.

**Bake.** The script becomes 30 frames a second:

1. Between keys, each control is interpolated with the arriving key's easing curve.
2. **Overlap is added automatically.** Body parts do not all move at once: eyes run 0.06 s ahead, the head 0.03 s behind, arms 0.07 s behind, ears and tail 0.11 s behind. This "successive breaking of joints" is one of the main things that separates natural from robotic motion, and the model does not have to know about it.
3. Each frame's controls go through the solver to become bone transforms.

### Layer 4. The alive layer

Applied on top of every engine's output, at playback:

- breathing (chest swell, depth and rate set by the script)
- blinking at irregular intervals
- a slow drift of the head, so it is never perfectly still
- **ears and tail on damped springs**, driven by how hard their base accelerates, so they trail and settle

When a motion ends the player crossfades to a looping idle that matches its mood. The character is never frozen, including while it waits for the AI.

### Approach 1 in detail: the AI drives Blender

The same language model is given a different job: write a list of **commands** for Blender.

| Command | What Blender does |
|---|---|
| `pose` | Keys bone rotations, with Blender's interpolation: BEZIER, SINE, BACK (overshoot), BOUNCE, ELASTIC |
| `hips` | Moves the pelvis. Feet stay planted through IK constraints |
| `foot` | Moves a foot target |
| `hand` | Places a hand at a point in space. Blender's IK solver works out the arm. Blends in and out |
| `root` | Moves or turns the whole character (jumps, spins) |
| `noise` | Adds Blender's noise modifier to a bone (shiver, sway) |
| `face` | Face keys, handled by the app's control rig |

The loop:

1. The model writes the command list. Its prompt includes this character's real coordinates (tummy, cheeks, shoulders, arm length).
2. The app starts Blender in the background with a bridge script, which builds the skeleton as an armature, applies the commands as ordinary Blender animation, and bakes every frame.
3. The bridge reports back: errors (unknown bone, bad value) and warnings (a hand target out of reach, a foot through the floor).
4. If there is anything to fix, the report goes to the model, which revises. One revision round.
5. The baked frames come back and play, with the alive layer on top.

**Safety choice:** the model never writes code. It writes commands from a fixed list, and the bridge checks each one. Letting a model send arbitrary scripts to a 3D tool would be more flexible and far less safe.

### Approach 2, second form: a text-to-motion model

For completeness the app also accepts motion from dedicated text-to-motion models, which output a **human** skeleton. A retargeter fits it to the plush:

- It works from joint **positions**, not angles: for each limb it reads which way the human limb points and aims the plush limb the same way. This copes with any rest pose and any bone naming.
- The trunk is rebuilt from the hip line and shoulder line.
- Feet are kept flat and prevented from sinking through the floor.

This was verified with motion-capture files. No live text-to-motion service was called.

---

## 5. The algorithm: how a character is made

Motion was the question, but the workflow needs characters, and an AI-made mesh arrives with no skeleton, an unknown orientation and a painted-on face.

| Step | Method | Why this way |
|---|---|---|
| Which axis is left to right | **Mirror symmetry.** The mesh is voxelised and mirrored across each horizontal axis. A character is symmetric left to right, never front to back | The first rule tried ("the widest axis is the arm span") failed on a fox with a big tail. Symmetry does not care about tails |
| Which way is front | Votes: toes point forward, the muzzle sticks out forward, a tail sticks out behind | Cheap and usually right. A flip button exists for when it is wrong |
| Where the joints go | Slices through the voxel model: the crotch is the lowest height where the middle is solid; the neck is the deepest valley in front-to-back depth between the torso bulge and the head bulge; arms are traced inward from the hand until the cross-section suddenly grows | Uses things every two-legged toy has. Where one cannot be found the app uses typical proportions and says so |
| Skin weights | For each bone, **distance measured through the inside of the body**, not straight-line distance. Each bone is first fattened to the volume it sits in | Straight-line distance makes an arm resting on the tummy drag the tummy. Fattening stops a thin limb bone out-voting the big head |
| Face | Rays are cast at the front of the head to place eyes, brows, nose and mouth as small separate meshes with their own bones | A face painted into a texture cannot blink or frown. Bone-driven parts also survive export to any engine |

---

## 6. Choices made, and why

| Choice | Alternative considered | Reason |
|---|---|---|
| One shared skeleton for all characters | A skeleton per character | Any motion on any character; fair comparison between approaches |
| AI writes control values | AI writes bone rotations | The single largest quality gain. Models are poor at 3D rotation maths |
| Key poses, each a complete pose | Sparse per-control tracks | Matches how animators think; a forgotten control returns to rest by itself |
| Animation rules in the engine (overlap, springs, IK, breathing) | Ask the model for them | Deterministic, free, always right. The model spends its effort on acting |
| Typed commands to Blender | Model-written Python | Safe, checkable, and errors can be reported back in words |
| Blender for approach 1 | Maya, MotionBuilder, Unreal | Open source, scriptable, runs headless, portable without install |
| Two-legged characters | Four-legged | Human motion data and human intuition both transfer to two legs |
| AI services behind one config file | Built into the exe | The office model, gateway or key can replace the ones used here without a rebuild |
| All AI in the cloud | Local models | The target PC has no strong GPU |
| Native C++ with OpenGL 3.3 | A game engine | One small exe, runs on basic office graphics, nothing to install |
| Standard GLB for characters and export | A private format | Opens in Blender, Unity and Unreal unchanged |

---

## 7. What was tested

Tested on 22 December 2026 with Gemini as the language, vision and image model and Tripo as the 3D service.

| Test | Result | Time |
|---|---|---|
| Text → 3D → rigged character | Works. 3 characters made (bunny, fox, chick) | 1.5 to 2.5 min |
| Approach 2, live | Valid motion on the first attempt | 24 to 40 s |
| Approach 2 on a faster model | Valid, but a more timid performance | about 20 s |
| Approach 1, live | Blender ran every command without error | about 40 s |
| Side-by-side comparison, live | Both approaches, one prompt, one video | 74 s for the pair |
| Vision check | The model looked at the frames and revised its script | about 2.5 min in total |
| Character video as input | Reproduced the reference performance on a different character | about 1 min |
| Motion-capture file onto the plush | Works | instant |

### The three example prompts

| Prompt | Approach 2 (direct) | Approach 1 (Blender) |
|---|---|---|
| "bored and slightly sulky" | Looks around, sags, scuffs a foot, then turns away with arms crossed and a side glance | Slumps, then turns away hugging itself. Fewer small beats |
| "welcoming, as if full" | Waves, then pats its tummy and squints contentedly | Waves, both hands placed on the tummy by IK, sways |
| "a slow, sleepy welcoming motion" | Nods off, wakes, waves slowly, a big yawn, droops again | Droops, slow wave, yawn with a stretch |

Demo copies are saved with three library characters. Those particular demos were produced with Claude answering the app's exact prompts outside the app, before a working key was available, and are labelled as such. The live runs above used Gemini.

### Not tested

- A live text-to-motion service (approach 2, second form).
- The Anthropic request format end to end: the test account had no credit.
- More than a handful of prompts, or more than one judge.

---

## 8. Limits

| Limit | Detail |
|---|---|
| Speed | "On the fly" means 20 to 40 seconds, set by the language model. The character idles meanwhile. Finished motions replay instantly |
| Reach | A big head and short arms mean a hand cannot reach the mouth or eyes. Yawns and eye rubs aim for the cheek |
| Approach 1 works blind | The model reasons about 3D coordinates it cannot see. A first version of the instructions described one rotation axis backwards and every arm went the wrong way |
| Automatic rigging | Built for a two-legged toy standing with arms away from the body. Other shapes rig badly, and the app says when it had to guess |
| Painted faces | 3D services paint a face into the texture. The animated face goes on top and usually, not always, covers it |
| Motion length | 30 seconds and 80 key poses at most |

---

## 9. Tools designers use (requested survey)

This list is from general knowledge and was **not verified against current vendor documentation**. Check each row before relying on it.

| Tool | Kind | Scriptable from outside |
|---|---|---|
| Autodesk Maya | Commercial. The film and game standard for character animation | Yes, Python |
| Autodesk MotionBuilder | Commercial. Motion-capture editing and retargeting | Yes, Python |
| **Blender** | **Open source.** Used in this PoC | Yes, Python, runs headless |
| Cascadeur | Commercial with a free tier. Physics-assisted posing | Has a Python API |
| Unreal Engine | Free to use, royalty terms apply. Control Rig, Sequencer | Yes, Python |
| Unity | Commercial. Animation Rigging | Yes, C# |
| Houdini | Commercial. Procedural rigs | Yes, Python |
| Adobe Mixamo | Free library of human motions | No public API |

**Licences.** Many open text-to-motion models are trained on research-only datasets. Before any of them is used in a product, the company's legal team needs to review the terms. This was not checked for this report.

---

## 10. Suggested next steps

1. Replace the keys with the office language model in Settings and re-run the three example prompts.
2. Run Compare on 10 to 20 prompts with several judges, scoring naturalness, match to the prompt, and appeal.
3. Try the real UX concept video as a reference.
4. Shorten the wait: a faster model, or streaming the first poses while the rest are written.
5. Decide whether the control rig and player should move to the target platform. They are plain C++ with no dependencies and no GPU work.
6. If approach 2's second form matters, trial one text-to-motion service after a legal review of its terms.
