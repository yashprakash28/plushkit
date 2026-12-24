// The Animate panel and the timeline: describe a motion, then change it in plain words or with
// sliders, as often as needed. Every change is a new version; nothing is ever overwritten.
//
//   New motion screen   a prompt, and the motions already saved for this character
//   Motion screen       what was asked, what changed, a slider per part, a box for the next change
//   Compare             two versions side by side, in step
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include "imgui.h"
#include "imgui_stdlib.h"
#include "http.h"
#include "ui.h"

namespace fs = std::filesystem;

namespace px {

namespace {

const ImU32 kInk = IM_COL32(43, 38, 34, 255), kMuted = IM_COL32(128, 116, 106, 255), kLine = IM_COL32(221, 211, 200, 255);
const ImU32 kAccentCol = IM_COL32(163, 71, 42, 255), kBubble = IM_COL32(240, 226, 212, 255), kPaper = IM_COL32(255, 253, 250, 255);
const ImU32 kTrack = IM_COL32(243, 235, 226, 255), kSegment = IM_COL32(227, 201, 181, 255), kGreen = IM_COL32(77, 122, 79, 255);
const char* const kArrowUtf8 = "\xE2\x86\x92";

float em() { return ImGui::GetFontSize(); }

std::string newMotionId() {
    static std::mt19937 rng((unsigned)std::random_device{}());
    char b[16];
    std::snprintf(b, sizeof b, "m%08x", (unsigned)rng());
    return b;
}

std::string lowerFirst(std::string s) {
    if (!s.empty() && s[0] >= 'A' && s[0] <= 'Z') s[0] = (char)(s[0] - 'A' + 'a');
    return s;
}

std::string oneLine(std::string s, size_t limit) {
    for (char& c : s)
        if (c == '\n' || c == '\r') c = ' ';
    if (s.size() <= limit) return s;
    s.resize(limit);
    while (!s.empty() && ((unsigned char)s.back() & 0x80)) s.pop_back();  // never cut inside a UTF-8 character
    return s + "...";
}

// The arrow in "100% -> 45%" is stored as a real arrow. Fonts without one get "->".
std::string shownText(const App& app, std::string s) {
    const std::string arrow = kArrowUtf8, plain = app.arrow;
    if (plain == arrow) return s;
    for (size_t at = s.find(arrow); at != std::string::npos; at = s.find(arrow, at + plain.size())) s.replace(at, arrow.size(), plain);
    return s;
}

std::string versionName(const ClipEntry& e) { return e.version > 0 ? "Version " + std::to_string(e.version) : "Slider change"; }

std::shared_ptr<ClipEntry> entryFrom(MotionResult& r, const Rig& rig) {
    auto e = std::make_shared<ClipEntry>();
    e->clip = std::move(r.clip);
    e->baked = e->clip.frames;
    e->engine = "blender";
    e->clip.engine = "blender";
    e->seconds = r.seconds;
    e->log = r.log;
    e->summary = r.summary;
    e->rig = rigHash(rig);
    e->editable = true;
    return e;
}

std::vector<Stage*> activeStages(App& app) {
    std::vector<Stage*> out;
    if (app.comparing && !app.compare.empty()) for (auto& s : app.compare) out.push_back(s.get());
    else out.push_back(&app.main);
    return out;
}

bool exportMotion(App& app, const ClipEntry& e, const std::string& file, std::string* err) {
    if (!app.character) return false;
    std::vector<Clip> clips = exportClips(app.character->rig, e.clip);
    std::vector<const Clip*> list;
    for (auto& c : clips) list.push_back(&c);
    return exportGlb(*app.character, list, file, err);
}

}  // namespace

// ---- what the app can do right now ---------------------------------------------------------
bool App::llmReady() const {
    // a command-line tool signs in by itself; a service needs its key
    return config.llm.configured() && (config.llm.api == "cli" || config.llm.keyEnv.empty() || !config.key(config.llm).empty());
}

std::string App::cannotAnimate() const {
    // Looked up at most twice a second: both checks read from disk.
    static double checked = -10;
    static std::string reason;
    if (glfwGetTime() - checked < .5) return reason;
    checked = glfwGetTime();
    if (!llmReady()) reason = "No language model is connected yet. Open Settings and pick a service and paste its key, or pick a command-line tool.";
    else if (findBlender(config).empty()) reason = "Blender was not found. Unzip a portable Blender into tools\\blender next to the app, or set its path in Settings.";
    else reason.clear();
    return reason;
}

// ---- versions ------------------------------------------------------------------------------
std::vector<std::shared_ptr<ClipEntry>> App::versions(const std::string& motionId) const {
    std::vector<std::shared_ptr<ClipEntry>> out;
    for (auto& e : history)
        if (e->motionId == motionId) out.push_back(e);
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a->version < b->version; });
    return out;
}

std::shared_ptr<ClipEntry> App::version(const std::string& motionId, int number) const {
    for (auto& e : history)
        if (e->motionId == motionId && e->version == number) return e;
    return nullptr;
}

void App::play(std::shared_ptr<ClipEntry> entry) {
    if (!entry || !character) return;
    main.entry = entry;
    main.player.paused = false;
    main.player.play(&entry->clip);
}

void App::setLooping(ClipEntry& e, bool on) {
    e.looping = on;
    e.clip.frames = e.baked;
    e.clip.loop = on;
    // a motion that repeats by design does so from its own loop point; any other from the start
    e.clip.loopStart = on && jsonFlag(e.plan(), "loop") ? clampf((float)jsonNumber(e.plan(), "loop_start", 0), 0, std::max(0.f, e.clip.duration() - .2f)) : 0;
    if (on) closeLoop(e.clip.frames, e.clip.fps, e.clip.loopStart);
}

