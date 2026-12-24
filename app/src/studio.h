// The studio's working parts, without any user interface: the character library, the built-in
// idles, the pipeline that creates a character, and the motion engine.
// Everything here may run on a worker thread. Nothing here touches OpenGL.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "character.h"
#include "fit.h"
#include "motion.h"
#include "providers.h"

namespace px {

// ---- library ----------------------------------------------------------------------------
struct LibraryItem {
    std::string id, name, prompt, source, created;
    size_t triangles = 0;
    json fitNotes = json::array();
    std::unique_ptr<Character> character;  // loaded on first use
    unsigned thumbnail = 0;                // GPU texture, owned by the UI
    bool thumbnailTried = false;
};

class Library {
public:
    void open(const std::string& root);    // root holds the "library" folder
    std::vector<std::unique_ptr<LibraryItem>> items;
    LibraryItem* find(const std::string& id);
    std::string folder(const std::string& id) const { return dir_ + "/" + id; }
    // Loads the model from disk if it is not in memory yet.
    Character* load(LibraryItem& item, std::string* err);
    // Saves a finished character as a new library entry and returns it.
    LibraryItem* add(std::unique_ptr<Character> ch, const json& fitNotes, const std::string& conceptImage, std::string* err);
    bool remove(const std::string& id);

private:
    std::string dir_;
};

// ---- built-in motions -------------------------------------------------------------------
// The looping idles a character falls back to (assets/motions/builtin.json).
struct BankMotion {
    std::string name, kind;  // kind: idle
    json script;             // already validated
};

class MotionBank {
public:
    bool load(const std::string& file, std::string* err);
    std::vector<BankMotion> motions;
    const BankMotion* find(const std::string& name) const;
};

// ---- creating a character -----------------------------------------------------------------
struct CreateRequest {
    std::string name, prompt;
    std::string species;      // non-empty = use the built-in generator
    std::string meshFile;     // non-empty = rig this GLB file
    Picture picture;          // optional concept picture to build the 3D model from
    bool makeConcept = true;  // ask the image model for a concept picture first, when one is set
    FitOptions fit;
};

struct CreateResult {
    bool ok = false;
    std::string error;
    std::unique_ptr<Character> character;
    std::vector<std::string> notes;
    std::string conceptImage;  // PNG or JPEG bytes, when there is one
    std::string rawGlb;        // the unrigged mesh as it came from the 3D service
};

using Step = std::function<void(float fraction, const std::string& status)>;
CreateResult createCharacter(const Config& cfg, const CreateRequest& req, const Step& step, const std::atomic<bool>* cancel);
// Runs only the rigging again on a mesh we already have (after "flip" or "turn").
CreateResult rigMesh(const std::string& glbBytesOrPath, bool isPath, const std::string& name, const std::string& prompt,
                     const std::string& source, const FitOptions& fit, const Step& step);

// ---- the motion engine (engines.cpp) -------------------------------------------------------
// A language model drives Blender. Every result is a clip for the standard skeleton, so it plays
// on any character, plus the plan it was made from, so it can be changed afterwards.
struct MotionRequest {
    std::string prompt;
    std::vector<Picture> videoFrames;  // optional: frames of a reference video, in order
    float videoSeconds = 0;
};

struct MotionResult {
    bool ok = false;
    std::string error, engine;
    Clip clip;                     // frames as Blender baked them, with the face added
    json plan;                     // the plan behind the clip (motion_session.h)
    std::string summary;           // one sentence from the language model
    std::string note;              // something the model could not do, to tell the user
    bool unchanged = false;        // a change that changed nothing: there is no new clip
    std::vector<std::pair<std::string, std::string>> changes;  // what a change did, row by row
    std::string kept;              // the parts a change left alone
    std::vector<std::string> log;  // what happened, step by step, for the UI
    double seconds = 0;            // how long it took
};

// A description becomes a motion.
MotionResult motionCreate(const Config& cfg, const Rig& rig, const MotionRequest& req, const Step& step, const std::atomic<bool>* cancel);
// A request in plain words changes a motion. `before` holds the frames of the motion as it is,
// so the result can be checked for anything that moved without being asked to.
MotionResult motionChange(const Config& cfg, const Rig& rig, const json& plan, const std::string& request,
                          const std::vector<Pose>* before, const Step& step, const std::atomic<bool>* cancel);
// Runs a plan through Blender again, without a language model.
MotionResult motionRebake(const Config& cfg, const Rig& rig, const json& plan, const Step& step, const std::atomic<bool>* cancel);

// The instructions the language model gets: for a new motion, or for changing one.
std::string blenderSystemPrompt(const Rig& rig, bool change);
std::string findBlender(const Config& cfg);  // empty when there is none

// Extracts up to `count` evenly spaced frames from a video file as JPEG pictures (video.cpp).
bool extractVideoFrames(const std::string& path, int count, std::vector<Picture>& frames, float* seconds, std::string* err);

// Writes clip frames as an MP4 (video.cpp). `rgba` holds frames top row first.
class VideoWriter {
public:
    ~VideoWriter();
    bool open(const std::string& path, int w, int h, int fps, std::string* err);
    bool add(const uint8_t* rgba);
    bool close();
private:
    void* impl_ = nullptr;
};

bool exportGlb(const Character& ch, const std::vector<const Clip*>& clips, const std::string& path, std::string* err);
std::string dataRoot();   // folder that holds assets/, config/ and library/
std::string timestamp();  // 2026-12-22 21:40
std::string slug(const std::string& text);

}  // namespace px
