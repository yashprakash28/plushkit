// BVH -> plush. Text-to-motion and video-to-motion models speak "human skeleton". This turns
// such a motion into a clip for the plush skeleton.
//
// It works from joint positions, not joint angles: for each limb it takes the direction the
// human limb points in and aims the plush limb the same way. That copes with any rest pose
// (T-pose or A-pose) and any bone naming, at the price of losing twist along a limb, which a
// stubby plush limb does not show anyway.
#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>
#include "studio.h"

namespace px {

namespace {

struct Joint {
    std::string name, lower;
    int parent = -1;
    Vec3 offset, end;
    bool hasEnd = false;
    std::vector<std::string> channels;
    std::vector<int> children;
};

struct Bvh {
    std::vector<Joint> joints;
    std::vector<std::vector<float>> frames;
    float frameTime = 1.f / 30;
    int channelCount = 0;
};

bool parseBvh(const std::string& text, Bvh& bvh, std::string* err) {
    std::istringstream in(text);
    std::string tok;
    std::vector<int> stack;
    int current = -1;
    bool endSite = false;
    while (in >> tok) {
        if (tok == "ROOT" || tok == "JOINT") {
            Joint j;
            in >> j.name;
            j.lower = j.name;
            for (char& c : j.lower) c = (char)std::tolower((unsigned char)c);
            j.parent = stack.empty() ? -1 : stack.back();
            bvh.joints.push_back(j);
            current = (int)bvh.joints.size() - 1;
            if (j.parent >= 0) bvh.joints[j.parent].children.push_back(current);
        } else if (tok == "End") {
            in >> tok;  // Site
            endSite = true;
        } else if (tok == "{") {
            if (!endSite) stack.push_back(current);
        } else if (tok == "}") {
            if (endSite) endSite = false;
            else if (!stack.empty()) stack.pop_back();
        } else if (tok == "OFFSET") {
            Vec3 o;
            in >> o.x >> o.y >> o.z;
            if (stack.empty()) continue;
            if (endSite) { bvh.joints[stack.back()].end = o; bvh.joints[stack.back()].hasEnd = true; }
            else bvh.joints[stack.back()].offset = o;
        } else if (tok == "CHANNELS") {
            int n = 0;
            in >> n;
            for (int i = 0; i < n; ++i) { in >> tok; if (!stack.empty()) bvh.joints[stack.back()].channels.push_back(tok); }
            bvh.channelCount += n;
        } else if (tok == "MOTION") {
            int count = 0;
            in >> tok >> count;          // Frames: N
            in >> tok >> tok >> bvh.frameTime;  // Frame Time: dt
            if (count <= 0 || count > 20000 || bvh.channelCount <= 0) { if (err) *err = "the BVH has no frames"; return false; }
            for (int f = 0; f < count; ++f) {
                std::vector<float> row(bvh.channelCount);
                for (float& v : row)
                    if (!(in >> v)) { if (f == 0) { if (err) *err = "the BVH motion data is cut short"; return false; } return true; }
                bvh.frames.push_back(std::move(row));
            }
            return true;
        }
    }
    if (err) *err = "this is not BVH data (no MOTION section)";
    return false;
}

void solveFrame(const Bvh& bvh, const std::vector<float>& row, std::vector<Vec3>& pos, std::vector<Quat>& rot) {
    size_t at = 0;
    for (size_t j = 0; j < bvh.joints.size(); ++j) {
        const Joint& jt = bvh.joints[j];
        Vec3 t = jt.offset;
        Quat r;
        for (auto& ch : jt.channels) {
            float v = at < row.size() ? row[at++] : 0;
            if (ch == "Xposition") t.x = v;
            else if (ch == "Yposition") t.y = v;
            else if (ch == "Zposition") t.z = v;
            else if (ch == "Xrotation") r = r * rotX(v);
            else if (ch == "Yrotation") r = r * rotY(v);
            else if (ch == "Zrotation") r = r * rotZ(v);
        }
        if (jt.parent < 0) { pos[j] = t; rot[j] = r; }
        else { pos[j] = pos[jt.parent] + rotate(rot[jt.parent], t); rot[j] = qnormalize(rot[jt.parent] * r); }
    }
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// -1 none, 0 left, 1 right
int sideOf(const Joint& j) {
    const std::string& s = j.lower;
    if (has(s, "left") || s.rfind("l_", 0) == 0 || has(s, "_l") || has(s, ".l")) return 0;
    if (has(s, "right") || s.rfind("r_", 0) == 0 || has(s, "_r") || has(s, ".r")) return 1;
    // "lShldr", "rThigh": a lone l or r followed by a capital in the original name
    if (j.name.size() > 1 && std::isupper((unsigned char)j.name[1])) {
        if (j.name[0] == 'l') return 0;
        if (j.name[0] == 'r') return 1;
    }
    return -1;
}

int findSided(const Bvh& bvh, int side, std::initializer_list<const char*> words, std::initializer_list<const char*> notWords = {}) {
    for (const char* w : words)
        for (size_t j = 0; j < bvh.joints.size(); ++j) {
            const Joint& jt = bvh.joints[j];
            if (sideOf(jt) != side || !has(jt.lower, w)) continue;
            bool blocked = false;
            for (const char* n : notWords) blocked |= has(jt.lower, n);
            if (!blocked) return (int)j;
        }
    return -1;
}

int firstChild(const Bvh& bvh, int j) { return j >= 0 && !bvh.joints[j].children.empty() ? bvh.joints[j].children[0] : -1; }

Quat frameFrom(Vec3 left, Vec3 up) {
    // rotation that takes the rest axes (X = left, Y = up) onto these two directions
    up = normalize(up);
    left = normalize(left - up * dot(left, up));
    Quat a = arc({0, 1, 0}, up);
    Vec3 x = rotate(a, {1, 0, 0});
    float angle = std::atan2(dot(cross(x, left), up), dot(x, left));
    return qnormalize(axisAngle(up, angle) * a);
}

}  // namespace

bool retargetBvh(const std::string& text, const Rig& rig, Clip& out, std::string* err) {
    Bvh bvh;
    if (!parseBvh(text, bvh, err)) return false;
    auto fail = [&](const std::string& what) { if (err) *err = what; return false; };

    // ---- find the human joints we need
    int hips = -1, head = -1, neck = -1, chest = -1;
    for (size_t j = 0; j < bvh.joints.size(); ++j) {
        const Joint& jt = bvh.joints[j];
        if (sideOf(jt) >= 0) continue;
        if ((has(jt.lower, "hip") || has(jt.lower, "pelvis")) && hips < 0) hips = (int)j;
        if (has(jt.lower, "head") && head < 0) head = (int)j;
        if (has(jt.lower, "neck") && neck < 0) neck = (int)j;
        if (has(jt.lower, "spine") || has(jt.lower, "chest")) chest = (int)j;  // the last one is the upper chest
    }
    if (hips < 0) hips = 0;
    int arm[2], fore[2], hand[2], thigh[2], shin[2], foot[2];
    for (int s = 0; s < 2; ++s) {
        arm[s] = findSided(bvh, s, {"upperarm", "uparm", "arm", "shldr", "shoulder"}, {"fore", "lower", "low", "collar"});
        // Mixamo-style files have both "Shoulder" (the collar bone) and "Arm": the search order above prefers "Arm"
        fore[s] = findSided(bvh, s, {"forearm", "lowerarm", "lowarm", "elbow"});
        hand[s] = findSided(bvh, s, {"hand", "wrist"}, {"thumb", "index", "middle", "ring", "pinky"});
        thigh[s] = findSided(bvh, s, {"upleg", "upperleg", "thigh", "hip"});
        shin[s] = findSided(bvh, s, {"lowerleg", "lowleg", "shin", "calf", "knee", "leg"}, {"up", "upper"});
        foot[s] = findSided(bvh, s, {"foot", "ankle"});
        if (fore[s] < 0) fore[s] = firstChild(bvh, arm[s]);
        if (hand[s] < 0) hand[s] = firstChild(bvh, fore[s]);
        if (shin[s] < 0) shin[s] = firstChild(bvh, thigh[s]);
        if (foot[s] < 0) foot[s] = firstChild(bvh, shin[s]);
        if (arm[s] < 0 || fore[s] < 0 || hand[s] < 0 || thigh[s] < 0 || shin[s] < 0 || foot[s] < 0)
            return fail("the motion's skeleton is not recognised as a human: could not find the arm and leg joints by name");
    }
    if (chest < 0) chest = bvh.joints[arm[0]].parent >= 0 ? bvh.joints[arm[0]].parent : hips;
    if (neck < 0) neck = chest;
    if (head < 0) head = neck;

    const size_t n = bvh.joints.size();
    std::vector<Vec3> pos(n);
    std::vector<Quat> rot(n);
    // scale and facing from the first frame
    solveFrame(bvh, bvh.frames[0], pos, rot);
    float srcLeg = length(pos[thigh[0]] - pos[shin[0]]) + length(pos[shin[0]] - pos[foot[0]]);
    if (srcLeg < 1e-6f) return fail("the motion's skeleton has no size");
    float floorY = std::min(pos[foot[0]].y, pos[foot[1]].y);
    float scale = rig.legLength() / srcLeg;
    Vec3 across = pos[thigh[0]] - pos[thigh[1]];
    Quat unturn = rotY(-deg(std::atan2(-across.z, across.x)));  // makes the first frame face +Z
    Vec3 start = pos[hips];
    float srcHipHeight = std::max(1e-4f, pos[hips].y - floorY);
    float targetHipHeight = rig.rest[HIPS].y - rig.rest[FOOT_L].y;

    out = Clip{};
    out.fps = 30;
    const float lengthSeconds = bvh.frameTime * (float)(bvh.frames.size() - 1);
    const int frames = std::max(2, (int)(lengthSeconds * 30) + 1);
    for (int f = 0; f < frames; ++f) {
        float srcF = std::min((float)(bvh.frames.size() - 1), (float)f / 30.f / std::max(bvh.frameTime, 1e-4f));
        solveFrame(bvh, bvh.frames[(size_t)std::lround(srcF)], pos, rot);
        auto P = [&](int j) { return rotate(unturn, pos[j] - start); };

        Pose pose = rig.restPose();
        Quat world[BONE_COUNT];
        world[ROOT] = Quat{};
        // trunk
        Vec3 hipsLeft = P(thigh[0]) - P(thigh[1]), hipsUp = P(chest) - P(hips);
        world[HIPS] = frameFrom(hipsLeft, hipsUp);
        Vec3 chestLeft = P(arm[0]) - P(arm[1]), chestUp = P(neck) - P(chest);
        if (length(chestUp) < 1e-5f) chestUp = hipsUp;
        world[CHEST] = frameFrom(chestLeft, chestUp);
        world[SPINE] = slerp(world[HIPS], world[CHEST], .5f);
        // head: what the human head does relative to the chest, replayed on the plush chest
        Quat headRel = qnormalize(conj(rot[chest]) * rot[head]);
        world[HEAD] = qnormalize(world[CHEST] * headRel);
        world[NECK] = slerp(world[CHEST], world[HEAD], .4f);
        pose[HIPS].r = world[HIPS];
        pose[SPINE].r = conj(world[HIPS]) * world[SPINE];
        pose[CHEST].r = conj(world[SPINE]) * world[CHEST];
        pose[NECK].r = conj(world[CHEST]) * world[NECK];
        pose[HEAD].r = conj(world[NECK]) * world[HEAD];
        // hips travel: sideways and forward scaled by leg length, height relative to standing
        Vec3 travel = P(hips);
        float heightRatio = (pos[hips].y - floorY) / srcHipHeight;
        pose[HIPS].t = rig.offset(HIPS) + Vec3(travel.x * scale, (heightRatio - 1) * targetHipHeight, travel.z * scale);
        // limbs: aim each plush limb where the human limb points
        auto aim = [&](int bone, int parent, int child, Vec3 dir) {
            Vec3 restDir = normalize(rig.rest[child] - rig.rest[bone]);
            world[bone] = qnormalize(arc(rotate(world[parent], restDir), dir) * world[parent]);
            pose[bone].r = conj(world[parent]) * world[bone];
        };
        for (int s = 0; s < 2; ++s) {
            int A = s ? ARM_R : ARM_L, F = s ? FOREARM_R : FOREARM_L, H = s ? HAND_R : HAND_L;
            int L = s ? LEG_R : LEG_L, S = s ? SHIN_R : SHIN_L, T = s ? FOOT_R : FOOT_L;
            // A human arm hangs straight down. A chubby plush has a tummy in the way, so keep
            // the upper arm at least a little way out from the body.
            Vec3 upper = normalize(P(fore[s]) - P(arm[s]));
            Vec3 out3 = rotate(world[CHEST], Vec3(s ? -1.f : 1.f, 0, 0));
            float outward = dot(upper, out3);
            if (outward < .42f) upper = normalize(upper + out3 * (.42f - outward));
            aim(A, CHEST, F, upper);
            aim(F, A, H, P(hand[s]) - P(fore[s]));
            aim(L, HIPS, S, P(shin[s]) - P(thigh[s]));
            aim(S, L, T, P(foot[s]) - P(shin[s]));
            // keep the feet flat and pointing where the body faces
            Vec3 fwd = rotate(world[HIPS], {0, 0, 1});
            world[T] = rotY(deg(std::atan2(fwd.x, fwd.z)));
            pose[T].r = conj(world[S]) * world[T];
        }
        // do not let a foot sink through the floor
        Mat4 m[BONE_COUNT];
        rig.worldMatrices(pose, m);
        float lowest = std::min(m[FOOT_L].at(1, 3), m[FOOT_R].at(1, 3));
        if (lowest < rig.rest[FOOT_L].y) pose[HIPS].t.y += rig.rest[FOOT_L].y - lowest;
        out.frames.push_back(pose);
    }
    return true;
}

}  // namespace px
