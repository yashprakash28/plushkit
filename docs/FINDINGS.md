# Findings: AI-generated motion for a 3D character

> **Note, 24 Dec 2026:** this report describes the app as it was on 22 Dec, with four motion engines. The animation branch keeps only "AI drives Blender" and adds changing a motion in plain words. See [ANIMATION.md](ANIMATION.md).

**Written:** 22 Dec 2026, for the technical investigation the PoC was asked to answer.
**Question:** what level of quality is achievable when generative AI makes 3D motion for an avatar, and by which route?

## Short answer

| Route | Works? | Motion quality seen | Speed | Main limit |
|---|---|---|---|---|
| **A. AI drives an existing 3D tool** (a language model sends commands to Blender) | Yes | Clear and readable, a little stiff | About 40 s: one model call plus 1 to 2 s of Blender | The model works blind in 3D space: it guesses coordinates for hand targets |
| **B1. Direct generation by a language model** (it writes key poses on a control rig) | Yes | The best of the routes tried: clear story beats, good timing, expressive face | About 20 to 40 s: one model call | Quality depends on how good the control rig is |
| **B2. Direct generation by a text-to-motion model**, retargeted to the character | Retargeting works. No live model was tested | Natural body mechanics when fed motion-capture data | Depends on the service | Models are trained on humans, so faces, ears and tails get nothing, and licences are restrictive |
| Baseline: hand-made motions picked by keyword | Yes | Good, but only for prompts that were foreseen | Instant | Not generative |

**What made the biggest difference was not the route.** It was three things underneath all of them:

1. **A control rig instead of raw bones.** Asking a model for joint angles gives stiff, broken motion. Asking it for `head_tilt`, `arm_raise_R`, `smile` and `spine_bend` gives acting. The earlier poor result most likely came from generating at the bone level.
2. **Animation rules built into the app, not left to the model**: eyes lead the head, ears and tail trail on springs, feet stay planted, breathing and blinking never stop.
3. **Acting direction in the prompt**: tell a tiny story in beats, hold poses, anticipate, be asymmetric.

## What was built to find this out

Plush Studio, a native Windows app in C++. One prompt makes a character, the character goes into a library, and any character can be animated from a prompt by any of the routes above. A Compare screen runs one prompt through several routes side by side on the same character and saves the result as one video.

All routes target one shared 30-bone skeleton, so a motion made by any route plays on any character.

## How it was tested, honestly

| Test | How |
|---|---|
| Text → 3D character | Real generations with Tripo, then the app's automatic rigging. 2 of 2 models rigged correctly after one fix to orientation detection |
| Route B1 quality | The app's exact prompt was given to Claude outside the app for the three example prompts. All three replies passed the app's checks on the first try and were played back |
| Route A quality | Same method. Blender 4.2 really ran the commands. First-round replies had arms going the wrong way because the instructions described an axis backwards. After correcting the instructions, all three ran without errors |
| Route B2 | Motion-capture BVH files retargeted onto the plush. No text-to-motion service was called |
| Live calls from inside the app | Done with Gemini (`gemini-pro-latest`): direct generation, the Blender route, the vision check and a reference video all returned usable motion on the first attempt |
| Timing, live | Direct generation about 40 s, Blender route about 40 s, vision check about 2.5 min in total, reference video about 1 min. A faster model (`gemini-3.8-flash`) halved the time and gave a more timid performance |

So the quality statements above come from 3 prompts per route and one evaluator. Treat them as a first reading, not a measurement. The Compare screen exists so the team can repeat this with more prompts and more judges.

## The three example prompts

| Prompt | Route B1 (direct) | Route A (Blender) |
|---|---|---|
| "bored and slightly sulky" | Looks around, sags, scuffs a foot, then turns away with arms crossed and a side glance | Slumps, then turns away hugging itself. Fewer small beats |
| "welcoming, as if full after a big meal" | Waves, then pats its tummy and squints contentedly | Waves, both hands to the tummy through IK, sways |
| "a slow, sleepy welcoming motion" | Nods off, wakes, waves slowly, a big yawn, droops again | Droops, slow wave, yawn with a stretch |

Demo copies of all six are saved with the Bear, Bunny and Orange Fox characters in the library.

## Route A in detail: tools that designers use

The brief asked which tools are in use and what open-source equivalents exist. This table is from general knowledge of the field and **was not verified against current vendor documentation**. Check each row before relying on it.

