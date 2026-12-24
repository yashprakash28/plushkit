// Character actions (create, rig again, delete) and the dialogs: New character, Settings,
// delete confirmation. Animation lives in ui_animate.cpp.
#include <GLFW/glfw3.h>
#include <filesystem>
#include "imgui.h"
#include "imgui_stdlib.h"
#include "http.h"
#include "ui.h"

namespace fs = std::filesystem;

namespace px {

// ---- character actions -------------------------------------------------------------------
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
