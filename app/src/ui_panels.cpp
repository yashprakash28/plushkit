// Create and Settings panels, and the small pieces every panel uses. The Animate panel is in ui_animate.cpp.
#include <GLFW/glfw3.h>
#include <filesystem>
#include "imgui.h"
#include "imgui_stdlib.h"
#include "app.h"
#include "ui.h"
#include "http.h"

namespace fs = std::filesystem;

namespace px {

const ImVec4 kAccent(.64f, .28f, .165f, 1), kAccentHover(.72f, .33f, .2f, 1), kSoft(.50f, .455f, .415f, 1);

bool primaryButton(const char* label, bool enabled, ImVec2 size) {
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    bool hit = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    ImGui::EndDisabled();
    return hit;
}

void heading(const char* text) {
    ImGui::Spacing();
    ImGui::TextColored(kSoft, "%s", text);
}

void note(const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, kSoft);
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

void errorText(const std::string& text) {
    if (text.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(.7f, .15f, .1f, 1));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
}

bool running(const std::unique_ptr<Task>& t) { return t && t->running.load(); }

void taskProgress(const std::unique_ptr<Task>& t, bool showLog) {
    if (!t) return;
    float p; std::string s; std::vector<std::string> log;
    t->snapshot(p, s, log);
    if (t->running.load()) {
        ImGui::ProgressBar(p, ImVec2(-1, 0), "");
        note(s);
    }
    if (showLog) for (auto& l : log) note("- " + l);
}

// ============================================================================================
void drawCreatePanel(App& app) {
    static std::string name, prompt = "a sleepy blue bunny", meshFile;
    std::string& lastError = app.createError;
    std::vector<std::string>& lastNotes = app.createNotes;
    static int source = 0, species = 0;
    static bool makeConcept = true;
    static unsigned conceptTex = 0;
    static std::string conceptFor;

    heading("NEW CHARACTER");
    ImGui::Text("Name");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##name", &name);
    ImGui::Text("Describe it");
    ImGui::InputTextMultiline("##desc", &prompt, ImVec2(-1, ImGui::GetTextLineHeight() * 3.2f));

    heading("MADE BY");
    ImGui::RadioButton("AI: a 3D service builds it from the description", &source, 0);
    ImGui::RadioButton("Built-in shape (no AI)", &source, 1);
    ImGui::RadioButton("A 3D file I already have (.glb)", &source, 2);
    if (source == 0) {
        if (!app.config.mesh.configured()) note("No 3D service is connected. Add one in Settings, or use the other two options.");
        else {
            note("Uses " + app.config.mesh.api + ". Takes about 1 to 3 minutes and spends credits there.");
            if (app.config.image.configured()) ImGui::Checkbox("Paint a concept picture first", &makeConcept);
        }
    } else if (source == 1) {
        auto names = speciesNames();
        std::string preview = names[species];
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##species", preview.c_str())) {
            for (int i = 0; i < (int)names.size(); ++i)
                if (ImGui::Selectable(names[i].c_str(), species == i)) species = i;
            ImGui::EndCombo();
        }
        note("Five ready shapes. This is not generative AI: it is the fallback when no 3D service is connected.");
    } else {
        if (ImGui::Button("Choose file...")) {
            std::string f = openFileDialog(app.window, L"glTF binary\0*.glb\0");
            if (!f.empty()) meshFile = f;
        }
        if (!meshFile.empty()) note(fs::path(widen(meshFile)).filename().u8string());
        note("A two-legged toy standing with its arms out to the sides works best. The skeleton, skin and face are added automatically.");
    }