void App::open(std::shared_ptr<ClipEntry> entry) {
    if (!entry || !character) return;
    auto old = draft;  // kept alive until the player has moved on to the new clip
    current = entry;
    draft.reset();
    comparing = false;
    compare.clear();
    motionError.clear();
    motionNote.clear();
    changeText.clear();
    play(entry);
    // Rigged again since this was baked: the frames no longer fit the skeleton. Bake it again.
    if (!entry->editable || entry->rig.empty() || entry->rig == rigHash(character->rig) || busy() || !item) return;
    motionTask = std::make_unique<Task>();
    Task* task = motionTask.get();
    task->running = true;
    working = "rig";
    Config cfg = config;
    Rig rig = character->rig;
    std::string id = item->id;
    json plan = entry->plan();
    App* app = this;
    task->thread = std::thread([app, task, cfg, rig, id, plan, entry] {
        auto result = std::make_shared<MotionResult>(motionRebake(cfg, rig, plan, [task](float p, const std::string& s) { task->set(p, s); }, &task->cancel));
        app->postToMain([app, task, result, id, rig, entry] {
            task->running = false;
            app->working.clear();
            if (!result->ok) { if (result->error != "cancelled") app->motionError = "Could not update this motion for the new rig: " + result->error; return; }
            if (!app->item || app->item->id != id) return;
            const bool looping = entry->looping;
            entry->clip.frames = result->clip.frames;  // in place: players may be showing this entry
            entry->clip.breath = result->clip.breath; entry->clip.breathRate = result->clip.breathRate;
            entry->baked = result->clip.frames;
            entry->rig = rigHash(rig);
            app->setLooping(*entry, looping);
            app->saveClip(*entry);
            if (app->current == entry) app->play(entry);
        });
    });
}

void App::newMotion() {
    auto old = draft;
    main.player.stop();
    current.reset();
    draft.reset();
    comparing = false;
    compare.clear();
    motionError.clear();
    motionNote.clear();
    changeText.clear();
    if (main.player.current() != (main.entry ? &main.entry->clip : nullptr)) main.entry.reset();
}

// ---- making and changing motions ---------------------------------------------------------------
void App::startMotion(const std::string& prompt, const std::string& video) {
    if (!character || !item || busy() || prompt.empty()) return;
    motionNote.clear();
    motionError = cannotAnimate();  // no language model or no Blender: say so instead of trying
    if (!motionError.empty()) return;
    motionTask = std::make_unique<Task>();
    Task* task = motionTask.get();
    task->running = true;
    working = "create";
    Config cfg = config;
    Rig rig = character->rig;
    std::string id = item->id;
    App* app = this;
    task->thread = std::thread([app, task, cfg, rig, id, prompt, video] {
        auto result = std::make_shared<MotionResult>();
        MotionRequest req;
        req.prompt = prompt;
        std::string err;
        if (!video.empty()) task->set(.02f, "Reading the reference video");
        if (!video.empty() && !extractVideoFrames(video, 8, req.videoFrames, &req.videoSeconds, &err)) result->error = "Could not read the video: " + err;
        else *result = motionCreate(cfg, rig, req, [task](float p, const std::string& s) { task->set(p, s); }, &task->cancel);
        app->postToMain([app, task, result, id, prompt, rig] {
            task->running = false;
            app->working.clear();
            if (!result->ok) {
                if (result->error == "cancelled") app->notify("Cancelled. Nothing was made.");
                else app->motionError = result->error;
                return;
            }
            if (!app->item || app->item->id != id) return;  // the user moved on to another character
            auto e = entryFrom(*result, rig);
            e->motionId = newMotionId();
            e->version = 1;
            e->prompt = e->request = prompt;
            e->clip.prompt = prompt;
            app->setLooping(*e, jsonFlag(e->plan(), "loop"));
            app->saveClip(*e);
            app->history.push_back(e);
            app->open(e);
        });
    });
}

void App::startChange(const std::string& request) {
    auto base = shown();
    if (!character || !item || !current || !base || !base->editable || busy() || request.empty()) return;
    motionNote.clear();
    motionError = cannotAnimate();
    if (!motionError.empty()) return;
    motionTask = std::make_unique<Task>();
    Task* task = motionTask.get();
    task->running = true;
    working = "change";
    Config cfg = config;
    Rig rig = character->rig;
    std::string id = item->id;
    json plan = base->plan();
    auto before = std::make_shared<std::vector<Pose>>(base->baked);
    auto from = current;  // the version the new one is made from; a slider change on top of it is included
    auto tried = draft;
    App* app = this;
    task->thread = std::thread([app, task, cfg, rig, id, plan, before, request, from, tried] {
        auto result = std::make_shared<MotionResult>(
            motionChange(cfg, rig, plan, request, before.get(), [task](float p, const std::string& s) { task->set(p, s); }, &task->cancel));
        app->postToMain([app, task, result, id, rig, request, from, tried] {
            task->running = false;
            app->working.clear();
            if (!result->ok) {
                if (result->error == "cancelled") app->notify("Cancelled. The motion is as it was.");
                else app->motionError = result->error;
                return;
            }
            if (result->unchanged) { app->motionNote = result->note; app->changeText.clear(); return; }
            if (!app->item || app->item->id != id) return;
            auto e = entryFrom(*result, rig);
            e->motionId = from->motionId;
            e->version = 1;
            for (auto& v : app->versions(from->motionId)) e->version = std::max(e->version, v->version + 1);
            e->parent = from->version;
            e->prompt = from->prompt;
            e->clip.prompt = from->prompt;
            e->request = request;
            // against the parent version: what the sliders did first, then what this request did
            if (tried) e->changes = tried->changes;
            for (auto& row : result->changes) {
                bool merged = false;
                for (auto& have : e->changes)
                    if (have.first == row.first) { have.second = row.second; merged = true; }
                if (!merged) e->changes.push_back(row);
            }
            for (auto& part : planParts(e->plan())) {
                bool listed = false;
                for (auto& row : e->changes) listed |= row.first == part.second;
                if (!listed) e->kept += (e->kept.empty() ? "" : ", ") + part.second;
            }
            const bool loops = jsonFlag(e->plan(), "loop");
            app->setLooping(*e, loops != jsonFlag(from->plan(), "loop") ? loops : from->looping);
            app->saveClip(*e);
            app->history.push_back(e);
            app->open(e);
            app->motionNote = result->note;  // set after open(), which clears it
        });
    });
}

