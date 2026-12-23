#include "rig.h"
#include <cstring>
#include <unordered_map>

namespace px {

const char* const BONE_NAME[BONE_COUNT] = {
    "root", "hips", "spine", "chest", "neck", "head",
    "ear_L", "ear_L2", "ear_R", "ear_R2",
    "arm_L", "forearm_L", "hand_L", "arm_R", "forearm_R", "hand_R",
    "leg_L", "shin_L", "foot_L", "leg_R", "shin_R", "foot_R",
    "tail",
    "eye_L", "eye_R", "brow_L", "brow_R", "mouth_L", "mouth_R", "mouth_low"};

const int BONE_PARENT[BONE_COUNT] = {
    -1, ROOT, HIPS, SPINE, CHEST, NECK,
    HEAD, EAR_L, HEAD, EAR_R,
    CHEST, ARM_L, FOREARM_L, CHEST, ARM_R, FOREARM_R,
    HIPS, LEG_L, SHIN_L, HIPS, LEG_R, SHIN_R,
    HIPS,
    HEAD, HEAD, HEAD, HEAD, HEAD, HEAD, HEAD};

int boneByName(const std::string& name) {
    for (int i = 0; i < BONE_COUNT; ++i)
        if (name == BONE_NAME[i]) return i;
    return -1;
}

Pose Rig::restPose() const {
    Pose p;
    for (int b = 0; b < BONE_COUNT; ++b) p[b].t = offset(b);
    return p;
}

Vec3 Rig::boneEnd(int b) const {
    switch (b) {
        case HIPS: return rest[SPINE];
        case SPINE: return rest[CHEST];
        case CHEST: return rest[NECK];
        case NECK: return rest[HEAD];
        case EAR_L: return rest[EAR_L2];
        case EAR_R: return rest[EAR_R2];
        case ARM_L: return rest[FOREARM_L];
        case FOREARM_L: return rest[HAND_L];
        case ARM_R: return rest[FOREARM_R];
        case FOREARM_R: return rest[HAND_R];
        case LEG_L: return rest[SHIN_L];
        case SHIN_L: return rest[FOOT_L];
        case LEG_R: return rest[SHIN_R];
        case SHIN_R: return rest[FOOT_R];
        default: return tip[b];
    }
}

void Rig::worldMatrices(const Pose& pose, Mat4* world) const {
    for (int b = 0; b < BONE_COUNT; ++b) {  // parents always come before children
        Mat4 local = compose(pose[b]);
        world[b] = BONE_PARENT[b] < 0 ? local : world[BONE_PARENT[b]] * local;
    }
}

void Rig::skinMatrices(const Pose& pose, Skin& out) const {
    Mat4 world[BONE_COUNT];
    worldMatrices(pose, world);
    for (int b = 0; b < BONE_COUNT; ++b) out[b] = world[b] * translation(-rest[b]);
}

// ---- controls -------------------------------------------------------------------------
const std::vector<ControlDef>& controlDefs() {
    static const std::vector<ControlDef> defs = {
        // whole body
        {"move_x", -1, 1, 0, "step sideways, + is its left. 1 = one body height"},
        {"move_z", -1, 1, 0, "step forward (+) or back (-). 1 = one body height"},
        {"turn", -180, 180, 0, "turn the whole body, degrees, + is to its left"},
        {"hop", 0, 1, 0, "height off the floor. 0.3 is a small hop, 1 a big jump"},
        {"crouch", 0, 1, 0, "bend the knees and sink, feet stay planted"},
        {"sit", 0, 1, 0, "1 = sitting on the floor with legs out in front"},
        {"lean_fwd", -35, 70, 0, "bow forward (+) or lean back (-), degrees"},
        {"lean_side", -35, 35, 0, "lean the upper body, + is to its left"},
        {"twist", -50, 50, 0, "turn the upper body while the feet stay, + is to its left"},
        {"spine_bend", -25, 50, 0, "curl the back: + slumps forward, - arches proudly"},
        {"sway", -1, 1, 0, "shift the weight over one foot, + is its left"},
        {"squash", -0.35, 0.35, 0, "+ squashes the body flat and wide, - stretches it tall"},
        {"belly", 0, 1, 0, "puff the tummy out"},
        // head
        {"head_nod", -40, 55, 0, "head pitch, + looks down, - looks up"},
        {"head_turn", -75, 75, 0, "head yaw, + is to its left"},
        {"head_tilt", -35, 35, 0, "head roll, + tips toward its left shoulder"},
        // arms. raise: 0 hangs down, 90 points sideways, 170 points up
        {"arm_raise_L", 0, 175, 32, "left arm lift out to the side: 0 down, 90 sideways, 170 up"},
        {"arm_raise_R", 0, 175, 32, "right arm, same as arm_raise_L"},
        {"arm_fwd_L", -50, 90, 0, "left arm swing: 90 points straight forward, - goes behind"},
        {"arm_fwd_R", -50, 90, 0, "right arm, same as arm_fwd_L"},
        {"elbow_L", 0, 130, 10, "left elbow bend. The forearm folds forward and inward (toward face or tummy)"},
        {"elbow_R", 0, 130, 10, "right elbow, same as elbow_L"},
        // legs
        {"foot_lift_L", 0, 1, 0, "lift the left foot off the floor"},
        {"foot_lift_R", 0, 1, 0, "lift the right foot off the floor"},
        {"foot_fwd_L", -1, 1, 0, "move the left foot forward (+) or back (-)"},
        {"foot_fwd_R", -1, 1, 0, "move the right foot forward (+) or back (-)"},
        {"foot_side_L", 0, 1, 0, "move the left foot out to the side"},
        {"foot_side_R", 0, 1, 0, "move the right foot out to the side"},
        {"toes_L", -30, 45, 0, "left foot pitch, + lifts the toes (foot tap)"},
        {"toes_R", -30, 45, 0, "right foot pitch, + lifts the toes"},
        // ears and tail
        {"ear_L", -1, 1, 0, "left ear: -1 droops, +1 perks up"},
        {"ear_R", -1, 1, 0, "right ear: -1 droops, +1 perks up"},
        {"tail_wag", 0, 1, 0, "tail wagging strength (wags by itself)"},
        {"tail_lift", -1, 1, 0, "tail up (+) or tucked down (-)"},
        // face
        {"eye_open", 0, 1.4f, 1, "0 closed, 0.5 sleepy half-lids, 1 normal, 1.4 wide with surprise"},
        {"wink_L", 0, 1, 0, "close only the left eye"},
        {"wink_R", 0, 1, 0, "close only the right eye"},
        {"gaze_x", -1, 1, 0, "eyes look to its left (+) or right (-)"},
        {"gaze_y", -1, 1, 0, "eyes look up (+) or down (-)"},
        {"brow_raise", -1, 1, 0, "eyebrows up (+) or pressed down (-)"},
        {"brow_angle", -1, 1, 0, "-1 angry (inner ends down), +1 sad or worried (inner ends up)"},
        {"smile", -1, 1, 0, "mouth corners: +1 big smile, -1 frown or pout"},
        {"mouth_open", 0, 1, 0, "open the mouth (yawn, gasp, laugh)"},
        // held qualities
        {"tremble", 0, 1, 0, "shiver (fear, cold, held-back tears)"},
        {"breath", 0, 2.5f, 1, "breathing depth: 2 for sighs and sleep, 0.5 when tense"},
        {"breath_rate", 0.3f, 3, 1, "breathing speed: 0.5 asleep, 2.5 panting"},
    };
    return defs;
}

int controlByName(const std::string& name) {
    static std::unordered_map<std::string, int> map;
    if (map.empty())
        for (size_t i = 0; i < controlDefs().size(); ++i) map[controlDefs()[i].name] = (int)i;
    auto it = map.find(name);
    return it == map.end() ? -1 : it->second;
}

Controls restControls() {
    Controls c;
    for (auto& d : controlDefs()) c.push_back(d.rest);
    return c;
}

namespace {

struct ControlReader {
    const Controls& c;
    float operator()(const char* name) const {
        int i = controlByName(name);
        return i < 0 ? 0 : c[i];
    }
};

// Cheap smooth noise in -1..1 for the tremble.
float wobble(float t, float seed) {
    return std::sin(t * 37.f + seed) * .6f + std::sin(t * 53.f + seed * 2.3f) * .4f;
}

// World rotation of a child bone: start from the parent's orientation, then swing the
// bone's rest direction onto the wanted direction with the smallest rotation.
Quat swingTo(Quat parentWorld, Vec3 restDir, Vec3 wantedDir) {
    return qnormalize(arc(rotate(parentWorld, restDir), wantedDir) * parentWorld);
}

}  // namespace

Pose solvePose(const Rig& rig, const Controls& values, float time) {
    ControlReader c{values};
    Pose pose = rig.restPose();
    Quat world[BONE_COUNT];  // world rotation of each bone as we go down the chain
    const float H = rig.height;
    const float legLen = rig.legLength();
    const float sit = c("sit");
    const float tremble = c("tremble");

    // --- root: moves and turns the whole character, feet included
    pose[ROOT].t = rig.rest[ROOT] + Vec3(c("move_x") * H, c("hop") * H * .55f, c("move_z") * H);
    pose[ROOT].r = rotY(c("turn"));
    world[ROOT] = pose[ROOT].r;
    auto rootPoint = [&](Vec3 p) { return pose[ROOT].t + rotate(world[ROOT], p - rig.rest[ROOT]); };

    // --- hips: sink for crouch and sit, shift for sway
    float stance = std::fabs(rig.rest[FOOT_L].x - rig.rest[FOOT_R].x) * .5f;
    float hipDrop = c("crouch") * legLen * .45f + sit * (rig.rest[LEG_L].y - rig.rest[FOOT_L].y) * .95f;
    Vec3 hipsLocal = rig.offset(HIPS) + Vec3(c("sway") * stance * .9f, -hipDrop, -sit * legLen * .15f);
    hipsLocal.x += tremble * wobble(time, 1) * H * .004f;
    pose[HIPS].t = hipsLocal;
    pose[HIPS].r = rotY(c("twist") * .3f) * rotX(c("lean_fwd") * .5f - sit * 10) * rotZ(-c("lean_side") * .5f);
    world[HIPS] = world[ROOT] * pose[HIPS].r;
    Vec3 hipsWorld = rootPoint(rig.rest[ROOT] + hipsLocal);

    // --- spine and chest share the rest of the bend
    float sq = c("squash");
    float bend = c("lean_fwd") * .25f + c("spine_bend") * .5f;
    pose[SPINE].r = rotY(c("twist") * .35f) * rotX(bend) * rotZ(-c("lean_side") * .25f);
    pose[SPINE].s = Vec3(1 + sq * .5f + c("belly") * .12f, 1 - sq, 1 + sq * .5f + c("belly") * .22f);
    pose[CHEST].r = rotY(c("twist") * .35f) * rotX(bend) * rotZ(-c("lean_side") * .25f);
    pose[CHEST].s = Vec3(1 / (1 + c("belly") * .12f), 1, 1 / (1 + c("belly") * .22f));  // keep the puff in the tummy
    world[SPINE] = world[HIPS] * pose[SPINE].r;
    world[CHEST] = world[SPINE] * pose[CHEST].r;

    // --- neck and head
    Quat headRot = rotY(c("head_turn") + tremble * wobble(time, 4) * 1.5f) * rotX(c("head_nod")) * rotZ(-c("head_tilt"));
    pose[NECK].r = slerp(Quat{}, headRot, .35f);
    pose[HEAD].r = slerp(Quat{}, headRot, .65f);
    world[NECK] = world[CHEST] * pose[NECK].r;
    world[HEAD] = world[NECK] * pose[HEAD].r;

    // --- arms: aim the upper arm, then fold the forearm forward and inward
    const Vec3 headCentre = lerp(rig.rest[HEAD], rig.tip[HEAD], .5f);
    const float headRadius = length(rig.tip[HEAD] - rig.rest[HEAD]) * .5f;
    const float armRadius = H * .035f;
    for (int side = 0; side < 2; ++side) {
        int arm = side ? ARM_R : ARM_L, fore = side ? FOREARM_R : FOREARM_L, hand = side ? HAND_R : HAND_L;
        float sx = side ? -1.f : 1.f;
        float raise = rad(c(side ? "arm_raise_R" : "arm_raise_L") + tremble * wobble(time, 7 + side) * 2);
        float fwd = rad(c(side ? "arm_fwd_R" : "arm_fwd_L"));
        float elbow = rad(c(side ? "elbow_R" : "elbow_L"));
        float l1 = length(rig.rest[fore] - rig.rest[arm]), l2 = length(rig.tip[hand] - rig.rest[fore]);
        Vec3 upper, lower;
        // A plush head is huge. If the arm would poke into it, lower the arm until it clears.
        for (int tries = 0; tries < 24; ++tries) {
            upper = Vec3(sx * std::sin(raise) * std::cos(fwd), -std::cos(raise) * std::cos(fwd), std::sin(fwd));
            Vec3 fold = Vec3(-sx * .6f, .4f, .8f);         // where a bent elbow sends the forearm
            fold = fold - upper * dot(fold, upper);        // keep only the part square to the arm
            if (length(fold) < .05f) fold = Vec3(0, 1, 0) - upper * upper.y;
            fold = normalize(fold);
            lower = upper * std::cos(elbow) + fold * std::sin(elbow);
            Vec3 elbowPos = rig.rest[arm] + upper * l1, handPos = elbowPos + lower * l2;
            float clear = headRadius + armRadius;
            bool hit = length(elbowPos - headCentre) < clear || length(lerp(elbowPos, handPos, .5f) - headCentre) < clear ||
                       length(handPos - headCentre) < clear * .92f;
            if (!hit || raise < rad(40)) break;
            raise -= rad(5);
        }
        Vec3 restUpper = normalize(rig.rest[fore] - rig.rest[arm]);
        Vec3 restLower = normalize(rig.rest[hand] - rig.rest[fore]);
        world[arm] = swingTo(world[CHEST], restUpper, rotate(world[CHEST], upper));
        world[fore] = swingTo(world[arm], restLower, rotate(world[CHEST], lower));
        world[hand] = world[fore];
        pose[arm].r = conj(world[CHEST]) * world[arm];
        pose[fore].r = conj(world[arm]) * world[fore];
    }

    // --- legs: two-bone IK keeps each foot where the controls put it
    for (int side = 0; side < 2; ++side) {
        int leg = side ? LEG_R : LEG_L, shin = side ? SHIN_R : SHIN_L, foot = side ? FOOT_R : FOOT_L;
        float sx = side ? -1.f : 1.f;
        float l1 = length(rig.rest[shin] - rig.rest[leg]), l2 = length(rig.rest[foot] - rig.rest[shin]);
        Vec3 ankleLocal = rig.rest[foot] +
            Vec3(sx * (c(side ? "foot_side_R" : "foot_side_L") * legLen * .8f + sit * legLen * .25f),
                 c(side ? "foot_lift_R" : "foot_lift_L") * legLen * .8f + sit * H * .01f,
                 c(side ? "foot_fwd_R" : "foot_fwd_L") * legLen * .8f + sit * legLen * .95f);
        Vec3 ankle = rootPoint(ankleLocal);
        Vec3 hip = hipsWorld + rotate(world[HIPS], rig.rest[leg] - rig.rest[HIPS]);
        Vec3 toAnkle = ankle - hip;
        float reach = (l1 + l2) * .999f, d = length(toAnkle);
        if (d > reach) { ankle = hip + toAnkle * (reach / d); d = reach; }  // hips too far: the foot follows
        d = std::max(d, std::fabs(l1 - l2) + 1e-4f);
        Vec3 axis = normalize(ankle - hip);
        Vec3 forward = rotate(world[ROOT], Vec3(sx * .25f, 0, 1));          // knees point forward, a little out
        Vec3 bendDir = forward - axis * dot(forward, axis);
        bendDir = length(bendDir) < 1e-3f ? rotate(world[ROOT], Vec3(0, 0, 1)) : normalize(bendDir);
        float along = (l1 * l1 - l2 * l2 + d * d) / (2 * d);
        float out = std::sqrt(std::max(0.f, l1 * l1 - along * along));
        Vec3 knee = hip + axis * along + bendDir * out;
        Vec3 restThigh = normalize(rig.rest[shin] - rig.rest[leg]);
        Vec3 restShin = normalize(rig.rest[foot] - rig.rest[shin]);
        world[leg] = swingTo(world[HIPS], restThigh, knee - hip);
        world[shin] = swingTo(world[leg], restShin, ankle - knee);
        world[foot] = world[ROOT] * rotX(-c(side ? "toes_R" : "toes_L") - sit * 55);
        pose[leg].r = conj(world[HIPS]) * world[leg];
        pose[shin].r = conj(world[leg]) * world[shin];
        pose[foot].r = conj(world[shin]) * world[foot];
    }

    // --- ears and tail
    for (int side = 0; side < 2; ++side) {
        float v = c(side ? "ear_R" : "ear_L"), sx = side ? -1.f : 1.f;
        float roll = v < 0 ? v * 55 : v * 14;        // droop swings outward and down, perk pulls in
        Quat r = rotZ(sx * roll) * rotX(v < 0 ? v * 20 : -v * 8);
        pose[side ? EAR_R : EAR_L].r = r;
        pose[side ? EAR_R2 : EAR_L2].r = slerp(Quat{}, r, .6f);
    }
    pose[TAIL].r = rotY(c("tail_wag") * std::sin(time * 2 * PI * 3.2f) * 38) * rotX(c("tail_lift") * 35);

    // --- face. Eyes are dots that squash to blink, brows tilt, the mouth bends at its corners.
    float eyeR = rig.faceSize;
    float open = c("eye_open");
    for (int side = 0; side < 2; ++side) {
        int eye = side ? EYE_R : EYE_L, brow = side ? BROW_R : BROW_L, corner = side ? MOUTH_R : MOUTH_L;
        float sx = side ? -1.f : 1.f;
        float lid = clampf(open * (1 - c(side ? "wink_R" : "wink_L")), 0.06f, 1.4f);
        pose[eye].s = Vec3(1 + (1 - std::min(lid, 1.f)) * .12f, lid, 1);
        pose[eye].t += Vec3(c("gaze_x") * eyeR * .3f, c("gaze_y") * eyeR * .25f, 0);
        pose[brow].t += Vec3(0, c("brow_raise") * eyeR * .55f + (std::min(lid, 1.f) - 1) * eyeR * .35f, 0);
        pose[brow].r = rotZ(-sx * c("brow_angle") * 24);
        float smile = c("smile");
        pose[corner].t += Vec3(sx * smile * eyeR * (smile > 0 ? .25f : -.1f), smile * eyeR * .55f, 0);
    }
    pose[MOUTH_LOW].t += Vec3(0, -c("mouth_open") * eyeR * 1.3f - std::max(0.f, c("smile")) * eyeR * .12f, 0);
    return pose;
}

}  // namespace px
