// Plays clips with crossfades and adds the "alive" layer on top of whatever is playing:
// breathing, blinking, a little head drift, and ears and tail that trail behind the body.
#include <cmath>
#include "motion.h"

namespace px {

void Player::play(const Clip* clip, float fade) {
    if (!clip) return;
    if (hasLast_) { from_ = last_; hasFrom_ = true; fade_ = 0; fadeLen_ = fade; }
    current_ = clip;
    time_ = 0;
}

void Player::stop() {
    if (idle_ && current_ != idle_) play(idle_, .5f);
}

Pose Player::sampleCurrent() {
    if (!current_) return rig_ ? rig_->restPose() : Pose{};
    float d = current_->duration();
    float t = time_;
    if (current_->loop && d > 0) t = std::fmod(time_, d);
    return current_->sample(t);
}

Pose Player::update(float dt) {
    if (!rig_) return Pose{};
    dt = clampf(dt, 0, .1f);
    if (!paused) time_ += dt;
    // a finished one-shot hands over to the idle that suits it
    if (current_ && !current_->loop && time_ >= current_->duration() && !paused) {
        const Clip* next = idleFor ? idleFor(current_->idle) : nullptr;
        if (!next) next = idle_;
        if (next && next != current_) { if (next != idle_) idle_ = next; play(next, .6f); }
    }
    Pose pose = sampleCurrent();
    if (hasFrom_) {
        if (!paused) fade_ += dt;
        if (fade_ >= fadeLen_) hasFrom_ = false;
        else {
            float w = smooth(fade_ / fadeLen_);
            for (int b = 0; b < BONE_COUNT; ++b) pose[b] = blend(from_[b], pose[b], w);
        }
    }
    last_ = pose;
    hasLast_ = true;
    if (alive && !paused) aliveLayer(pose, dt);
    return pose;
}

void Player::aliveLayer(Pose& pose, float dt) {
    clock_ += dt;
    float rate = 1, depth = 1;
    if (current_) {
        float d = current_->duration();
        depth = current_->sampleBreath(current_->loop && d > 0 ? std::fmod(time_, d) : time_, &rate);
    }
    // breathing: the chest swells and lifts a touch
    breathPhase_ += dt * rate * 2 * PI * .30f;
    float b = std::sin(breathPhase_) * depth;
    pose[CHEST].s = pose[CHEST].s * Vec3(1 + .018f * b, 1 + .012f * b, 1 + .03f * b);
    pose[CHEST].t.y += .004f * b * rig_->height;
    pose[SPINE].s = pose[SPINE].s * Vec3(1 + .008f * b, 1, 1 + .014f * b);
    pose[HEAD].t.y += .0015f * b * rig_->height;

    // a slow drift so the head is never perfectly still
    float dx = std::sin(clock_ * .53f) * .9f + std::sin(clock_ * 1.31f + 2) * .4f;
    float dy = std::sin(clock_ * .41f + 1) * 1.1f + std::sin(clock_ * 1.07f + 4) * .4f;
    pose[HEAD].r = pose[HEAD].r * rotX(dx) * rotY(dy);

    // blinking, unless the eyes are already nearly shut
    if (blink_ < 0) {
        nextBlink_ -= dt;
        if (nextBlink_ <= 0) { blink_ = 0; nextBlink_ = std::uniform_real_distribution<float>(1.8f, 5.5f)(rng_); }
    } else {
        blink_ += dt / .17f;
        if (blink_ >= 1) blink_ = -1;
    }
    if (blink_ >= 0) {
        float closed = std::sin(blink_ * PI);
        for (int eye : {EYE_L, EYE_R})
            if (pose[eye].s.y > .3f) pose[eye].s.y = lerpf(pose[eye].s.y, .06f, closed);
    }

    // ears and tail trail behind: a damped spring driven by how hard their base accelerates
    if (dt <= 1e-5f) return;
    Mat4 world[BONE_COUNT];
    rig_->worldMatrices(pose, world);
    auto trail = [&](Spring& s, int bone, float lengthHint, float stiffness, float gain) {
        Vec3 base(world[bone].at(0, 3), world[bone].at(1, 3), world[bone].at(2, 3));
        if (!s.init) { s.init = true; s.lastBase = base; s.lastVel = {}; s.pos = {}; s.vel = {}; }
        Vec3 vel = (base - s.lastBase) / dt;
        Vec3 acc = (vel - s.lastVel) / dt;
        float al = length(acc);
        if (al > 60) acc = acc * (60 / al);  // a cut between clips must not fling the ears
        s.lastBase = base; s.lastVel = vel;
        const int sub = 4;
        for (int i = 0; i < sub; ++i) {
            float h = dt / sub;
            Vec3 force = s.pos * -stiffness - s.vel * (2 * std::sqrt(stiffness) * .32f) - acc;
            s.vel += force * h;
            s.pos += s.vel * h;
        }
        // express the lag as a small rotation of the bone, in the parent's frame
        const Mat4& parent = world[BONE_PARENT[bone]];
        Vec3 local(parent.at(0, 0) * s.pos.x + parent.at(1, 0) * s.pos.y + parent.at(2, 0) * s.pos.z,
                   parent.at(0, 1) * s.pos.x + parent.at(1, 1) * s.pos.y + parent.at(2, 1) * s.pos.z,
                   parent.at(0, 2) * s.pos.x + parent.at(1, 2) * s.pos.y + parent.at(2, 2) * s.pos.z);
        Vec3 dir = normalize(rig_->boneEnd(bone) - rig_->rest[bone]);
        Vec3 side = local - dir * dot(local, dir);
        float angle = clampf(length(side) / std::max(lengthHint, .1f) * gain, 0, .65f);
        if (angle < 1e-4f) return;
        pose[bone].r = axisAngle(cross(dir, side), angle) * pose[bone].r;
    };
    float earLen = length(rig_->tip[EAR_L2] - rig_->rest[EAR_L]);
    trail(ear_[0], EAR_L, earLen, 140, 1.1f);
    trail(ear_[1], EAR_R, earLen, 140, 1.1f);
    trail(tail_, TAIL, length(rig_->tip[TAIL] - rig_->rest[TAIL]), 110, 1.0f);
    // the second ear segment bends a bit further, which reads as soft
    pose[EAR_L2].r = slerp(Quat{}, conj(last_[EAR_L].r) * pose[EAR_L].r, .8f) * pose[EAR_L2].r;
    pose[EAR_R2].r = slerp(Quat{}, conj(last_[EAR_R].r) * pose[EAR_R].r, .8f) * pose[EAR_R2].r;
}

}  // namespace px