void App::startDraft(const json& plan) {
    if (!character || !item || !current || !current->editable || busy()) return;
    if (plan.contains("strengths") && current->plan().contains("strengths") && plan["strengths"] == current->plan()["strengths"]) {
        discardDraft();  // back at the version's own values: there is nothing to try out
        return;
    }
    motionError.clear();
    motionTask = std::make_unique<Task>();
    Task* task = motionTask.get();
    task->running = true;
    working = "draft";
    Config cfg = config;
    Rig rig = character->rig;
    std::string id = item->id;
    auto from = current;
    App* app = this;
    task->thread = std::thread([app, task, cfg, rig, id, plan, from] {
        auto result = std::make_shared<MotionResult>(motionRebake(cfg, rig, plan, [task](float p, const std::string& s) { task->set(p, s); }, &task->cancel));
        app->postToMain([app, task, result, id, rig, from] {
            task->running = false;
            app->working.clear();
            if (!result->ok) { if (result->error != "cancelled") app->motionError = result->error; return; }
            if (!app->item || app->item->id != id || app->current != from) return;
            auto e = entryFrom(*result, rig);
            e->motionId = from->motionId;
            e->version = 0;
            e->parent = from->version;
            e->prompt = from->prompt;
            e->clip.prompt = from->prompt;
            e->request = "Adjusted with the sliders";
            e->changes = describeChanges(from->plan(), e->plan(), {}, &e->kept);
            app->setLooping(*e, app->shown()->looping);
            auto old = app->draft;  // alive until the player has switched
            app->draft = e;
            app->comparing = false;
            app->compare.clear();
            app->play(e);
        });
    });
}

void App::keepDraft() {
    if (!draft || !current || busy()) return;
    auto e = draft;
    e->version = 1;
    for (auto& v : versions(e->motionId)) e->version = std::max(e->version, v->version + 1);
    saveClip(*e);
    history.push_back(e);
    current = e;
    draft.reset();
    comparing = false;
    compare.clear();
    if (main.entry != e) play(e);
    notify("Kept as version " + std::to_string(e->version) + ".");
}

void App::discardDraft() {
    if (!draft) return;
    auto old = draft;
    draft.reset();
    comparing = false;
    compare.clear();
    if (current) play(current);
}

void App::undo() {
    if (busy() || !current) return;
    if (draft) { discardDraft(); return; }
    if (auto parent = version(current->motionId, current->parent)) open(parent);
}

void App::compareWith(std::shared_ptr<ClipEntry> other) {
    auto mine = shown();
    if (!character || !other || !mine || other == mine) return;
    // older on the left. A slider change counts as the newest.
    const bool otherFirst = mine->version == 0 || (other->version != 0 && other->version < mine->version);
    compare.clear();
    for (auto& e : {otherFirst ? other : mine, otherFirst ? mine : other}) {
        auto s = std::make_unique<Stage>();
        s->label = versionName(*e);
        s->note = oneLine(e->request.empty() ? e->prompt : e->request, 70);
        s->entry = e;
        s->player = Player(17);  // the same seed: both blink together
        s->player.setRig(&character->rig);
        s->player.setIdle(idleFor("neutral"));
        s->player.alive = main.player.alive;
        s->player.idleFor = [this](const std::string& mood) { return idleFor(mood); };
        s->player.play(&e->clip);
        compare.push_back(std::move(s));
    }
    comparing = true;
}

void App::seek(float seconds) {
    for (Stage* s : activeStages(*this)) {
        if (!s->entry) continue;
        if (s->player.current() != &s->entry->clip) s->player.play(&s->entry->clip, .01f);
        s->player.seek(clampf(seconds, 0, s->entry->clip.duration()));
    }
}

void App::setPaused(bool paused) {
    for (Stage* s : activeStages(*this)) s->player.paused = paused;
}

// ---- small drawing pieces --------------------------------------------------------------------
namespace {

void title(const std::string& text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float size = em() * 1.22f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddText(ImGui::GetFont(), size, p, kInk, text.c_str());
    ImGui::Dummy(ImVec2(ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text.c_str()).x, size * 1.15f));
}

// What the user said: a rounded box on the right, like a message they sent.
void bubble(const std::string& text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float avail = ImGui::GetContentRegionAvail().x, pad = em() * .55f, wrap = avail * .9f - pad * 2;
    ImVec2 ts = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float x = p.x + avail - ts.x - pad * 2;
    dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + ts.x + pad * 2, p.y + ts.y + pad * 2), kBubble, em() * .6f);
    dl->AddText(ImGui::GetFont(), em(), ImVec2(x + pad, p.y + pad), kInk, text.c_str(), nullptr, wrap);
    ImGui::Dummy(ImVec2(avail, ts.y + pad * 2));
}

// What a change did: one row per thing, and a line for what was left alone.
void changesCard(const App& app, const char* id, const std::vector<std::pair<std::string, std::string>>& rows, const std::string& kept) {
    if (rows.empty() && kept.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(255, 255, 255, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, em() * .5f);
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    for (auto& row : rows) {
        const std::string value = shownText(app, row.second);
        ImGui::TextUnformatted(row.first.c_str());
        ImGui::SameLine(right - ImGui::CalcTextSize(value.c_str()).x);
        ImGui::TextUnformatted(value.c_str());
    }
    if (rows.empty()) note("Nothing differs between the two.");
    if (!kept.empty()) note("Kept: " + lowerFirst(kept));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

// The stages of the work in progress: done, doing, still to come.
void workingSteps(App& app) {
    float progress = 0;
    std::string status;
    std::vector<std::string> log;
    app.motionTask->snapshot(progress, status, log);
    std::vector<const char*> steps;
    if (app.working == "create") steps = {"The language model plans the motion", "Blender makes the motion", "Save it"};
    else if (app.working == "change") steps = {"The language model works out the change", "Blender makes the motion", "Check that the rest stayed the same"};
    else steps = {"Blender makes the motion"};
    const int active = steps.size() == 1 ? 0 : (progress < .5f ? 0 : (progress < .9f ? 1 : 2));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float r = em() * .62f;
    ImGui::Spacing();
    for (int i = 0; i < (int)steps.size(); ++i) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 c(p.x + r, p.y + em() * .62f);
        if (i < active) {  // done: a green disc with a tick
            dl->AddCircleFilled(c, r, kGreen, 24);
            const ImVec2 pts[3] = {ImVec2(c.x - r * .42f, c.y + r * .02f), ImVec2(c.x - r * .1f, c.y + r * .34f), ImVec2(c.x + r * .46f, c.y - r * .32f)};
            dl->AddPolyline(pts, 3, IM_COL32_WHITE, 0, std::max(1.5f, em() * .11f));
        } else {
            dl->AddCircleFilled(c, r, i == active ? kAccentCol : kTrack, 24);
            if (i != active) dl->AddCircle(c, r, kLine, 24);
            char n[4];
            std::snprintf(n, sizeof n, "%d", i + 1);
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(em() * .8f, FLT_MAX, 0, n);
            dl->AddText(ImGui::GetFont(), em() * .8f, ImVec2(c.x - ts.x * .5f, c.y - ts.y * .5f), i == active ? IM_COL32_WHITE : kMuted, n);
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + r * 2 + em() * .6f);
        if (i > active) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kMuted));
        ImGui::TextWrapped("%s", steps[(size_t)i]);
        if (i > active) ImGui::PopStyleColor();
    }
    if (!status.empty()) note(status + "...");
    if (ImGui::Button("Cancel")) app.motionTask->cancel = true;
}

