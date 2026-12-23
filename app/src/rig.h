// The one standard plush skeleton, and the "control rig" that turns a small set of
// named controls (head_nod, arm_raise_L, smile, ...) into bone transforms.
//
// Every character in the library is skinned to this skeleton, and every motion engine
// produces animation for it. That is what lets any motion play on any model.
#pragma once
#include <array>
#include <string>
#include <vector>
#include "mathx.h"

namespace px {

enum Bone : int {
    ROOT, HIPS, SPINE, CHEST, NECK, HEAD,
    EAR_L, EAR_L2, EAR_R, EAR_R2,
    ARM_L, FOREARM_L, HAND_L, ARM_R, FOREARM_R, HAND_R,
    LEG_L, SHIN_L, FOOT_L, LEG_R, SHIN_R, FOOT_R,
    TAIL,
    EYE_L, EYE_R, BROW_L, BROW_R, MOUTH_L, MOUTH_R, MOUTH_LOW,
    BONE_COUNT
};
extern const char* const BONE_NAME[BONE_COUNT];
extern const int BONE_PARENT[BONE_COUNT];
int boneByName(const std::string& name);  // -1 when unknown

using Pose = std::array<TRS, BONE_COUNT>;   // local transform of every bone
using Skin = std::array<Mat4, BONE_COUNT>;  // matrices for the vertex shader

// Rest pose. All rest rotations are identity, so a bone is fully described by where its
// joint sits. `tip` is the far end of bones that have no child (hand, foot, ear, tail, head).
struct Rig {
    Vec3 rest[BONE_COUNT];
    Vec3 tip[BONE_COUNT];
    float height = 1;     // floor to top of head
    float faceSize = .1f; // eye radius scale, set when the face is added

    Vec3 offset(int b) const { return BONE_PARENT[b] < 0 ? rest[b] : rest[b] - rest[BONE_PARENT[b]]; }
    Pose restPose() const;
    float legLength() const { return length(rest[SHIN_L] - rest[LEG_L]) + length(rest[FOOT_L] - rest[SHIN_L]); }
    // Far end of a bone: its child joint, or the stored tip.
    Vec3 boneEnd(int b) const;
    void worldMatrices(const Pose& pose, Mat4* world) const;
    void skinMatrices(const Pose& pose, Skin& out) const;
};

// ---- controls -------------------------------------------------------------------------
struct ControlDef {
    const char* name;
    float lo, hi, rest;
    const char* help;
};
extern const std::vector<ControlDef>& controlDefs();
int controlByName(const std::string& name);  // -1 when unknown
using Controls = std::vector<float>;         // one value per controlDefs() entry
Controls restControls();

// Turns control values into a pose. `time` drives the built-in oscillators (tail wag, tremble).
Pose solvePose(const Rig& rig, const Controls& c, float time);

}  // namespace px
