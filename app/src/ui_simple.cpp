// The simple view: the three-step screen most people use.
//   1. pick a character (or make one with "+ New")   2. say what it should do   3. Animate
// It also holds the actions both views share: starting a motion, a comparison or a new character.
#include <GLFW/glfw3.h>
#include <filesystem>
#include "imgui.h"
#include "imgui_stdlib.h"
#include "http.h"
#include "ui.h"

namespace fs = std::filesystem;

namespace px {

// ---- shared actions -----------------------------------------------------------------------
bool App::llmReady() const {
    return config.llm.configured() && (config.llm.keyEnv.empty() || !config.key(config.llm).empty());
}

void App::startMotion(const std::string& prompt, const std::string& engine, bool review, const std::string& videoPath) {
    if (!character || !item || running(motionTask) || prompt.empty()) return;
    motionError.clear();
    motionTask = std::make_unique<Task>();
    Task* task = motionTask.get();
    task->running = true;
    Config cfg = config;
    Rig rig = character->rig;
    std::string id = item->id;
    MotionRequest req;
    req.prompt = prompt;
    req.review = review;
    SheetRenderer sheet = sheetService();
    App* app = this;
    task->thread = std::thread([app, task, cfg, rig, id, prompt, engine, videoPath, req, sheet] {
        auto result = std::make_shared<MotionResult>(runEngine(*app, cfg, rig, engine, req, videoPath, sheet,
                                                               [task](float p, const std::string& s) { task->set(p, s); }, &task->cancel));
        app->postToMain([app, task, result, id, prompt] {
            task->running = false;
            if (!result->ok) { app->motionError = result->error; return; }
            if (!app->item || app->item->id != id) return;  // the user moved on to another character
            auto entry = toEntry(*result, prompt);
            app->history.push_back(entry);
            app->selectedClip = (int)app->history.size() - 1;
            app->saveClip(*entry);
            app->comparing = false;
            app->play(entry);
        });
    });
}

void App::startCompare(const std::string& prompt, const std::vector<std::string>& engines, bool review) {
    if (!character || !item || running(compareTask) || prompt.empty() || engines.empty()) return;
    motionError.clear();
    compare.clear();
    int n = 0;
    for (auto& key : engines) {
        auto s = std::make_unique<Stage>();
        s->label = engineLabel(key);
        s->note = "waiting";
        s->pending = true;
        s->player = Player(17 + n++);
        s->player.setRig(&character->rig);
        s->player.setIdle(idleFor("neutral"));
        s->player.alive = main.player.alive;
        s->player.idleFor = [this](const std::string& mood) { return idleFor(mood); };
        compare.push_back(std::move(s));
    }
    comparing = true;
    compareTask = std::make_unique<Task>();
    Task* task = compareTask.get();
    task->running = true;
    Config cfg = config;
    Rig rig = character->rig;
    std::string id = item->id;
    SheetRenderer sheet = sheetService();
    App* app = this;
    task->thread = std::thread([app, task, cfg, rig, id, prompt, engines, review, sheet] {
        for (size_t i = 0; i < engines.size() && !task->cancel; ++i) {
            app->postToMain([app, i, id] { if (app->item && app->item->id == id && i < app->compare.size()) app->compare[i]->note = "working..."; });
            MotionRequest req;
            req.prompt = prompt;
            req.review = review;
            float base = (float)i / (float)engines.size(), span = 1.f / (float)engines.size();
            std::string label = engineLabel(engines[i]);
            auto result = std::make_shared<MotionResult>(runEngine(*app, cfg, rig, engines[i], req, {}, sheet,
                [task, base, span, label](float p, const std::string& s) { task->set(base + p * span, label + ": " + s); }, &task->cancel));
            app->postToMain([app, i, id, result, prompt] {
                if (!app->item || app->item->id != id || i >= app->compare.size()) return;
                Stage& s = *app->compare[i];
                s.pending = false;
                if (!result->ok) { s.failed = true; s.note = "failed: " + result->error; return; }
                s.entry = toEntry(*result, prompt);
                char t[96];
                std::snprintf(t, sizeof t, "made in %.0f s, %.1f s long", s.entry->seconds, s.entry->clip.duration());
                s.note = t;
                app->history.push_back(s.entry);
                app->saveClip(*s.entry);
            });
        }
        app->postToMain([app, task, id] {
            task->running = false;
            if (!app->item || app->item->id != id) return;
            for (auto& s : app->compare)
                if (s->entry) s->player.play(&s->entry->clip);  // start them together
        });
    });
}

void App::startCreate(const CreateRequest& req) {
    if (running(createTask)) return;
    createError.clear();
    createNotes.clear();
    createTask = std::make_unique<Task>();
    Task* task = createTask.get();
    task->running = true;
    Config cfg = config;
    App* app = this;
    task->thread = std::thread([app, task, cfg, req] {
        auto result = std::make_shared<CreateResult>(createCharacter(cfg, req, [task](float p, const std::string& s) { task->set(p, s); }, &task->cancel));
        app->postToMain([app, task, result] {
            task->running = false;
            if (!result->ok) { app->createError = result->error; return; }
            app->createNotes = result->notes;
            json notes = json::array();
            for (auto& n : result->notes) notes.push_back(n);
            std::string err;
            LibraryItem* it = app->library.add(std::move(result->character), notes, result->conceptImage, &err);
            if (!it) { app->createError = "could not save the character: " + err; return; }
            if (!result->rawGlb.empty()) writeFile(app->library.folder(it->id) + "/raw.glb", result->rawGlb);
            app->select(it);
            app->showNew = false;
            app->notify(it->name + " is in the library. Type what it should do and press Animate.");
        });
    });
}

bool App::rerig(LibraryItem* it, const FitOptions& fit) {
    if (!it) return false;
    CreateResult r = rigMesh(library.folder(it->id) + "/raw.glb", true, it->name, it->prompt, it->source, fit, {});
    if (!r.ok) { createError = r.error; notify("Could not rig it again: " + r.error); return false; }
    std::string err;
    saveCharacterGlb(*r.character, library.folder(it->id) + "/model.glb", &err);
    std::error_code ec;
    fs::remove(fs::path(widen(library.folder(it->id) + "/thumb.png")), ec);
    if (it->character) renderer.release(*it->character);
    r.character->id = it->id;
    it->character = std::move(r.character);
    if (it->thumbnail) { renderer.deleteTexture(it->thumbnail); it->thumbnail = 0; }
    it->thumbnailTried = false;
    select(it);
    return true;
}

void App::removeItem(const std::string& id) {
    LibraryItem* it = library.find(id);
    if (!it) return;
    if (it->character) renderer.release(*it->character);
    if (it->thumbnail) renderer.deleteTexture(it->thumbnail);
    bool wasSelected = item == it;
    if (wasSelected) { select(nullptr); main.player = Player(); }
    library.remove(id);
    if (wasSelected && !library.items.empty()) select(library.items.front().get());
}

// ---- the simple panel ---------------------------------------------------------------------
void drawSimplePanel(App& app) {
    static std::string prompt = "bored and slightly sulky";
    if (!app.character) { note("Pick a character on the left, or press \"+ New\" to make one."); return; }
    const bool haveLlm = app.llmReady();
    const bool haveBlender = !findBlender(app.config).empty();
    if (!haveBlender && app.method == 1) app.method = 0;

    heading("WHAT SHOULD IT DO?");
    ImGui::InputTextMultiline("##prompt", &prompt, ImVec2(-1, ImGui::GetTextLineHeight() * 3.6f));
    const char* examples[] = {"bored and slightly sulky", "a welcoming motion, as if full after a big meal", "a slow, sleepy welcoming motion"};
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        if (ImGui::Button(examples[i])) prompt = examples[i];
        ImGui::PopID();
    }
    ImGui::PopStyleVar();

