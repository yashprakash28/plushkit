// Motion: clips, the script format the "director" engine understands, and the player that
// blends clips and keeps the character alive (breathing, blinking, floppy ears).
#pragma once
#include <functional>
#include <random>
#include <string>
#include <vector>
#include "json.hpp"
#include "rig.h"

namespace px {

using json = nlohmann::json;

// A baked animation for the standard skeleton: one pose per frame.
struct Clip {
    std::string name, engine, prompt;  // engine: director | blender | motion-model | built-in
    float fps = 30;
    bool loop = false;
    float loopStart = 0;               // a looping clip plays from 0 once, then repeats loopStart..end
    std::string idle = "neutral";      // which idle to settle into afterwards
    std::vector<Pose> frames;
    std::vector<float> breath, breathRate;  // per frame, optional
    json script;                       // what produced it: a motion script, or the plan of a Blender motion
    float duration() const { return frames.empty() ? 0 : (float)(frames.size() - 1) / fps; }
    Pose sample(float t) const;
    float sampleBreath(float t, float* rate) const;
};

// ---- motion scripts (director.cpp) ----------------------------------------------------
// A script is a list of key poses on the control rig:
//   {"title":"...", "idle":"sulky", "loop":false,
//    "hold": {"spine_bend": 20},
//    "keys": [{"t":0}, {"t":0.6, "ease":"snap", "head_turn":40}, ...]}
// Each key is a full pose: controls it does not name take their "hold" value, or rest.
struct ScriptCheck {
    json clean;                         // normalised script
    std::vector<std::string> problems;  // empty = usable
    std::vector<std::string> notes;     // things that were fixed silently (clamped values ...)
};
ScriptCheck validateScript(const json& script);
Clip bakeScript(const Rig& rig, const json& cleanScript);
std::string controlReference();  // the control table as text, for LLM prompts
extern const char* const IDLE_NAMES[];
extern const int IDLE_COUNT;

// ---- player (player.cpp) --------------------------------------------------------------
class Player {
public:
    explicit Player(unsigned seed = 1) : rng_(seed) {}
    void setRig(const Rig* rig) { rig_ = rig; }
    void setIdle(const Clip* idle) { idle_ = idle; if (!current_) { current_ = idle; time_ = 0; } }
    void play(const Clip* clip, float fade = .35f);  // one-shot clips fall back to idle when done
    void stop();                                     // back to idle
    Pose update(float dt);
    const Clip* current() const { return current_; }
    float time() const { return time_; }
    bool finished() const { return current_ == idle_; }
    std::function<const Clip*(const std::string&)> idleFor;  // optional: picks the idle that suits a finished clip
    bool alive = true;                               // breathing, blinking and springs on or off
    bool paused = false;
    void seek(float t) { time_ = t; }

private:
    Pose sampleCurrent();
    void aliveLayer(Pose& pose, float dt);
    const Rig* rig_ = nullptr;
    const Clip* current_ = nullptr;
    const Clip* idle_ = nullptr;
    float time_ = 0;
    Pose from_;            // pose we are fading from
    float fade_ = 0, fadeLen_ = 0;
    bool hasFrom_ = false;
    Pose last_;
    bool hasLast_ = false;
    // alive layer state
    std::mt19937 rng_;
    float clock_ = 0, breathPhase_ = 0, nextBlink_ = 2, blink_ = -1;
    struct Spring { Vec3 pos, vel; bool init = false; Vec3 lastBase, lastVel; };
    Spring ear_[2], tail_;
};

// The clip as it looks on screen: breathing, blinking and the wobble of ears and tail are
// worked into the frames, and a looping clip is closed so it repeats without a jump.
// Used for export, where no player runs.
Clip bakeAlive(const Rig& rig, const Clip& clip, unsigned seed = 7);
// The clips to put in a file for one motion: bakeAlive(), and a motion that repeats from
// part-way in becomes two, "<name>_intro" and "<name>_loop".
std::vector<Clip> exportClips(const Rig& rig, const Clip& clip);

}  // namespace px