    bool busy = running(app.createTask);
    bool autoGo = false;
    if (!app.autoCreate.empty() && !busy) {
        std::string a = app.autoCreate; app.autoCreate.clear();
        size_t c = a.find(':');
        std::string kind = a.substr(0, c), rest = c == std::string::npos ? "" : a.substr(c + 1);
        if (kind == "species") { source = 1; auto names = speciesNames(); for (int i = 0; i < (int)names.size(); ++i) if (names[i] == rest) species = i; name = rest + " test"; }
        else if (kind == "file") { source = 2; meshFile = rest; name = "Imported"; }
        else { source = 0; prompt = rest; name.clear(); }
        autoGo = true;
    }
    bool ready = !busy && (source == 1 || (source == 0 && !prompt.empty() && app.config.mesh.configured()) || (source == 2 && !meshFile.empty()));
    if (primaryButton(busy ? "Working..." : "Create", ready, ImVec2(-1, 0)) || (autoGo && ready)) {
        CreateRequest req;
        req.name = name.empty() && source == 1 ? speciesNames()[species] : name;
        req.prompt = prompt;
        if (source == 1) req.species = speciesNames()[species];
        if (source == 2) req.meshFile = meshFile;
        req.makeConcept = makeConcept;
        app.startCreate(req);
    }
    if (busy) {
        taskProgress(app.createTask, false);
        if (ImGui::Button("Cancel")) app.createTask->cancel = true;
    }
    if (!lastError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(.7f, .15f, .1f, 1));
        ImGui::TextWrapped("%s", lastError.c_str());
        ImGui::PopStyleColor();
    }
    for (auto& n : lastNotes) note("- " + n);

    if (!app.item) return;
    heading("SELECTED CHARACTER");
    ImGui::Text("%s", app.item->name.c_str());
    note(app.item->source + (app.item->prompt.empty() ? "" : "\nFrom: " + app.item->prompt) + "\n" + std::to_string(app.item->triangles) + " triangles, made " + app.item->created);
    for (auto& n : app.item->fitNotes)
        if (n.is_string()) note("- " + n.get<std::string>());
    // concept picture, when the character has one
    if (conceptFor != app.item->id) {
        conceptFor = app.item->id;
        if (conceptTex) { app.renderer.deleteTexture(conceptTex); conceptTex = 0; }
        for (const char* f : {"/concept.jpg", "/concept.png"}) {
            std::string bytes = readFile(app.library.folder(app.item->id) + f);
            if (bytes.empty()) continue;
            conceptTex = textureFromBytes(app.renderer, bytes);
            break;
        }
    }
    if (conceptTex) {
        note("Concept picture:");
        float w = std::min(220.f * ImGui::GetIO().FontGlobalScale, ImGui::GetContentRegionAvail().x);
        ImGui::Image((ImTextureID)(intptr_t)conceptTex, ImVec2(w, w));
    }
    std::string raw = app.library.folder(app.item->id) + "/raw.glb";
    if (fs::exists(fs::path(widen(raw))) && !busy) {
        note("If it came out facing the wrong way, rig it again:");
        static FitOptions fit;
        bool again = false;
        if (ImGui::Button("Flip front and back")) { fit.flipFront = !fit.flipFront; again = true; }
        ImGui::SameLine();
        if (ImGui::Button("Turn 90 degrees")) { fit.quarterTurns = (fit.quarterTurns + 1) & 3; again = true; }
        if (again) app.rerig(app.item, fit);
    }
    if (ImGui::Button("Export model (GLB)")) {
        std::string f = saveFileDialog(app.window, L"glTF binary\0*.glb\0", L"glb", slug(app.item->name) + ".glb");
        std::string err;
        if (!f.empty() && app.character) app.notify(exportGlb(*app.character, {}, f, &err) ? "Saved " + f : "Export failed: " + err);
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete from library")) ImGui::OpenPopup("Delete character?");
    if (ImGui::BeginPopupModal("Delete character?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete %s and its saved motions? This cannot be undone.", app.item->name.c_str());
        if (ImGui::Button("Delete")) {
            app.removeItem(app.item->id);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Keep")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ============================================================================================
const Preset kLlmPresets[] = {
    {"Claude (Anthropic)", "anthropic", "https://api.anthropic.com", "claude-opus-5-5", "ANTHROPIC_API_KEY"},
    {"OpenAI", "openai", "https://api.openai.com/v1", "", "OPENAI_API_KEY"},
    {"Gemini (Google)", "openai", "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-pro-latest", "GEMINI_API_KEY"},
    {"Ollama on this PC", "openai", "http://127.0.0.1:11434/v1", "", ""},
    {"Office gateway (OpenAI-compatible)", "openai", "", "", "OFFICE_LLM_KEY"},
    {"Office gateway (Anthropic-compatible)", "anthropic", "", "claude-opus-5-5", "OFFICE_LLM_KEY"},
    // No key: a command-line tool that is installed and signed in on this PC. The request goes to its standard input.
    {"Gemini CLI (no key)", "cli", "gemini -p \"Answer the request given on standard input. Reply with the JSON object only.\"", "", ""},
    {"Codex CLI (no key)", "cli", "codex exec \"Answer the request given on standard input. Reply with the JSON object only.\"", "", ""},
    {"Claude Code CLI (no key)", "cli", "claude -p \"Answer the request given on standard input. Reply with the JSON object only.\"", "", ""},
};
const Preset kImagePresets[] = {
    {"Gemini image", "gemini", "https://generativelanguage.googleapis.com/v1beta", "gemini-3.1-flash-image", "GEMINI_API_KEY"},
    {"OpenAI-compatible images", "openai", "https://api.openai.com/v1", "", "OPENAI_API_KEY"},
};
const Preset kMeshPresets[] = {{"Tripo", "tripo", "https://api.tripo3d.ai/v2/openapi", "", "TRIPO_API_KEY"}};

std::map<std::string, std::string> g_testResult;

void roleEditor(App& app, const char* role, const char* title, const char* what, const Preset* presets, int presetCount, bool compact) {
    Endpoint& e = app.config.role(role);
    ImGui::PushID(role);
    ImGui::Spacing();
    ImGui::Text("%s", title);
    note(what);
    ImGui::SetNextItemWidth(-1);
    std::string current = e.configured() ? "Custom service" : "Choose a service...";
    for (int i = 0; i < presetCount; ++i)
        if (e.configured() && e.api == presets[i].api && e.url == presets[i].url && presets[i].url[0]) current = presets[i].label;
    if (ImGui::BeginCombo("##preset", current.c_str())) {
        for (int i = 0; i < presetCount; ++i)
            if (ImGui::Selectable(presets[i].label)) { e.api = presets[i].api; e.url = presets[i].url; e.model = presets[i].model; e.keyEnv = presets[i].keyEnv; }
        if (ImGui::Selectable("Not used (clear)")) e = Endpoint{};
        ImGui::EndCombo();
    }
    const float labelW = 92 * ImGui::GetIO().FontGlobalScale * (ImGui::GetFontSize() / 17.f);
    auto field = [&](const char* label, std::string& value, const char* hint) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kSoft, "%s", label);
        ImGui::SameLine(labelW);
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint((std::string("##") + label).c_str(), hint, &value);
    };
    // the technical fields: always shown in the advanced view, folded away in the simple one
    if (!compact || ImGui::TreeNode("More (format, address, model)")) {
        const bool cli = e.api == "cli";
        field("Format", e.api, "anthropic, openai, cli, gemini, tripo");
        if (cli) field("Command", e.url, "the command to run, for example: gemini -p \"...\"");
        else field("Address", e.url, "https://...");
        field("Model", e.model, cli ? "optional: replaces {model} in the command" : "model name, as the service calls it");
        field("Key name", e.keyEnv, cli ? "leave empty: the tool signs in by itself" : "name of the key, for example OFFICE_LLM_KEY");
        if (cli) note("This command runs once for every request. The request goes to its standard input and what it prints is the answer. Run it once in a terminal first, to sign in.");
        if (compact) ImGui::TreePop();
    } else if (e.configured()) {
        note("Now: " + e.api + (e.model.empty() ? "" : ", " + e.model));
    }
    if (!e.keyEnv.empty()) {
        static std::map<std::string, std::string> typed;
        std::string& k = typed[role];
        bool has = !app.config.key(e).empty();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kSoft, "Key");
        ImGui::SameLine(labelW);
        ImGui::SetNextItemWidth(-90 * (ImGui::GetFontSize() / 17.f));
        ImGui::InputTextWithHint("##key", has ? "a key is saved (type to replace)" : "paste the key here", &k, ImGuiInputTextFlags_Password);
        ImGui::SameLine();
        if (ImGui::Button("Save key") && !k.empty()) { app.config.setKey(e.keyEnv, k); k.clear(); app.notify("Key saved in config/keys.json on this PC."); }
    }
    bool testing = running(app.testTask);
    if (ImGui::Button("Test") && !testing) {
        g_testResult[role] = "testing...";
        app.testTask = std::make_unique<Task>();
        Task* task = app.testTask.get();
        task->running = true;
        Config cfg = app.config;
        std::string r = role;
        task->thread = std::thread([&app, task, cfg, r] {
            std::string result = testRole(cfg, r);
            app.postToMain([task, r, result] { g_testResult[r] = result; task->running = false; });
        });
    }
    ImGui::SameLine();
    std::string status = g_testResult.count(role) ? g_testResult[role] : (e.configured() ? "set, not tested yet" : "not set");
    note(status);
    ImGui::Separator();
    ImGui::PopID();
}