// A text box for several lines that shows a hint while it is empty. True when Enter was pressed.
bool promptBox(const char* id, std::string& text, const char* hint, float height, bool enabled) {
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, em() * .5f);
    bool entered = ImGui::InputTextMultiline(id, &text, ImVec2(-1, height), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine);
    ImGui::PopStyleVar();
    if (text.empty() && !ImGui::IsItemActive()) {
        const ImVec2 p = ImGui::GetItemRectMin(), pad = ImGui::GetStyle().FramePadding;
        ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + pad.x, p.y + pad.y), kMuted, hint);
    }
    ImGui::EndDisabled();
    return entered && enabled;
}

float bottomHeight(int buttonRows) {
    return em() * 4.4f + ImGui::GetFrameHeightWithSpacing() * (float)buttonRows + ImGui::GetStyle().ItemSpacing.y * 2;
}

// A button that looks like a tag: example prompts and ideas.
bool chip(const char* label) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(em() * .55f, em() * .22f));
    bool hit = ImGui::Button(label);
    ImGui::PopStyleVar();
    return hit;
}

void chipRow(const std::vector<std::string>& labels, std::string& into) {
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    float x = ImGui::GetCursorPosX();
    for (size_t i = 0; i < labels.size(); ++i) {
        const float w = ImGui::CalcTextSize(labels[i].c_str()).x + em() * 1.1f;
        if (i && x + w <= right) ImGui::SameLine();
        else x = ImGui::GetCursorPosX();
        x += w + ImGui::GetStyle().ItemSpacing.x;
        ImGui::PushID((int)i);
        if (chip(labels[i].c_str())) into = labels[i];
        ImGui::PopID();
    }
}

// ---- the "New motion" screen -----------------------------------------------------------------
void drawNewMotion(App& app) {
    const std::string why = app.cannotAnimate();
    const bool creating = app.busy() && app.working == "create";
    ImGui::BeginChild("talk", ImVec2(0, -bottomHeight(2)));
    title("New motion");
    note("Describe what " + app.item->name + " should do. You can change it afterwards, as many times as you like.");
    if (!creating) chipRow({"do snoring", "sulky because nobody played", "a sleepy welcome"}, app.promptText);
    if (creating) {
        ImGui::Spacing();
        bubble(app.promptText);
        workingSteps(app);
    }
    if (app.motionError != why) errorText(app.motionError);
    if (!why.empty()) { ImGui::Spacing(); errorText(why); }

    // one row per motion: its newest version, and how many versions there are
    std::vector<std::shared_ptr<ClipEntry>> newest;
    std::map<std::string, int> count;
    for (auto& e : app.history) {
        ++count[e->motionId];
        bool found = false;
        for (auto& n : newest)
            if (n->motionId == e->motionId) { if (e->version > n->version) n = e; found = true; }
        if (!found) newest.push_back(e);
    }
    heading("SAVED MOTIONS");
    if (newest.empty()) note("None yet. Every motion you make is kept with the character.");
    for (size_t i = newest.size(); i-- > 0;) {  // the latest first
        auto& e = newest[i];
        ImGui::PushID((int)i);
        const int n = count[e->motionId];
        const std::string right = !e->editable ? "earlier engine" : (n == 1 ? "1 version" : std::to_string(n) + " versions");
        const float rowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::BeginDisabled(app.busy());
        if (ImGui::Selectable(oneLine(e->title(), 34).c_str(), false, 0, ImVec2(0, em() * 1.5f))) app.open(e);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered() && !e->prompt.empty()) ImGui::SetTooltip("%s", oneLine(e->prompt, 90).c_str());
        ImGui::SameLine(rowRight - ImGui::CalcTextSize(right.c_str()).x);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kMuted), "%s", right.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();

    const bool ready = why.empty() && !app.busy();
    bool go = promptBox("##prompt", app.promptText, "What should it do?", em() * 4.2f, !app.busy());
    // a reference video is optional: the language model watches 8 frames of it
    if (app.videoPath.empty()) {
        ImGui::BeginDisabled(app.busy());
        if (ImGui::SmallButton("Add a reference video...")) {
            std::string f = openFileDialog(app.window, L"Video\0*.mp4;*.mov;*.m4v;*.wmv;*.avi\0All files\0*.*\0");
            if (!f.empty()) app.videoPath = f;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Optional. The language model looks at 8 frames of the video\nand recreates that performance on this character.");
    } else {
        ImGui::AlignTextToFramePadding();
        note("Video: " + oneLine(fs::path(widen(app.videoPath)).filename().u8string(), 30));
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) app.videoPath.clear();
    }
    go |= primaryButton(creating ? "Working..." : "Animate", ready && !app.promptText.empty(), ImVec2(-1, 0));
    if (go && ready && !app.promptText.empty()) app.startMotion(app.promptText, app.videoPath);
}

