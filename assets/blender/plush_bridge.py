"""Plush Studio <-> Blender bridge.

Run by the app as:
    blender --background --factory-startup --python plush_bridge.py -- job.json result.json

job.json holds the plush skeleton and a list of commands written by a language model.
This script builds the skeleton as a Blender armature, turns each command into ordinary
Blender animation (keyframes with Blender's interpolation and easing, IK constraints for
hands and feet, noise F-curve modifiers), lets Blender evaluate it, and writes the baked
result back. Commands are data: nothing from the job file is ever executed as code.

Spaces: the app is Y-up (X = the character's left, Z = front). Blender is Z-up.
"""
import json
import math
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector

INTERPS = {"BEZIER", "SINE", "QUAD", "CUBIC", "BACK", "BOUNCE", "ELASTIC", "LINEAR"}
POSABLE = {"hips", "spine", "chest", "neck", "head", "arm_L", "forearm_L", "hand_L", "arm_R", "forearm_R", "hand_R",
           "ear_L", "ear_L2", "ear_R", "ear_R2", "tail"}
# app (Y-up) -> Blender (Z-up): a quarter turn about X
C = Matrix(((1, 0, 0), (0, 0, -1), (0, 1, 0)))
CT = C.transposed()


def to_blender(v):
    return Vector((v[0], -v[2], v[1]))


def from_blender(v):
    return (v.x, v.z, -v.y)


def number(x, lo, hi, default=0.0):
    try:
        x = float(x)
    except (TypeError, ValueError):
        return default
    if x != x:
        return default
    return max(lo, min(hi, x))


def vec3(x, limit):
    if not isinstance(x, (list, tuple)) or len(x) != 3:
        return None
    return [number(c, -limit, limit) for c in x]


def action_fcurves(action):
    """Blender 5 removed Action.fcurves. Older versions still have it."""
    if hasattr(action, "fcurves"):
        return list(action.fcurves)
    return [fc for layer in action.layers for strip in layer.strips for bag in strip.channelbags for fc in bag.fcurves]