    heading("HOW");
    ImGui::RadioButton("AI generates the motion directly", &app.method, 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The language model writes the motion itself, as key poses.\nNo 3D tool is involved.");
    ImGui::BeginDisabled(!haveBlender);
    ImGui::RadioButton("AI drives a 3D tool (Blender)", &app.method, 1);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(haveBlender ? "The language model sends commands to Blender.\nBlender does the keyframing, easing and IK." : "Blender was not found on this PC.\nUnzip a portable Blender into tools\\blender next to the app.");
    if (!haveBlender) note("Blender not found: unzip it into tools\\blender to use the second way.");
    if (!haveLlm) note("No language model is connected yet, so Animate plays the closest built-in motion. Open Settings (below) to connect one.");

    // self-test hooks
    bool busy = running(app.motionTask) || running(app.compareTask);
    if (!app.autoAnimate.empty() && !busy) {
        prompt = app.autoAnimate; app.autoAnimate.clear();
        std::string engine = app.autoEngine == "blender" ? "blender" : (app.autoEngine == "offline" ? "offline" : (haveLlm ? "director" : "offline"));
        app.method = engine == "blender" ? 1 : 0;
        app.startMotion(prompt, engine, false, {});
        busy = true;
    }
    if (!app.autoCompare.empty() && !busy) {
        prompt = app.autoCompare.substr(0, app.autoCompare.find('|')); app.autoCompare.clear();
        app.startCompare(prompt, {"director", "blender"}, false);
        busy = true;
    }

    ImGui::Spacing();
    if (primaryButton(running(app.motionTask) ? "Working..." : "Animate", !busy && !prompt.empty(), ImVec2(-1, 0)))
        app.startMotion(prompt, !haveLlm ? "offline" : (app.method == 1 ? "blender" : "director"), false, {});
    ImGui::BeginDisabled(busy || prompt.empty() || !haveLlm || !haveBlender);
    if (ImGui::Button(running(app.compareTask) ? "Working..." : "Compare both side by side", ImVec2(-1, 0)))
        app.startCompare(prompt, {"director", "blender"}, false);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Runs this prompt both ways and plays the two results next to each other.%s", !haveLlm ? "\nNeeds a language model (Settings)." : (!haveBlender ? "\nNeeds Blender." : ""));

    if (running(app.motionTask)) { taskProgress(app.motionTask, false); if (ImGui::Button("Cancel")) app.motionTask->cancel = true; }
    if (running(app.compareTask)) { taskProgress(app.compareTask, false); if (ImGui::Button("Cancel")) app.compareTask->cancel = true; }
    errorText(app.motionError);

    if (app.comparing && !app.compare.empty()) {
        heading("SIDE BY SIDE");
        for (auto& s : app.compare) {
            ImGui::Text("%s", s->label.c_str());
            ImGui::SameLine();
            note(s->note);
        }
        if (!running(app.compareTask)) {
            if (ImGui::Button("Replay both"))
                for (auto& s : app.compare)
                    if (s->entry) s->player.play(&s->entry->clip);
            ImGui::SameLine();
            if (ImGui::Button("Save video")) {
                std::string f = saveFileDialog(app.window, L"MP4 video\0*.mp4\0", L"mp4", "compare-" + slug(prompt) + ".mp4");
                if (!f.empty()) {
                    std::vector<Stage*> stages;
                    for (auto& s : app.compare)
                        if (s->entry) stages.push_back(s.get());
                    std::string err;
                    app.notify(!stages.empty() && app.saveVideo(stages, f, &err) ? "Saved " + f : "Video failed: " + err);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Close")) app.comparing = false;
        }
    }

    heading("RECENT MOTIONS");
    if (app.history.empty()) note("None yet. Every motion you make is kept here and saved with the character.");
    int shown = 0;
    for (int i = (int)app.history.size() - 1; i >= 0 && shown < 8; --i, ++shown) {
        ClipEntry& e = *app.history[i];
        ImGui::PushID(i);
        std::string line = (e.prompt.empty() ? e.clip.name : e.prompt.substr(0, 46)) + "\n" + engineLabel(e.engine);
        if (ImGui::Selectable(line.c_str(), app.selectedClip == i && !app.comparing, 0, ImVec2(0, ImGui::GetTextLineHeight() * 2.1f))) {
            app.selectedClip = i;
            app.comparing = false;
            app.play(app.history[i]);
        }
        ImGui::PopID();
    }
    if (app.selectedClip >= 0 && app.selectedClip < (int)app.history.size() && !app.comparing) {
        auto entry = app.history[app.selectedClip];
        if (ImGui::Button("Replay")) app.play(entry);
        ImGui::SameLine();
        if (ImGui::Button("Export GLB")) {
            std::string f = saveFileDialog(app.window, L"glTF binary\0*.glb\0", L"glb", slug(app.item->name + "-" + entry->clip.name) + ".glb");
            if (!f.empty()) {
                std::string err;
                std::vector<const Clip*> clips = {&entry->clip};
                app.notify(exportGlb(*app.character, clips, f, &err) ? "Saved the character with this motion: " + f : "Export failed: " + err);
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The character and this motion in one 3D file.\nOpens in Blender, Unity, Unreal or any glTF viewer.");
        ImGui::SameLine();
        if (ImGui::Button("Save video")) {
            std::string f = saveFileDialog(app.window, L"MP4 video\0*.mp4\0", L"mp4", slug(app.item->name + "-" + entry->clip.name) + ".mp4");
            if (!f.empty()) {
                std::string err;
                Stage temp;
                temp.entry = entry;
                app.notify(app.saveVideo({&temp}, f, &err) ? "Saved " + f : "Video failed: " + err);
            }
        }
    }
}

// ---- dialogs ------------------------------------------------------------------------------
void drawDialogs(App& app) {
    const ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
    const float scale = ImGui::GetFontSize() / 17.f;

    // New character
    static std::string description = "a sleepy blue bunny", file;
    static int way = 0, species = 0;
    if (!app.autoCreate.empty() && !app.advanced && !running(app.createTask)) {  // self-test hook
        std::string a = app.autoCreate; app.autoCreate.clear();
        size_t c = a.find(':');
        std::string kind = a.substr(0, c), rest = c == std::string::npos ? "" : a.substr(c + 1);
        CreateRequest req;
        if (kind == "species") { req.species = rest; req.name = rest; }
        else if (kind == "file") { req.meshFile = rest; req.name = "Imported"; }
        else { req.prompt = rest; description = rest; }
        app.showNew = true;
        app.startCreate(req);
    }
    if (app.showNew && !ImGui::IsPopupOpen("New character")) ImGui::OpenPopup("New character");
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(.5f, .5f));
    ImGui::SetNextWindowSize(ImVec2(520 * scale, 0));
    bool open = true;
    if (ImGui::BeginPopupModal("New character", &open, ImGuiWindowFlags_NoResize)) {
        if (!app.showNew) ImGui::CloseCurrentPopup();
        const bool busy = running(app.createTask);
        const bool have3d = app.config.mesh.configured();
        ImGui::Text("Describe your character");
        ImGui::InputTextMultiline("##desc", &description, ImVec2(-1, ImGui::GetTextLineHeight() * 3.2f));
        note(have3d ? "An AI 3D service builds it, then the app adds the skeleton and the face. About 2 minutes."
                    : "No 3D service is connected, so pick a built-in shape under \"Other ways\", or connect one in Settings.");
        if (ImGui::TreeNode("Other ways")) {
            ImGui::RadioButton("AI builds it from the description", &way, 0);
            ImGui::RadioButton("A built-in shape (no AI)", &way, 1);
            if (way == 1) {
                auto names = speciesNames();
                ImGui::SameLine();
                ImGui::SetNextItemWidth(140 * scale);
                if (ImGui::BeginCombo("##species", names[species].c_str())) {
                    for (int i = 0; i < (int)names.size(); ++i)
                        if (ImGui::Selectable(names[i].c_str(), species == i)) species = i;
                    ImGui::EndCombo();
                }
            }
            ImGui::RadioButton("A 3D file I already have (.glb)", &way, 2);
            if (way == 2) {
                ImGui::SameLine();
                if (ImGui::Button("Choose...")) {
                    std::string f = openFileDialog(app.window, L"glTF binary\0*.glb\0");
                    if (!f.empty()) file = f;
                }
                if (!file.empty()) note(fs::path(widen(file)).filename().u8string());
            }
            ImGui::TreePop();
        }
        bool ready = !busy && ((way == 0 && have3d && !description.empty()) || way == 1 || (way == 2 && !file.empty()));
        if (primaryButton(busy ? "Working..." : "Create", ready, ImVec2(-1, 0))) {
            CreateRequest req;
            req.prompt = way == 0 ? description : "";
            if (way == 1) { req.species = speciesNames()[species]; req.name = std::string(1, (char)std::toupper(req.species[0])) + req.species.substr(1); }
            if (way == 2) { req.meshFile = file; req.name = fs::path(widen(file)).stem().u8string(); }
            app.startCreate(req);
        }
        if (busy) { taskProgress(app.createTask, false); if (ImGui::Button("Cancel")) app.createTask->cancel = true; }
        errorText(app.createError);
        ImGui::EndPopup();
    }
    if (!open) app.showNew = false;

    // Settings
    if (app.showSettings && !ImGui::IsPopupOpen("Settings")) ImGui::OpenPopup("Settings");
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(.5f, .5f));
    ImGui::SetNextWindowSize(ImVec2(560 * scale, ImGui::GetMainViewport()->Size.y * .8f));
    bool settingsOpen = true;
    if (ImGui::BeginPopupModal("Settings", &settingsOpen, ImGuiWindowFlags_NoResize)) {
        ImGui::BeginChild("rows", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 1.4f));
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
        note("The AI services the app uses. Pick a service, paste its key, press Test. Keys stay on this PC.");
        drawSettingsRows(app, true);
        std::string found = findBlender(app.config);
        ImGui::Text("Blender");
        note(found.empty() ? "Not found. Unzip a portable Blender into tools\\blender next to the app." : "Found: " + found);
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        if (primaryButton("Save and close", true, ImVec2(-1, 0))) {
            std::string err;
            app.notify(app.config.save(&err) ? "Settings saved." : err);
            app.showSettings = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!settingsOpen) app.showSettings = false;

    // Delete confirmation
    if (!app.pendingDelete.empty() && !ImGui::IsPopupOpen("Delete character?")) ImGui::OpenPopup("Delete character?");
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(.5f, .5f));
    if (ImGui::BeginPopupModal("Delete character?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        LibraryItem* it = app.library.find(app.pendingDelete);
        ImGui::Text("Delete %s and its saved motions? This cannot be undone.", it ? it->name.c_str() : "it");
        if (ImGui::Button("Delete")) { app.removeItem(app.pendingDelete); app.pendingDelete.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Keep")) { app.pendingDelete.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
}

}  // namespace px