// A thin track with a round knob, in steps of 5. `released` is set when a drag that changed the
// value ends. `saved` draws a tick where the saved version has this part.
void strengthSlider(const char* id, float& value, float width, float saved, bool* released) {
    static float atPress = 0;
    const float h = ImGui::GetFrameHeight(), r = em() * .42f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(std::max(width, r * 4), h));
    const float x0 = p.x + r, x1 = p.x + std::max(width, r * 4) - r, cy = p.y + h * .5f;
    if (ImGui::IsItemActivated()) atPress = value;
    if (ImGui::IsItemActive()) value = (float)std::lround(clampf((ImGui::GetIO().MousePos.x - x0) / (x1 - x0), 0, 1) * 30) * 5;
    if (ImGui::IsItemDeactivated() && std::fabs(value - atPress) > .5f) *released = true;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float kx = x0 + (x1 - x0) * clampf(value / 150, 0, 1), thick = std::max(4.f, em() * .3f);
    dl->AddLine(ImVec2(x0, cy), ImVec2(x1, cy), ImGui::GetColorU32(IM_COL32(230, 219, 207, 255)), thick);
    dl->AddLine(ImVec2(x0, cy), ImVec2(kx, cy), ImGui::GetColorU32(kAccentCol), thick);
    if (std::fabs(saved - value) > .5f) {
        const float sx = x0 + (x1 - x0) * clampf(saved / 150, 0, 1);
        dl->AddLine(ImVec2(sx, cy - r), ImVec2(sx, cy + r), ImGui::GetColorU32(kMuted), 2);
    }
    const float grow = ImGui::IsItemActive() || ImGui::IsItemHovered() ? 1.15f : 1;
    dl->AddCircleFilled(ImVec2(kx, cy), r * grow, ImGui::GetColorU32(IM_COL32_WHITE), 24);
    dl->AddCircle(ImVec2(kx, cy), r * grow, ImGui::GetColorU32(kAccentCol), 24, std::max(2.f, em() * .16f));
}

