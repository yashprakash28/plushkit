// The studio window: shared state and the helpers the panels use.
#pragma once
#include <atomic>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "motion_session.h"
#include "render.h"
#include "studio.h"

struct GLFWwindow;

namespace px {

// One piece of background work with a progress line and a log the UI can show.
struct Task {
    std::thread thread;
    std::atomic<bool> cancel{false}, running{false};
    std::mutex mutex;
    float progress = 0;
    std::string status;
    std::vector<std::string> log;
    void set(float p, const std::string& s) { std::lock_guard<std::mutex> l(mutex); progress = p; status = s; }
    void say(const std::string& s) { std::lock_guard<std::mutex> l(mutex); log.push_back(s); }
    void snapshot(float& p, std::string& s, std::vector<std::string>& l) { std::lock_guard<std::mutex> g(mutex); p = progress; s = status; l = log; }
    ~Task() { cancel = true; if (thread.joinable()) thread.join(); }
};

// One motion as the user sees it: a version of something they asked for.
struct ClipEntry {
    Clip clip;                 // what plays: the baked frames, closed into a loop when it repeats
    std::vector<Pose> baked;   // the frames exactly as they were baked
    std::string engine;        // "blender", or the name of an engine this app no longer has
    std::string prompt;        // the description the motion started from
    double seconds = 0;        // how long it took to make
    std::vector<std::string> log;
    // versions
    std::string motionId;      // the same for every version of one motion
    int version = 1;           // 0 = a slider change that has not been kept yet
    int parent = 0;            // the version this one was made from, 0 = none
    std::string request;       // what the user asked for to get this version
    std::string summary;       // the language model's one sentence about it
    std::vector<std::pair<std::string, std::string>> changes;  // against the parent, row by row
    std::string kept;          // the parts the change left alone
    std::string rig;           // hash of the skeleton it was baked for
    std::string file;          // where it is saved. Empty until it is
    bool editable = false;     // it has a plan that Blender can run again
    bool looping = false;      // playback repeats
    const json& plan() const { return clip.script; }
    std::string title() const;
};

// One view of the character playing something: the main viewport has one, Compare has several.
struct Stage {
    std::string label, note;
    Player player;
    Target target;
    std::shared_ptr<ClipEntry> entry;
    bool failed = false, pending = false;
};

struct App {
    GLFWwindow* window = nullptr;
    Renderer renderer;
    Config config;
    Library library;
    MotionBank bank;
    std::string root;

    // selection
    LibraryItem* item = nullptr;
    Character* character = nullptr;
    std::map<std::string, Clip> idles;
    std::vector<std::shared_ptr<ClipEntry>> history;  // every saved version of every motion of this character
    std::shared_ptr<ClipEntry> current;               // the version on screen. Null = the "New motion" screen
    std::shared_ptr<ClipEntry> draft;                 // a slider change on top of `current`, not a version yet
    Stage main;
    std::vector<std::unique_ptr<Stage>> compare;      // two versions side by side
    bool comparing = false;
    Camera camera;
    RenderOptions options;

    // work queues
    std::mutex mainMutex;
    std::deque<std::function<void()>> mainQueue;  // closures that must run on the UI thread
    std::unique_ptr<Task> motionTask, createTask, testTask;
    std::string working;          // what motionTask is doing: create | change | draft | rig
    std::string toast;
    double toastUntil = 0;

    // view state
    bool advanced = false;        // off: the animation screen. on: tabs with every option
    bool showNew = false, showSettings = false;
    std::string pendingDelete;    // id waiting for the "really delete?" answer
    std::string motionError, createError;
    std::string motionNote;       // something the last change could not do
    std::vector<std::string> createNotes;
    std::string promptText = "do snoring", changeText, videoPath;  // what is typed in the two boxes
    const char* arrow = "->";     // "\xE2\x86\x92" when the font has it

    // Self-test (command line): steps that run one after the other, see runTestStep().
    std::deque<std::string> testSteps;
    std::string testShot;         // a screenshot to take of the next frame
    double testWaitUntil = 0;
    std::string autoCreate;

    void postToMain(std::function<void()> fn) { std::lock_guard<std::mutex> l(mainMutex); mainQueue.push_back(std::move(fn)); }
    void notify(const std::string& text);
    void select(LibraryItem* it);
    const Clip* idleFor(const std::string& mood);
    void saveClip(ClipEntry& e);
    void loadClips();
    // Stages must hold entries: frames are drawn straight from them.
    bool saveVideo(const std::vector<Stage*>& stages, const std::string& path, std::string* err);
    // characters (ui_simple.cpp)
    void startCreate(const CreateRequest& req);
    bool rerig(LibraryItem* it, const FitOptions& fit);
    void removeItem(const std::string& id);

    // ---- animation (ui_animate.cpp) ----
    bool llmReady() const;
    std::string cannotAnimate() const;                          // empty when a motion can be made, else why not
    bool busy() const { return motionTask && motionTask->running.load(); }
    std::shared_ptr<ClipEntry> shown() const { return draft ? draft : current; }
    std::vector<std::shared_ptr<ClipEntry>> versions(const std::string& motionId) const;  // oldest first
    std::shared_ptr<ClipEntry> version(const std::string& motionId, int number) const;
    void play(std::shared_ptr<ClipEntry> entry);
    void open(std::shared_ptr<ClipEntry> entry);                // show this version
    void newMotion();                                           // back to the empty screen
    void setLooping(ClipEntry& e, bool on);
    void startMotion(const std::string& prompt, const std::string& video);
    void startChange(const std::string& request);
    void startDraft(const json& plan);                          // a slider moved
    void keepDraft();
    void discardDraft();
    void undo();
    void compareWith(std::shared_ptr<ClipEntry> other);
    void seek(float seconds);
    void setPaused(bool paused);
    bool runTestStep(const std::string& step);                  // false = not known
};

// panels
void drawAnimatePanel(App& app);                                     // ui_animate.cpp
float timelineHeight(const App& app);                                // 0 when no motion is open
void drawTimeline(App& app, float x, float y, float width, float height);
void drawCreatePanel(App& app);                                      // ui_panels.cpp
void drawSettingsPanel(App& app);

std::string openFileDialog(GLFWwindow* w, const wchar_t* filter);
std::string saveFileDialog(GLFWwindow* w, const wchar_t* filter, const wchar_t* defaultExt, const std::string& suggested);

}  // namespace px