void drawSettingsRows(App& app, bool compact) {
    roleEditor(app, "llm", "Language model", compact ? "Plans the motions and their changes. Pick your service, paste its key, press Test." : "Plans the motions and their changes as Blender commands. Any Anthropic-format or OpenAI-compatible service works.", kLlmPresets, 9, compact);
    roleEditor(app, "mesh", "3D service", "Builds the 3D model for a new character.", kMeshPresets, 1, compact);
    if (!compact || ImGui::CollapsingHeader("Optional services")) {
        roleEditor(app, "image", "Image model (optional)", "Paints a concept picture first. Without it the 3D service works from the text.", kImagePresets, 2, compact);
        roleEditor(app, "vision", "Vision model (optional)", "Looks at a reference video. Leave empty to use the language model, if it accepts pictures. A command-line tool cannot do this job.", kLlmPresets, 6, compact);
    }
}

void drawSettingsPanel(App& app) {
    heading("AI SERVICES");
    note("Each row is one job in the app. Change the service, the model or the key here at any time. Nothing is built into the exe.");
    drawSettingsRows(app, false);

    ImGui::Spacing();
    ImGui::Text("Blender");
    std::string found = findBlender(app.config);
    note(found.empty() ? "Not found. Put a portable Blender in tools/blender, or give the path to blender.exe." : "Found: " + found);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##blender", "path to blender.exe (optional)", &app.config.blenderPath);
    ImGui::Spacing();
    if (primaryButton("Save settings", true, ImVec2(-1, 0))) {
        std::string err;
        app.notify(app.config.save(&err) ? "Settings saved in config/providers.json." : err);
    }
    note("Keys are kept in config/keys.json on this PC only. That file is not part of the source zip. A key can also come from an environment variable with the same name.");
    heading("ABOUT");
    note("Plush Studio 1.0. Data folder: " + app.root);
}

}  // namespace px