// ---- a slider for each part --------------------------------------------------------------------
void drawSliders(App& app) {
    auto shown = app.shown();
    static const ClipEntry* loadedFor = nullptr;
    static std::map<std::string, float> value;  // percent
    if (loadedFor != shown.get()) {
        loadedFor = shown.get();
        value.clear();
        for (auto& p : planParts(shown->plan())) value[p.first] = (float)std::lround(partStrength(shown->plan(), p.first) * 100);
    }
    heading("STRENGTH OF EACH PART");
    const float labelW = em() * 8.2f, numberW = em() * 3.1f;
    bool released = false;
    ImGui::BeginDisabled(app.busy());
    for (auto& p : planParts(shown->plan())) {
        ImGui::PushID(p.first.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(oneLine(p.second, 20).c_str());
        ImGui::SameLine(labelW);
        float& v = value[p.first];
        strengthSlider("##strength", v, ImGui::GetContentRegionAvail().x - numberW, (float)partStrength(app.current->plan(), p.first) * 100, &released);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("100%% is the motion as the language model wrote it.\nLet go of the slider and Blender makes the motion again.");
        ImGui::SameLine();
        ImGui::Text("%d%%", (int)std::lround(v));
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    if (!released || app.busy()) return;
    json plan = app.current->plan();
    if (!plan.contains("strengths") || !plan["strengths"].is_object()) plan["strengths"] = json::object();
    for (auto& p : planParts(plan)) {
        float& v = value[p.first];
        if (std::fabs(v - 100) < .5f) plan["strengths"].erase(p.first);
        else plan["strengths"][p.first] = v / 100.0;
    }
    loadedFor = nullptr;  // read the values back from whatever is shown next
    app.startDraft(plan);
}

// ---- the motion screen --------------------------------------------------------------------------
void drawMotion(App& app) {
    auto cur = app.current;
    auto shown = app.shown();
    const bool busy = app.busy();
    const std::string why = app.cannotAnimate();
    static const ClipEntry* lastShown = nullptr;
    const bool arrived = lastShown != shown.get();
    lastShown = shown.get();

    // header: the motion's name, and the way out
    const float newW = ImGui::CalcTextSize("+ New motion").x + ImGui::GetStyle().FramePadding.x * 2;
    const float headRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    title(oneLine(cur->title(), 26));
    ImGui::SameLine(headRight - newW);
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("+ New motion")) { app.newMotion(); ImGui::EndDisabled(); return; }
    ImGui::EndDisabled();

    ImGui::BeginChild("talk", ImVec2(0, -bottomHeight(2)));
    // how this version came about: the requests before it, then its own
    std::vector<std::shared_ptr<ClipEntry>> chain;
    for (auto e = app.version(cur->motionId, cur->parent); e && chain.size() < 12; e = app.version(e->motionId, e->parent)) chain.push_back(e);
    if (chain.size() > 3) note("...");
    for (size_t i = std::min<size_t>(chain.size(), 3); i-- > 0;)
        note(versionName(*chain[i]) + ": " + oneLine(chain[i]->request.empty() ? chain[i]->prompt : chain[i]->request, 60));
    ImGui::Spacing();
    bubble(cur->request.empty() ? (cur->prompt.empty() ? cur->title() : cur->prompt) : cur->request);
    ImGui::Spacing();
    if (cur->version > 1 && !cur->changes.empty()) changesCard(app, "changes", cur->changes, cur->kept);
    else if (!cur->summary.empty()) ImGui::TextWrapped("%s", cur->summary.c_str());
    if (cur->version > 1 && !cur->summary.empty() && !cur->changes.empty()) note(cur->summary);

    if (app.draft) {
        heading("TRYING OUT");
        changesCard(app, "draft", app.draft->changes, {});
        if (!busy) {
            int next = 1;
            for (auto& v : app.versions(cur->motionId)) next = std::max(next, v->version + 1);
            if (primaryButton(("Keep as version " + std::to_string(next)).c_str(), true)) app.keepDraft();
            ImGui::SameLine();
            if (ImGui::Button("Discard")) app.discardDraft();
            ImGui::SameLine();
            if (ImGui::Button("Compare")) app.compareWith(cur);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Plays version %d and this slider change side by side.", cur->version);
        }
    }
    if (busy) {
        if (app.working == "change") { ImGui::Spacing(); bubble(app.changeText); }
        if (app.working == "rig") note("This character was rigged again since the motion was made. Updating it for the new rig.");
        workingSteps(app);
    } else if (!app.draft) {
        if (auto parent = app.version(cur->motionId, cur->parent)) {
            if (ImGui::Button("Undo")) { app.undo(); ImGui::EndChild(); return; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Goes back to version %d. Version %d is kept.", parent->version, cur->version);
            ImGui::SameLine();
            if (ImGui::Button(("Compare with version " + std::to_string(parent->version)).c_str())) app.compareWith(parent);
        }
    }
    if (!app.motionNote.empty()) { ImGui::Spacing(); note(app.motionNote); }
    errorText(app.motionError);

    if (!cur->editable) {
        ImGui::Spacing();
        note("This motion was made by an engine this app no longer has. It plays and exports as before, but it cannot be changed. Press \"+ New motion\" to make a new one.");
    } else {
        drawSliders(app);
        if (!busy) {
            heading("IDEAS");
            std::string subject = "it";
            for (auto& p : planParts(shown->plan()))
                if (p.first != "posture") { subject = "the " + lowerFirst(p.second); break; }
            chipRow({"Make " + subject + " softer", "Slower", "Make it longer"}, app.changeText);
        }
    }
    if (ImGui::CollapsingHeader("How it was made")) {
        if (shown->seconds >= .05) { char t[64]; std::snprintf(t, sizeof t, "Made in %.0f seconds.", shown->seconds); note(t); }
        for (auto& l : shown->log) note("- " + l);
        if (shown->log.empty()) note("No notes were kept for this one.");
        if (shown->editable) {
            note("The commands the language model wrote, which Blender ran:");
            std::string text = shown->plan().dump(1);
            ImGui::InputTextMultiline("##plan", &text, ImVec2(-1, em() * 14), ImGuiInputTextFlags_ReadOnly);
        }
    }
    if (arrived) ImGui::SetScrollY(0);
    ImGui::EndChild();

    const bool canChange = cur->editable && !busy && why.empty();
    bool go = promptBox("##change", app.changeText, cur->editable ? (cur->version > 1 || app.draft ? "What else should change?" : "What should change?") : "This motion cannot be changed",
                        em() * 4.2f, cur->editable && !busy);
    go |= primaryButton(busy && app.working == "change" ? "Working..." : "Apply change", canChange && !app.changeText.empty(), ImVec2(-1, 0));
    if (go && canChange && !app.changeText.empty()) app.startChange(app.changeText);
    if (!why.empty() && cur->editable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why.c_str());

    // the file to take away
    if (ImGui::Button("Export GLB")) {
        std::string f = saveFileDialog(app.window, L"glTF binary\0*.glb\0", L"glb", slug(app.item->name + "-" + shown->title()) + ".glb");
        std::string err;
        if (!f.empty()) app.notify(exportMotion(app, *shown, f, &err) ? "Saved the character with this motion: " + f : "Export failed: " + err);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The character and this version in one 3D file, breathing and blinking included.\nOpens in Blender, Unity, Unreal or any glTF viewer.");
    ImGui::SameLine();
    if (ImGui::Button("Save video")) {
        std::string f = saveFileDialog(app.window, L"MP4 video\0*.mp4\0", L"mp4", slug(app.item->name + "-" + shown->title()) + ".mp4");
        if (!f.empty()) {
            std::string err;
            Stage temp;
            temp.entry = shown;
            app.notify(app.saveVideo({&temp}, f, &err) ? "Saved " + f : "Video failed: " + err);
        }
    }
}

// ---- two versions side by side ------------------------------------------------------------------
void drawComparing(App& app) {
    Stage &left = *app.compare.front(), &right = *app.compare.back();
    title(oneLine(app.current->title(), 26));
    ImGui::BeginChild("talk", ImVec2(0, -bottomHeight(1) + em() * 4.4f));
    note("Both play in step. Drag on the timeline to look at one moment in both.");
    ImGui::Spacing();
    ImGui::TextUnformatted(("What is different in " + lowerFirst(right.label)).c_str());
    if (left.entry->editable && right.entry->editable) changesCard(app, "diff", describeChanges(left.entry->plan(), right.entry->plan(), {}, nullptr), {});
    else note("These two were not made the same way, so only your eyes can compare them.");
    ImGui::Spacing();
    Stage* chosen = nullptr;
    for (Stage* s : {&left, &right}) {
        if (ImGui::Button(("Continue from " + lowerFirst(s->label)).c_str())) chosen = s;
        if (s == &left) ImGui::SameLine();
    }
    ImGui::Spacing();
    note("No version is ever deleted. Going back to an earlier one and changing it makes a new version.");
    ImGui::EndChild();
    if (ImGui::Button("Save video of both")) {
        std::string f = saveFileDialog(app.window, L"MP4 video\0*.mp4\0", L"mp4", "compare-" + slug(app.current->title()) + ".mp4");
        std::string err;
        if (!f.empty()) app.notify(app.saveVideo({&left, &right}, f, &err) ? "Saved " + f : "Video failed: " + err);
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) { app.comparing = false; app.compare.clear(); app.play(app.shown()); return; }
    if (!chosen) return;
    auto pick = chosen->entry;
    if (pick->version == 0) { app.comparing = false; app.compare.clear(); app.play(pick); }  // the slider change: still to keep or discard
    else app.open(pick);
}

}  // namespace

void drawAnimatePanel(App& app) {
    if (!app.character || !app.item) { note("Pick a character on the left, or press \"+ New character\" to make one."); return; }
    if (app.comparing && app.compare.size() == 2 && app.current) drawComparing(app);
    else if (app.current) drawMotion(app);
    else drawNewMotion(app);
}

// ---- the timeline ------------------------------------------------------------------------------
namespace {

struct Row {
    std::string label;
    std::vector<std::pair<float, float>> spans;
    std::vector<std::string> names;
};

std::vector<Row> timelineRows(const ClipEntry& e) {
    std::vector<Row> rows;
    const float d = std::max(e.clip.duration(), .01f);
    const json& plan = e.plan();
    Row beats;
    beats.label = "Beats";
    if (plan.is_object() && plan.contains("beats") && plan["beats"].is_array())
        for (auto& b : plan["beats"]) {
            float t = clampf((float)jsonNumber(b, "t", 0), 0, d);
            if (!beats.spans.empty()) beats.spans.back().second = t;
            beats.spans.push_back({t, d});
            beats.names.push_back(jsonText(b, "label"));
        }
    if (beats.spans.empty()) { beats.spans.push_back({0, d}); beats.names.push_back(e.title()); }
    rows.push_back(beats);
    if (!e.editable) return rows;
    for (auto& p : planParts(plan)) {
        if (p.first == "posture" || rows.size() >= 5) continue;
        float from = 0, to = 0;
        Row r;
        r.label = p.second;
        if (partSpan(plan, p.first, from, to)) r.spans.push_back({clampf(from, 0, d), clampf(to, 0, d)});
        else r.spans.push_back({0, d});  // no timed command: it runs all the way through, like noise
        r.names.push_back({});
        rows.push_back(r);
    }
    return rows;
}

float rowHeight() { return em() * 1.45f; }
float controlsHeight() { return em() * 2.5f; }

}  // namespace

float timelineHeight(const App& app) {
    auto e = app.shown();
    if (!app.character || !e) return 0;
    return controlsHeight() + (float)timelineRows(*e).size() * (rowHeight() + em() * .25f) + em() * .9f;
}

void drawTimeline(App& app, float x, float y, float width, float height) {
    auto e = app.shown();
    if (!e) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = em() * .9f;
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + width, y + height), kPaper);
    dl->AddLine(ImVec2(x, y), ImVec2(x + width, y), kLine);
    const Clip& clip = e->clip;
    const float d = std::max(clip.duration(), .01f);
    Stage& lead = *activeStages(app).front();
    const bool playing = lead.entry && lead.player.current() == &lead.entry->clip;
    const float t = !playing ? d : (lead.entry->clip.loop ? loopTime(lead.player.time(), lead.entry->clip.duration(), lead.entry->clip.loopStart)
                                                           : clampf(lead.player.time(), 0, lead.entry->clip.duration()));
    ImGui::PushID("timeline");

    // play or pause, the clock, the loop switch
    const float r = em() * .95f, cy = y + controlsHeight() * .5f;
    ImGui::SetCursorScreenPos(ImVec2(x + pad, cy - r));
    if (ImGui::InvisibleButton("play", ImVec2(r * 2, r * 2))) {
        if (!playing) { for (Stage* s : activeStages(app)) if (s->entry) { s->player.paused = false; s->player.play(&s->entry->clip); } }
        else app.setPaused(!lead.player.paused);
    }
    const bool showPause = playing && !lead.player.paused;
    const ImVec2 c(x + pad + r, cy);
    dl->AddCircleFilled(c, r, ImGui::IsItemHovered() ? IM_COL32(184, 84, 51, 255) : kAccentCol, 32);
    if (showPause) {
        dl->AddRectFilled(ImVec2(c.x - r * .36f, c.y - r * .4f), ImVec2(c.x - r * .1f, c.y + r * .4f), IM_COL32_WHITE);
        dl->AddRectFilled(ImVec2(c.x + r * .1f, c.y - r * .4f), ImVec2(c.x + r * .36f, c.y + r * .4f), IM_COL32_WHITE);
    } else {
        dl->AddTriangleFilled(ImVec2(c.x - r * .28f, c.y - r * .42f), ImVec2(c.x - r * .28f, c.y + r * .42f), ImVec2(c.x + r * .46f, c.y), IM_COL32_WHITE);
    }
    char clock[48];
    std::snprintf(clock, sizeof clock, "%.1f / %.1f s", t, d);
    float at = x + pad + r * 2 + em() * .7f;
    dl->AddText(ImVec2(at, cy - em() * .5f), kMuted, clock);
    at += ImGui::CalcTextSize("00.0 / 00.0 s").x + em() * .6f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(em() * .55f, em() * .22f));
    ImGui::SetCursorScreenPos(ImVec2(at, cy - ImGui::GetFrameHeight() * .5f));
    if (ImGui::Button(e->looping ? "Loop: on" : "Loop: off")) {
        const bool on = !e->looping;
        for (Stage* s : activeStages(app))
            if (s->entry) { app.setLooping(*s->entry, on); s->player.paused = false; s->player.play(&s->entry->clip); }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", jsonFlag(e->plan(), "loop") ? "This motion is made to repeat." : "This motion is made to play once. Looping eases its end back into its start.");

    // the versions of this motion, newest on the right
    if (app.current) {
        auto all = app.versions(app.current->motionId);
        std::vector<std::pair<std::string, std::shared_ptr<ClipEntry>>> chips;
        for (size_t i = all.size() > 6 ? all.size() - 6 : 0; i < all.size(); ++i) chips.push_back({versionName(*all[i]), all[i]});
        if (app.draft) chips.push_back({"Slider change", app.draft});
        float total = 0;
        for (auto& ch : chips) total += ImGui::CalcTextSize(ch.first.c_str()).x + em() * 1.1f + em() * .35f;
        float cx = std::max(at + em() * 7, x + width - pad - total + em() * .35f);
        for (size_t i = 0; i < chips.size(); ++i) {
            const bool active = chips[i].second == e && !app.comparing;
            const bool inCompare = app.comparing && (chips[i].second == app.compare.front()->entry || chips[i].second == app.compare.back()->entry);
            ImGui::SetCursorScreenPos(ImVec2(cx, cy - ImGui::GetFrameHeight() * .5f));
            ImGui::PushID((int)i);
            ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 255, 255, 255));
            ImGui::PushStyleColor(ImGuiCol_Border, active || inCompare ? kAccentCol : kLine);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, active || inCompare ? 2.f : 1.f);
            ImGui::BeginDisabled(app.busy() && !active);
            if (ImGui::Button(chips[i].first.c_str()) && !active && !app.busy()) {
                auto pick = chips[i].second;
                ImGui::EndDisabled();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(2);
                ImGui::PopID();
                ImGui::PopStyleVar();
                ImGui::PopID();
                if (pick->version == 0) { app.comparing = false; app.compare.clear(); app.play(pick); }
                else app.open(pick);
                return;
            }
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(2);
            ImGui::PopID();
            cx += ImGui::GetItemRectSize().x + em() * .35f;
        }
    }
    ImGui::PopStyleVar();

    // the tracks: what happens when
    const std::vector<Row> rows = timelineRows(*e);
    const float labelW = em() * 9.2f, x0 = x + pad + labelW, x1 = x + width - pad, top = y + controlsHeight();
    const float step = rowHeight() + em() * .25f;
    for (size_t i = 0; i < rows.size(); ++i) {
        const float ry = top + (float)i * step;
        dl->AddText(ImVec2(x + pad, ry + (rowHeight() - em()) * .5f), kMuted, oneLine(rows[i].label, 20).c_str());
        dl->AddRectFilled(ImVec2(x0, ry), ImVec2(x1, ry + rowHeight()), kTrack, em() * .3f);
        for (size_t k = 0; k < rows[i].spans.size(); ++k) {
            float a = x0 + (x1 - x0) * rows[i].spans[k].first / d, b = x0 + (x1 - x0) * rows[i].spans[k].second / d;
            if (b - a < em() * .5f) b = std::min(x1, a + em() * .5f);
            const float gap = k + 1 < rows[i].spans.size() ? 2.f : 0.f;
            dl->AddRectFilled(ImVec2(a, ry), ImVec2(b - gap, ry + rowHeight()), kSegment, em() * .3f);
            if (rows[i].names[k].empty()) continue;
            dl->PushClipRect(ImVec2(a, ry), ImVec2(b - gap, ry + rowHeight()), true);
            dl->AddText(ImGui::GetFont(), em() * .88f, ImVec2(a + em() * .45f, ry + (rowHeight() - em() * .88f) * .5f), kInk, rows[i].names[k].c_str());
            dl->PopClipRect();
        }
    }
    const float bottom = top + (float)rows.size() * step - em() * .25f;
    // where a repeating motion comes back to
    if (clip.loop && clip.loopStart > .01f) {
        const float lx = x0 + (x1 - x0) * clip.loopStart / d;
        dl->AddTriangleFilled(ImVec2(lx - em() * .3f, top - em() * .45f), ImVec2(lx + em() * .3f, top - em() * .45f), ImVec2(lx, top - em() * .05f), kMuted);
    }
    const float px = x0 + (x1 - x0) * clampf(t / d, 0, 1);
    dl->AddLine(ImVec2(px, top - 2), ImVec2(px, bottom + 2), kAccentCol, 2);
    // drag anywhere on the tracks to look at one moment
    ImGui::SetCursorScreenPos(ImVec2(x0, top));
    ImGui::InvisibleButton("scrub", ImVec2(std::max(8.f, x1 - x0), std::max(8.f, bottom - top)));
    if (ImGui::IsItemActive()) app.seek(clampf((ImGui::GetIO().MousePos.x - x0) / std::max(1.f, x1 - x0), 0, 1) * d);
    ImGui::PopID();
}

