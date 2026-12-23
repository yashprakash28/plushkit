// The studio's working parts, without any user interface: the character library, the bank of
// built-in motions, the pipeline that creates a character, and the motion engines.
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
struct BankMotion {
    std::string name, kind;  // kind: idle | action
    std::vector<std::string> tags;
    json script;             // already validated
};

class MotionBank {
public:
    bool load(const std::string& file, std::string* err);
    std::vector<BankMotion> motions;
    const BankMotion* find(const std::string& name) const;
    // Best keyword match for a prompt. `confidence` is 0 when nothing matched.
    const BankMotion* match(const std::string& prompt, float* confidence) const;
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

// ---- motion engines -----------------------------------------------------------------------
// All engines return a clip for the standard skeleton, so any of them works on any character.
struct MotionRequest {
    std::string prompt;
    std::vector<Picture> videoFrames;  // optional: frames of a reference video, in order
    float videoSeconds = 0;
    bool review = false;               // director only: let the vision model look at the result and fix it
};

struct MotionResult {
    bool ok = false;
    std::string error, engine;
    Clip clip;
    std::vector<std::string> log;  // what happened, step by step, for the UI
    double seconds = 0;            // how long it took
};

// Draws frames of a clip so a vision model can look at them. Supplied by the UI (needs OpenGL).
using SheetRenderer = std::function<Picture(const Rig&, const Clip&, int frames)>;

MotionResult motionOffline(const MotionBank& bank, const Rig& rig, const std::string& prompt);
MotionResult motionDirector(const Config& cfg, const MotionBank& bank, const Rig& rig, const MotionRequest& req,
                            const SheetRenderer& sheet, const Step& step, const std::atomic<bool>* cancel);
MotionResult motionBlender(const Config& cfg, const MotionBank& bank, const Rig& rig, const MotionRequest& req,
                           const SheetRenderer& sheet, const Step& step, const std::atomic<bool>* cancel);
MotionResult motionModel(const Config& cfg, const Rig& rig, const MotionRequest& req, const Step& step, const std::atomic<bool>* cancel);

std::string directorSystemPrompt(const MotionBank& bank);
std::string blenderSystemPrompt(const Rig& rig);
std::string findBlender(const Config& cfg);  // empty when there is none

// BVH text -> clip on the standard skeleton (retarget.cpp)
bool retargetBvh(const std::string& bvh, const Rig& rig, Clip& out, std::string* err);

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
