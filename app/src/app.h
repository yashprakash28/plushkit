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

struct ClipEntry {
    Clip clip;
    std::string engine, prompt;
    double seconds = 0;
    std::vector<std::string> log;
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
    std::vector<std::shared_ptr<ClipEntry>> history;
    int selectedClip = -1;
    Stage main;
    std::vector<std::unique_ptr<Stage>> compare;
    bool comparing = false;
    Camera camera;
    RenderOptions options;

    // work queues
    std::mutex mainMutex;
    std::deque<std::function<void()>> mainQueue;  // closures that must run on the UI thread
    std::unique_ptr<Task> motionTask, createTask, compareTask, testTask;
    std::string toast;
    double toastUntil = 0;

    // view state
    bool advanced = false;        // off: the simple three-step screen. on: every option
    int method = 0;               // simple view: 0 = AI generates directly, 1 = AI drives Blender
    bool showNew = false, showSettings = false;
    std::string pendingDelete;    // id waiting for the "really delete?" answer
    std::string motionError, createError;
    std::vector<std::string> createNotes;

    // Self-test hooks (command line): each is consumed once by the panel it belongs to.
    std::string autoAnimate, autoEngine, autoCreate, autoCompare, autoVideo;
    bool autoReview = false;

    void postToMain(std::function<void()> fn) { std::lock_guard<std::mutex> l(mainMutex); mainQueue.push_back(std::move(fn)); }
    void notify(const std::string& text);
    void select(LibraryItem* it);
    void play(std::shared_ptr<ClipEntry> entry);
    const Clip* idleFor(const std::string& mood);
    Picture renderSheet(const Rig& rig, const Clip& clip, int frames);  // UI thread only
    SheetRenderer sheetService();                                       // callable from workers
    void saveClip(const ClipEntry& e);
    // actions shared by the simple view and the advanced panels (ui_simple.cpp)
    void startMotion(const std::string& prompt, const std::string& engine, bool review, const std::string& videoPath);
    void startCompare(const std::string& prompt, const std::vector<std::string>& engines, bool review);
    void startCreate(const CreateRequest& req);
    bool rerig(LibraryItem* it, const FitOptions& fit);
    void removeItem(const std::string& id);
    bool llmReady() const;
    void loadClips();
    bool saveVideo(const std::vector<Stage*>& stages, const std::string& path, std::string* err);
};

// panels (ui_panels.cpp)
void drawAnimatePanel(App& app);
void drawCreatePanel(App& app);
void drawComparePanel(App& app);
void drawSettingsPanel(App& app);

std::string openFileDialog(GLFWwindow* w, const wchar_t* filter);
std::string saveFileDialog(GLFWwindow* w, const wchar_t* filter, const wchar_t* defaultExt, const std::string& suggested);

}  // namespace px