// ---- self-test steps -----------------------------------------------------------------------------
// Used by --do "step;step" (see runStudio). A step is "name" or "name:value".
bool App::runTestStep(const std::string& step) {
    const size_t colon = step.find(':');
    const std::string name = step.substr(0, colon), value = colon == std::string::npos ? "" : step.substr(colon + 1);
    auto number = [&] { return (float)std::atof(value.c_str()); };
    if (name == "animate") { promptText = value; startMotion(value, videoPath); }
    else if (name == "video") videoPath = value;
    else if (name == "change") { changeText = value; startChange(value); }
    else if (name == "type") (current ? changeText : promptText) = value;
    else if (name == "strength") {  // strength:snore=45  (percent), as if a slider was let go
        const size_t eq = value.find('=');
        if (!current || eq == std::string::npos) return false;
        json plan = shown()->plan();
        if (!plan.contains("strengths") || !plan["strengths"].is_object()) plan["strengths"] = json::object();
        const double v = std::atof(value.c_str() + eq + 1) / 100.0;
        if (std::fabs(v - 1) < 1e-6) plan["strengths"].erase(value.substr(0, eq));
        else plan["strengths"][value.substr(0, eq)] = v;
        startDraft(plan);
    }
    else if (name == "keep") keepDraft();
    else if (name == "discard") discardDraft();
    else if (name == "undo") undo();
    else if (name == "compare") { if (current) compareWith(draft ? current : version(current->motionId, current->parent)); }
    else if (name == "close") { comparing = false; compare.clear(); play(shown()); }
    else if (name == "version") { if (current) open(version(current->motionId, std::atoi(value.c_str()))); }
    else if (name == "new") newMotion();
    else if (name == "open") {  // open:<part of a title>: its newest version
        std::shared_ptr<ClipEntry> best;
        for (auto& e : history)
            if (e->title().find(value) != std::string::npos && (!best || e->motionId != best->motionId || e->version > best->version)) best = e;
        open(best);
    }
    else if (name == "loop") { if (auto e = shown()) { setLooping(*e, value == "on"); play(e); } }
    else if (name == "seek") seek(number());
    else if (name == "pause") setPaused(true);
    else if (name == "play") setPaused(false);
    else if (name == "cancel") { if (motionTask) motionTask->cancel = true; }
    else if (name == "wait") testWaitUntil = glfwGetTime() + number();
    else if (name == "quit") { testSteps.clear(); glfwSetWindowShouldClose(window, 1); }
    else if (name == "shot") testShot = value;
    else if (name == "select") { if (LibraryItem* it = library.find(value)) select(it); }
    else if (name == "advanced") advanced = value != "off";
    else if (name == "settings") showSettings = value != "off";
    else if (name == "glb") { std::string err; if (auto e = shown()) std::printf("glb: %s %s\n", exportMotion(*this, *e, value, &err) ? "saved" : "FAILED", err.c_str()); }
    else if (name == "mp4") { std::string err; Stage temp; temp.entry = shown(); if (temp.entry) std::printf("mp4: %s %s\n", saveVideo({&temp}, value, &err) ? "saved" : "FAILED", err.c_str()); }
    else if (name == "state") {  // one line that a test can read
        auto e = shown();
        std::printf("state: character=%s motions=%d", item ? item->id.c_str() : "-", (int)history.size());
        if (current) std::printf(" motion=%s version=%d parent=%d versions=%d draft=%d editable=%d looping=%d frames=%d strengths=%s", current->motionId.c_str(),
                                 current->version, current->parent, (int)versions(current->motionId).size(), draft ? 1 : 0, e->editable ? 1 : 0,
                                 e->looping ? 1 : 0, (int)e->baked.size(), e->plan().contains("strengths") ? e->plan()["strengths"].dump().c_str() : "{}");
        std::printf(" comparing=%d busy=%d note=[%s] error=[%s]\n", comparing ? 1 : 0, busy() ? 1 : 0, motionNote.c_str(), motionError.c_str());
    }
    else return false;
    return true;
}

}  // namespace px