| Tool | Kind | Scriptable from outside | Notes |
|---|---|---|---|
| Autodesk Maya | Commercial, the film and game standard for character animation | Yes, Python and MEL | Licence cost. Runs headless |
| Autodesk MotionBuilder | Commercial, motion-capture editing and retargeting | Yes, Python | Strong for mocap clean-up |
| Blender | **Open source (GPL)** | Yes, Python, runs headless | Used in this PoC. Portable zip, no install |
| Cascadeur | Commercial with a free tier, physics-assisted posing | Has a Python API | Its AI posing helps a human animator; worth a separate trial |
| Unreal Engine (Control Rig, Sequencer) | Free to use, royalty terms apply | Yes, Python and Blueprints | Heavy install. Good if the product already uses Unreal |
| Unity | Commercial | Yes, C# editor scripts | Animation Rigging package |
| Houdini (KineFX) | Commercial | Yes, Python | Procedural rigs |
| Adobe Mixamo | Free web library of human motions with auto-rigging | No public API | Human characters only |

**What the PoC shows about Route A:** a language model can drive Blender reliably when it gets a small, typed set of commands (pose a bone, move the hips, place a foot, reach a hand to a point with IK, add noise) instead of free-form scripts. The app never runs model-written code: the commands are data, checked against a fixed list. When Blender reports an error or a warning the model gets one chance to fix it.

**Where Route A was weaker:** the model has to reason about 3D coordinates and rotation axes. The first instructions had one axis described the wrong way round and every arm went the wrong way. Route B1 avoids this whole class of problem because its controls have meanings, not axes.

**Where Route A is stronger:** real IK (a hand placed exactly on the tummy), Blender's easing curves and noise, and a path to cloth or soft-body simulation that a control rig cannot offer.

## Route B2 in detail: text-to-motion models

Not verified against current sources. Known families: open research models such as MDM, MoMask, T2M-GPT, MotionGPT and MotionLCM, and commercial services such as DeepMotion's SayMotion (text) and Animate 3D (video), Rokoko Vision and Move.ai (video).

Points that matter for a product:

- They output **human** motion. For a non-human avatar everything above the neck, plus ears and tail, has to come from somewhere else. In this app the alive layer and the control rig supply it.
- **Licences need a lawyer or the company's legal team before any product use.** Many open models are trained on datasets (AMASS, HumanML3D) whose terms allow research use only, and several rely on the SMPL body model, which has its own non-commercial terms. This was true to my knowledge at the time of writing and was not re-checked.
- The app accepts any of them through one small HTTP contract or a `.bvh` file. See [PROVIDERS.md](PROVIDERS.md).

## Video as input

The app can take a reference video: it pulls 8 frames and gives them to a vision model with the instruction to recreate the performance on the character. Tested live once: given a video of the fox doing the "full tummy welcome", the model reproduced the wave followed by both hands on the tummy on a different character. One video is not a study. The UX concept video is the next thing to try.

## Limits found

| Limit | Detail |
|---|---|
| Arms too short to reach the face | A big plush head and stubby arms mean a hand cannot reach the mouth or eyes. Yawns and eye rubs aim for the cheek. A character design decision, not an AI one |
| Painted faces | 3D services paint a face into the texture. The app adds its own animated eyes, brows and mouth on top. They usually cover the painted ones but not always exactly |
| Automatic rigging | Built for a two-legged toy standing with arms away from the body. A sitting pose, four legs or arms glued to the body will rig badly. The app says so when it had to guess |
| Orientation | Front and back are guessed from toes, muzzle and tail. Buttons to flip or turn are in the Create tab |
| Long motions | Scripts are capped at 30 s and 80 key poses |
| Speed | "On the fly" currently means 20 to 40 seconds a motion, set by the language model. The character idles while it waits. Finished motions replay instantly |
| Blank-face concept pictures | Asking the image model for a face with no eyes or mouth (so the animated face can go on) can produce an odd concept picture. The 3D result was still usable |

## Suggested next steps

1. Connect the office language-model key, press Test in Settings, and re-run the three example prompts with the office model.
2. Run the Compare screen on 10 to 20 prompts with a few judges, scoring naturalness, match to the prompt, and charm.
3. Try the UX concept video as a reference.
4. If Route B2 matters, get a trial of one text-to-motion service and have legal review its terms first.
5. Decide whether the control-rig approach should move to the target platform. The rig and player are plain C++ with no dependencies and no GPU work.