def main():
    args = sys.argv[sys.argv.index("--") + 1:]
    with open(args[0], encoding="utf-8") as f:
        job = json.load(f)
    errors, warnings = [], []
    fps = int(job.get("fps", 30))
    duration = number(job.get("duration", 6), 1, 20, 6)
    commands = job.get("commands", [])
    if not isinstance(commands, list):
        commands = []
    for c in commands:
        if isinstance(c, dict) and "t" in c:
            duration = max(duration, number(c["t"], 0, 20))
    frames = int(round(duration * fps)) + 1

    scene = bpy.context.scene
    scene.render.fps = fps
    scene.frame_start, scene.frame_end = 0, frames - 1
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o, do_unlink=True)

    # ---- build the armature
    arm_data = bpy.data.armatures.new("plush")
    arm = bpy.data.objects.new("plush", arm_data)
    scene.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    names = []
    for b in job["bones"]:
        eb = arm_data.edit_bones.new(b["name"])
        eb.head, eb.tail = to_blender(b["head"]), to_blender(b["tail"])
        if b["parent"]:
            eb.parent = arm_data.edit_bones[b["parent"]]
        names.append(b["name"])
    by_name = {b["name"]: b for b in job["bones"]}
    # IK goals live in the armature as children of the root, so they travel with jumps and turns
    for side in "LR":
        for goal, src in (("ik_foot_" + side, "foot_" + side), ("ik_hand_" + side, "hand_" + side)):
            eb = arm_data.edit_bones.new(goal)
            eb.head, eb.tail = to_blender(by_name[src]["head"]), to_blender(by_name[src]["tail"])
            eb.parent = arm_data.edit_bones["root"]
            eb.use_deform = False
    bpy.ops.object.mode_set(mode="POSE")
    pose = arm.pose.bones
    rest = {pb.name: pb.bone.matrix_local.to_3x3() for pb in pose}
    for pb in pose:
        pb.rotation_mode = "QUATERNION"
    for side in "LR":
        ik = pose["shin_" + side].constraints.new("IK")
        ik.target, ik.subtarget, ik.chain_count = arm, "ik_foot_" + side, 2
        cr = pose["foot_" + side].constraints.new("COPY_ROTATION")
        cr.target, cr.subtarget = arm, "ik_foot_" + side
        ik = pose["forearm_" + side].constraints.new("IK")
        ik.name = "HandIK"
        ik.target, ik.subtarget, ik.chain_count = arm, "ik_hand_" + side, 2
        ik.influence = 0.0
        ik.keyframe_insert("influence", frame=0)

    arm.animation_data_create()
    wanted_interp = {}   # (data_path, frame) -> interpolation for the segment arriving at that key
    last_quat = {}

    def frame_of(c):
        return int(round(number(c.get("t", 0), 0, 20) * fps))

    def remember(path, frame, interp):
        wanted_interp[(path, frame)] = interp if interp in INTERPS else "BEZIER"

    def key_rotation(name, local_app, frame, interp):
        """local_app: 3x3 rotation relative to the rest pose, in the app's axes."""
        local_b = C @ local_app @ CT
        basis = rest[name].inverted() @ local_b @ rest[name]
        q = basis.to_quaternion()
        if name in last_quat and last_quat[name].dot(q) < 0:
            q.negate()
        last_quat[name] = q.copy()
        pb = pose[name]
        pb.rotation_quaternion = q
        pb.keyframe_insert("rotation_quaternion", frame=frame)
        remember(pb.path_from_id("rotation_quaternion"), frame, interp)

    def key_location(name, offset_app, frame, interp):
        pb = pose[name]
        pb.location = rest[name].inverted() @ to_blender(offset_app)
        pb.keyframe_insert("location", frame=frame)
        remember(pb.path_from_id("location"), frame, interp)

    def euler_app(p, y, r):
        # the same order the app's own rig uses: yaw, then pitch, then roll
        return (Matrix.Rotation(math.radians(y), 3, "Y") @ Matrix.Rotation(math.radians(p), 3, "X") @ Matrix.Rotation(math.radians(r), 3, "Z"))

    # every animated thing starts from rest at frame 0
    started = set()

    def start(name):
        if name in started:
            return
        started.add(name)
        key_rotation(name, Matrix.Identity(3), 0, "BEZIER")
        if name in ("hips", "root") or name.startswith("ik_"):
            key_location(name, (0, 0, 0), 0, "BEZIER")

    hand_state = {"L": (0, False), "R": (0, False)}  # frame of the last hand event, IK on?
    for n, c in enumerate(sorted([c for c in commands if isinstance(c, dict)], key=lambda c: number(c.get("t", 0), 0, 20))):
        op = c.get("op")
        f = frame_of(c)
        interp = str(c.get("interp", "BEZIER")).upper()
        if interp not in INTERPS:
            warnings.append("unknown interp '%s', used BEZIER" % c.get("interp"))
            interp = "BEZIER"
        if op == "pose":
            bones = c.get("bones")
            if not isinstance(bones, dict):
                errors.append("pose at t=%s needs a 'bones' object" % c.get("t"))
                continue
            for name, rot in bones.items():
                if name not in POSABLE or name not in pose:
                    errors.append("unknown bone '%s'. Use one of: %s" % (name, ", ".join(sorted(POSABLE))))
                    continue
                r = vec3(rot, 180)
                if r is None:
                    errors.append("rotation for '%s' must be [pitch, yaw, roll]" % name)
                    continue
                start(name)
                key_rotation(name, euler_app(*r), f, interp)
        elif op == "hips":
            o = vec3(c.get("offset"), 0.6)
            if o is None:
                errors.append("hips needs 'offset': [x, y, z]")
                continue
            start("hips")
            key_location("hips", o, f, interp)
        elif op == "root":
            o = vec3(c.get("offset", [0, 0, 0]), 2.0)
            start("root")
            key_location("root", o or (0, 0, 0), f, interp)
            key_rotation("root", euler_app(0, number(c.get("turn", 0), -720, 720), 0), f, interp)
        elif op == "foot":
            side = c.get("side")
            if side not in ("L", "R"):
                errors.append("foot needs 'side': 'L' or 'R'")
                continue
            o = vec3(c.get("offset", [0, 0, 0]), 0.6) or (0, 0, 0)
            name = "ik_foot_" + side
            start(name)
            key_location(name, o, f, interp)
            key_rotation(name, euler_app(-number(c.get("pitch", 0), -60, 60), 0, 0), f, interp)
        elif op == "hand":
            side = c.get("side")
            if side not in ("L", "R"):
                errors.append("hand needs 'side': 'L' or 'R'")
                continue
            name = "ik_hand_" + side
            con = pose["forearm_" + side].constraints["HandIK"]
            last_f, was_on = hand_state[side]
            target = c.get("target")
            if target is None:
                if was_on:
                    con.influence = 1.0
                    con.keyframe_insert("influence", frame=max(last_f, f - int(fps * 0.5)))
                    con.influence = 0.0
                    con.keyframe_insert("influence", frame=f)
                hand_state[side] = (f, False)
                continue
            t = vec3(target, 2.0)
            if t is None:
                errors.append("hand target must be [x, y, z] or null")
                continue
            shoulder = Vector(by_name["arm_" + side]["head"])
            reach = (Vector(by_name["hand_" + side]["tail"]) - Vector(by_name["forearm_" + side]["head"])).length + \
                    (Vector(by_name["forearm_" + side]["head"]) - shoulder).length
            if (Vector(t) - shoulder).length > reach * 1.25:
                warnings.append("hand %s target at t=%.2f is %.2f from the shoulder but the arm is only %.2f long: it will not reach"
                                % (side, number(c.get("t", 0), 0, 20), (Vector(t) - shoulder).length, reach))
            offset = [t[i] - by_name["hand_" + side]["head"][i] for i in range(3)]
            if not was_on:
                # blend from the posed arm into IK over the half second before this key
                blend_start = max(last_f, f - int(fps * 0.5))
                con.influence = 0.0
                con.keyframe_insert("influence", frame=blend_start)
                start(name)
                key_location(name, offset, blend_start, "BEZIER")
            con.influence = 1.0
            con.keyframe_insert("influence", frame=f)
            start(name)
            key_location(name, offset, f, interp)
            hand_state[side] = (f, True)
        elif op == "noise":
            name = c.get("bone")
            if name not in POSABLE or name not in pose:
                errors.append("noise: unknown bone '%s'" % name)
                continue
            start(name)
            strength = math.radians(number(c.get("strength", 2), 0, 25)) * 0.5
            speed = number(c.get("speed", 1), 0.1, 10, 1)
            path = pose[name].path_from_id("rotation_quaternion")
            for fc in action_fcurves(arm.animation_data.action):
                if fc.data_path == path and fc.array_index in (1, 2, 3):
                    m = fc.modifiers.new("NOISE")
                    m.strength = strength * 2
                    m.scale = 14.0 / speed
                    m.phase = 7.3 * fc.array_index + number(c.get("seed", n), 0, 1e6)
                    m.depth = 1
        elif op == "face":
            pass  # the app animates the face itself
        else:
            errors.append("unknown op '%s'. Use pose, hips, root, foot, hand, noise or face" % op)

    # "interp" describes the move INTO a key. Blender stores it on the key the move starts from.
    action = arm.animation_data.action
    if action:
        for fc in action_fcurves(action):
            points = sorted(fc.keyframe_points, key=lambda k: k.co.x)
            for i in range(1, len(points)):
                interp = wanted_interp.get((fc.data_path, int(round(points[i].co.x))), "BEZIER")
                points[i - 1].interpolation = interp
                points[i - 1].easing = "EASE_OUT" if interp in ("BACK", "BOUNCE", "ELASTIC") else "AUTO"
            fc.update()

    # ---- let Blender evaluate everything and read the result back
    out_frames = []
    deps = bpy.context.evaluated_depsgraph_get()
    for f in range(frames):
        scene.frame_set(f)
        deps = bpy.context.evaluated_depsgraph_get()
        ev = arm.evaluated_get(deps)
        row = []
        for name in names:
            pb = ev.pose.bones[name]
            delta = (pb.matrix.to_3x3().normalized() @ rest[name].inverted())  # change from rest, armature space
            q = (CT @ delta @ C).to_quaternion()
            p = from_blender(pb.head)
            row.append([round(p[0], 5), round(p[1], 5), round(p[2], 5), round(q.x, 6), round(q.y, 6), round(q.z, 6), round(q.w, 6)])
        out_frames.append(row)

    # feet through the floor are worth telling the model about
    lowest = min(min(fr[names.index("foot_L")][1], fr[names.index("foot_R")][1]) for fr in out_frames)
    rest_ankle = by_name["foot_L"]["head"][1]
    if lowest < rest_ankle - 0.03:
        warnings.append("a foot sinks %.2f below the floor at some point" % (rest_ankle - lowest))

    with open(args[1], "w", encoding="utf-8") as f:
        json.dump({"fps": fps, "frames": out_frames, "errors": errors[:20], "warnings": warnings[:20],
                   "blender": bpy.app.version_string}, f, separators=(",", ":"))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:  # report instead of leaving the app guessing
        import traceback
        traceback.print_exc()
        try:
            with open(sys.argv[sys.argv.index("--") + 2], "w", encoding="utf-8") as f:
                json.dump({"errors": ["bridge crashed: %s" % e], "warnings": [], "frames": []}, f)
        except Exception:
            pass
        sys.exit(1)
