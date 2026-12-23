# Motion scripts and the control rig

Every character in the library is bound to the same 30-bone skeleton. A **motion script** is a list of key poses on that skeleton's **controls**. The "direct generation" engine asks a language model to write one. The built-in motions in `assets/motions/builtin.json` are the same format, written by hand.

## Format

```json
{
 "title": "wave hello",
 "idle": "happy",
 "loop": false,
 "hold": {"smile": 0.8},
 "keys": [
  {"t": 0},
  {"t": 0.7, "ease": "bounce", "arm_raise_R": 140, "elbow_R": 35, "head_tilt": -9},
  {"t": 2.9}
 ]
}
```

| Field | Meaning |
|---|---|
| `title` | Short name |
| `idle` | Mood it settles into afterwards: `neutral`, `happy`, `sad`, `sleepy`, `sulky`, `excited` |
| `loop` | `true` for idles |
| `hold` | Control values that stay for the whole motion |
| `keys` | 2 to 80 key poses, `t` in seconds, always increasing |

Each key is a **complete pose**. A control the key does not name takes its `hold` value, or its rest value.

`ease` is how the character arrives at a key: `smooth` (default), `snap` (fast, then settling), `slow` (gentle start), `bounce` (overshoot and settle), `linear`.

## What the app adds by itself

- **Overlap.** Eyes lead by about 0.06 s, the head trails by 0.03 s, arms by 0.07 s, ears and tail by 0.11 s.
- **The alive layer**, on top of every engine: breathing, blinking, a slow head drift, and ears and tail that swing on springs. Switch it off with the **Alive** box above the viewport.
- **Leg IK.** Feet stay where the controls put them while the hips move.
- **Head clearance.** A raised arm is lowered until it clears the head.

## Controls

Angles are degrees. "Its left" is the character's own left.

| Control | Range | Rest | Meaning |
|---|---|---|---|
| `move_x`, `move_z` | -1 to 1 | 0 | Step sideways or forward. 1 = one body height |
| `turn` | -180 to 180 | 0 | Turn the whole body, + to its left |
| `hop` | 0 to 1 | 0 | Height off the floor |
| `crouch` | 0 to 1 | 0 | Bend the knees, feet planted |
| `sit` | 0 to 1 | 0 | 1 = sitting, legs out in front |
| `lean_fwd` | -35 to 70 | 0 | Bow forward (+) or lean back (-) |
| `lean_side` | -35 to 35 | 0 | Lean, + to its left |
| `twist` | -50 to 50 | 0 | Turn the upper body, feet stay |
| `spine_bend` | -25 to 50 | 0 | + slumps, - arches proudly |
| `sway` | -1 to 1 | 0 | Weight over one foot |
| `squash` | -0.35 to 0.35 | 0 | + flat and wide, - tall |
| `belly` | 0 to 1 | 0 | Puff the tummy |
| `head_nod` | -40 to 55 | 0 | + looks down |
| `head_turn` | -75 to 75 | 0 | + to its left |
| `head_tilt` | -35 to 35 | 0 | + toward its left shoulder |
| `arm_raise_L`, `arm_raise_R` | 0 to 175 | 32 | 0 down, 90 sideways, 170 up |
| `arm_fwd_L`, `arm_fwd_R` | -50 to 90 | 0 | 90 points forward |
| `elbow_L`, `elbow_R` | 0 to 130 | 10 | Folds the forearm forward and inward |
| `foot_lift_L`, `foot_lift_R` | 0 to 1 | 0 | Lift a foot |
| `foot_fwd_L`, `foot_fwd_R` | -1 to 1 | 0 | Foot forward or back |
| `foot_side_L`, `foot_side_R` | 0 to 1 | 0 | Foot out to the side |
| `toes_L`, `toes_R` | -30 to 45 | 0 | + lifts the toes |
| `ear_L`, `ear_R` | -1 to 1 | 0 | -1 droops, +1 perks |
| `tail_wag` | 0 to 1 | 0 | Wagging strength |
| `tail_lift` | -1 to 1 | 0 | Up or tucked |
| `eye_open` | 0 to 1.4 | 1 | 0 closed, 0.5 sleepy, 1.4 wide |
| `wink_L`, `wink_R` | 0 to 1 | 0 | Close one eye |
| `gaze_x`, `gaze_y` | -1 to 1 | 0 | Where the eyes look |
| `brow_raise` | -1 to 1 | 0 | Brows up or down |
| `brow_angle` | -1 to 1 | 0 | -1 angry, +1 sad |
| `smile` | -1 to 1 | 0 | +1 smile, -1 frown |
| `mouth_open` | 0 to 1 | 0 | Yawn, gasp, laugh |
| `tremble` | 0 to 1 | 0 | Shiver |
| `breath` | 0 to 2.5 | 1 | Breathing depth |
| `breath_rate` | 0.3 to 3 | 1 | Breathing speed |

The list lives in one place in the code: `controlDefs()` in `app/src/rig.cpp`. The prompt sent to the language model is built from that same list, so adding a control there teaches the model about it too.

## Safety

A script is numbers on named controls. Nothing in it is executed. Unknown controls are rejected and the model is asked to correct them (up to 3 tries). Out-of-range numbers are clamped.

## Adding a built-in motion

Add an entry to `assets/motions/builtin.json`:

```json
{"name": "my_motion", "kind": "action", "tags": ["words", "that", "trigger", "it"], "script": { ... }}
```

`tags` are the words the offline matcher looks for when no language model is connected. No rebuild is needed.
