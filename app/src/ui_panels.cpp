// The four panels on the right: Animate, Create, Compare, Settings.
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

const char* kEngineNames[] = {"Auto", "Direct generation: the AI writes the motion", "AI drives Blender", "Motion model (text-to-motion service)", "Built-in motions (no AI)"};
const char* kEngineKeys[] = {"auto", "director", "blender", "model", "offline"};
const char* kEngineShort[] = {"Auto", "AI generates directly", "AI drives a 3D tool (Blender)", "Motion model", "Built-in motion"};

std::string resolveEngine(const App& app, const std::string& engine) {
    if (engine != "auto") return engine;
    return app.config.llm.configured() && !app.config.key(app.config.llm).empty() ? "director" : (app.config.llm.configured() && app.config.llm.keyEnv.empty() ? "director" : "offline");
}

std::string engineLabel(const std::string& key) {
    for (int i = 0; i < 5; ++i)
        if (key == kEngineKeys[i]) return kEngineShort[i];
    if (key == "built-in") return "Built-in motion";
    if (key == "motion-model") return "Motion model";
    return key;
}

MotionResult runEngine(App& app, const Config& cfg, const Rig& rig, const std::string& engine, MotionRequest req, const std::string& videoPath,
                       const SheetRenderer& sheet, const Step& step, const std::atomic<bool>* cancel) {
    if (!videoPath.empty() && (engine == "director" || engine == "blender")) {
        if (step) step(.02f, "reading the reference video");
        std::string err;
        if (!extractVideoFrames(videoPath, 8, req.videoFrames, &req.videoSeconds, &err)) {
            MotionResult r;
            r.engine = engine;
            r.error = "could not read the video: " + err;
            return r;
        }
    }
    if (engine == "director") return motionDirector(cfg, app.bank, rig, req, sheet, step, cancel);
    if (engine == "blender") return motionBlender(cfg, app.bank, rig, req, sheet, step, cancel);
    if (engine == "model") return motionModel(cfg, rig, req, step, cancel);
    return motionOffline(app.bank, rig, req.prompt);
}

std::shared_ptr<ClipEntry> toEntry(MotionResult& r, const std::string& prompt) {
    auto e = std::make_shared<ClipEntry>();
    e->clip = std::move(r.clip);
    e->engine = e->clip.engine.empty() ? r.engine : e->clip.engine;
    e->prompt = prompt;
    e->seconds = r.seconds;
    e->log = r.log;
    return e;
}

// ============================================================================================
void drawAnimatePanel(App& app) {
    static std::string prompt = "bored and slightly sulky";
    static int engine = 0;
    static bool review = false;
    static std::string videoPath;
    std::string& lastError = app.motionError;
    if (!app.character) { note("Pick a character in the library on the left, or create one in the Create tab."); return; }

    heading("WHAT SHOULD IT DO?");
    ImGui::InputTextMultiline("##prompt", &prompt, ImVec2(-1, ImGui::GetTextLineHeight() * 4.2f));
    const char* examples[] = {"bored and slightly sulky", "a welcoming motion, as if full after a big meal", "a slow, sleepy welcoming motion",
                              "so happy to see you", "scared of thunder", "does a little dance"};
    float lineW = 0, avail = ImGui::GetContentRegionAvail().x;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
    for (int i = 0; i < 6; ++i) {
        std::string label = std::string(examples[i]).substr(0, 26) + (std::string(examples[i]).size() > 26 ? "..." : "");
        float w = ImGui::CalcTextSize(label.c_str()).x + 16 + ImGui::GetStyle().ItemSpacing.x;
        if (i && lineW + w < avail) ImGui::SameLine(); else lineW = 0;
        lineW += w;
        if (ImGui::Button(label.c_str())) prompt = examples[i];
    }
    ImGui::PopStyleVar();

    heading("HOW");
    ImGui::SetNextItemWidth(-1);
    ImGui::Combo("##engine", &engine, kEngineNames, 5);
    std::string resolved = resolveEngine(app, kEngineKeys[engine]);
    if (engine == 0) note(resolved == "director" ? "Auto: a language model is connected, so it will write the motion."
                                                 : "Auto: no language model is connected, so this uses the built-in motions matched by keyword. Connect one in Settings for free-form prompts.");
    if (resolved == "blender") note(findBlender(app.config).empty() ? "Blender was not found. Put a portable Blender in tools/blender." : "The language model sends commands to Blender, which keyframes, solves IK and bakes. Takes longer.");
    if (resolved == "model" && !app.config.motion.configured()) note("No motion model is connected. Add one in Settings.");
    if (resolved == "director") {
        ImGui::Checkbox("Let a vision model check the result and fix it (slower)", &review);
    }
    if (resolved == "director" || resolved == "blender") {
        if (ImGui::Button(videoPath.empty() ? "Add a reference video..." : "Change video...")) {
            std::string f = openFileDialog(app.window, L"Video\0*.mp4;*.mov;*.m4v;*.wmv;*.avi\0All files\0*.*\0");
            if (!f.empty()) videoPath = f;
        }
        if (!videoPath.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("Remove")) videoPath.clear();
            note("Video: " + fs::path(widen(videoPath)).filename().u8string() + ". 8 frames are sent to the vision model.");
        }
    }

    bool busy = running(app.motionTask);
    bool autoGo = false;
    if (!app.autoAnimate.empty() && !busy) {
        prompt = app.autoAnimate; app.autoAnimate.clear();
        for (int i = 0; i < 5; ++i) if (app.autoEngine == kEngineKeys[i]) engine = i;
        resolved = resolveEngine(app, kEngineKeys[engine]);
        review = app.autoReview; videoPath = app.autoVideo;
        autoGo = true;
    }
    if (primaryButton(busy ? "Working..." : "Animate", !busy && !prompt.empty(), ImVec2(-1, 0)) || autoGo)
        app.startMotion(prompt, resolved, review, videoPath);
    if (busy) {
        taskProgress(app.motionTask, false);
        if (ImGui::Button("Cancel")) app.motionTask->cancel = true;
    }
    if (!lastError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(.7f, .15f, .1f, 1));
        ImGui::TextWrapped("%s", lastError.c_str());
        ImGui::PopStyleColor();
    }

    if (ImGui::Button("Import a motion file (.bvh)...")) {
        std::string f = openFileDialog(app.window, L"BVH motion\0*.bvh\0");
        if (!f.empty()) {
            auto e = std::make_shared<ClipEntry>();
            std::string err;
            if (!retargetBvh(readFile(f), app.character->rig, e->clip, &err)) lastError = "Could not use this motion file: " + err;
            else {
                e->engine = "motion-model";
                e->prompt = fs::path(widen(f)).stem().u8string();
                e->clip.name = e->prompt; e->clip.engine = e->engine; e->clip.prompt = e->prompt;
                e->log.push_back("imported from a BVH file and retargeted from a human skeleton to the plush");
                app.history.push_back(e);
                app.selectedClip = (int)app.history.size() - 1;
                app.saveClip(*e);
                app.comparing = false;
                app.play(e);
            }
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Motion from any text-to-motion or video-to-motion model, or motion capture.\nHuman skeletons are fitted onto the plush automatically.");

    heading("MOTIONS FOR THIS CHARACTER");
    if (app.history.empty()) note("Nothing yet. Motions you make are kept here and saved with the character.");
    for (int i = (int)app.history.size() - 1; i >= 0; --i) {
        ClipEntry& e = *app.history[i];
        ImGui::PushID(i);
        char line[256];
        char made[48] = "";
        if (e.seconds >= .05) std::snprintf(made, sizeof made, ", made in %.1f s", e.seconds);
        std::snprintf(line, sizeof line, "%s\n%s, %.1f s long%s", e.prompt.empty() ? e.clip.name.c_str() : e.prompt.substr(0, 60).c_str(),
                      engineLabel(e.engine).c_str(), e.clip.duration(), made);
        if (ImGui::Selectable(line, app.selectedClip == i, 0, ImVec2(0, ImGui::GetTextLineHeight() * 2.1f))) {
            app.selectedClip = i;
            app.comparing = false;
            app.play(app.history[i]);
        }
        ImGui::PopID();
    }
    if (app.selectedClip >= 0 && app.selectedClip < (int)app.history.size()) {
        auto entry = app.history[app.selectedClip];
        if (ImGui::Button("Replay")) { app.comparing = false; app.play(entry); }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) app.main.player.stop();
        ImGui::SameLine();
        if (ImGui::Button("Export GLB")) {
            std::string f = saveFileDialog(app.window, L"glTF binary\0*.glb\0", L"glb", slug(app.item->name + "-" + entry->clip.name) + ".glb");
            if (!f.empty()) {
                std::string err;
                std::vector<const Clip*> clips = {&entry->clip};
                app.notify(exportGlb(*app.character, clips, f, &err) ? "Saved the model with this motion: " + f : "Export failed: " + err);
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The character and this motion in one file.\nOpens in Blender, Unity, Unreal or any glTF viewer.");
        ImGui::SameLine();
        if (ImGui::Button("Save video")) {
            std::string f = saveFileDialog(app.window, L"MP4 video\0*.mp4\0", L"mp4", slug(app.item->name + "-" + entry->clip.name) + ".mp4");
            if (!f.empty()) {
                std::string err;
                Stage temp;
                temp.entry = entry;
                temp.label = engineLabel(entry->engine);
                app.notify(app.saveVideo({&temp}, f, &err) ? "Saved " + f : "Video failed: " + err);
            }
        }
        if (ImGui::CollapsingHeader("What happened")) {
            for (auto& l : entry->log) note("- " + l);
            if (entry->log.empty()) note("No notes.");
        }
        if (ImGui::CollapsingHeader(entry->engine == "blender" ? "Blender commands" : "Motion script")) {
            std::string text = entry->clip.script.is_null() ? std::string("(this motion has no script: it came as baked frames)") : entry->clip.script.dump(1);
            ImGui::InputTextMultiline("##script", &text, ImVec2(-1, ImGui::GetTextLineHeight() * 16), ImGuiInputTextFlags_ReadOnly);
        }
    }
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
        if (!f.empty()) app.notify(exportGlb(*app.character, {}, f, &err) ? "Saved " + f : "Export failed: " + err);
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
void drawComparePanel(App& app) {
    static std::string prompt = "bored and slightly sulky";
    static bool use[4] = {true, true, true, false};  // director, blender, model, offline
    static bool review = false;
    const char* keys[4] = {"director", "blender", "model", "offline"};
    const char* labels[4] = {"Direct generation (the AI writes the motion)", "AI drives Blender", "Motion model (text-to-motion service)", "Built-in motions (no AI, baseline)"};
    if (!app.character) { note("Pick a character first."); return; }

    heading("ONE PROMPT, SEVERAL ENGINES, SIDE BY SIDE");
    note("The same character performs the same prompt with each engine, so the quality can be judged directly.");
    ImGui::InputTextMultiline("##cprompt", &prompt, ImVec2(-1, ImGui::GetTextLineHeight() * 3.2f));
    const char* examples[] = {"bored and slightly sulky", "a welcoming motion, as if full after a big meal", "a slow, sleepy welcoming motion"};
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        if (ImGui::SmallButton(examples[i])) prompt = examples[i];
        ImGui::PopID();
    }
    heading("ENGINES");
    for (int i = 0; i < 4; ++i) ImGui::Checkbox(labels[i], &use[i]);
    ImGui::Checkbox("Vision check for direct generation", &review);

    bool busy = running(app.compareTask);
    bool autoGo = false;
    if (!app.autoCompare.empty() && !busy) {
        std::string a = app.autoCompare; app.autoCompare.clear();
        size_t bar = a.find('|');
        prompt = a.substr(0, bar);
        std::string list = bar == std::string::npos ? "director,offline" : a.substr(bar + 1);
        for (int i = 0; i < 4; ++i) use[i] = list.find(keys[i]) != std::string::npos;
        autoGo = true;
    }
    int count = use[0] + use[1] + use[2] + use[3];
    if (primaryButton(busy ? "Working..." : "Run comparison", !busy && count > 0 && !prompt.empty(), ImVec2(-1, 0)) || autoGo) {
        std::vector<std::string> engines;
        for (int i = 0; i < 4; ++i) if (use[i]) engines.push_back(keys[i]);
        app.startCompare(prompt, engines, review);
    }
    if (busy) {
        taskProgress(app.compareTask, false);
        if (ImGui::Button("Cancel")) app.compareTask->cancel = true;
    }
    if (!app.compare.empty()) {
        heading("RESULT");
        for (auto& s : app.compare) {
            ImGui::Text("%s", s->label.c_str());
            note(s->note);
        }
        if (!busy) {
            if (ImGui::Button("Replay all")) {
                app.comparing = true;
                for (auto& s : app.compare)
                    if (s->entry) s->player.play(&s->entry->clip);
            }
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
            if (ImGui::Button(app.comparing ? "Back to single view" : "Show side by side")) app.comparing = !app.comparing;
        }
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
};
const Preset kImagePresets[] = {
    {"Gemini image", "gemini", "https://generativelanguage.googleapis.com/v1beta", "gemini-3.1-flash-image", "GEMINI_API_KEY"},
    {"OpenAI-compatible images", "openai", "https://api.openai.com/v1", "", "OPENAI_API_KEY"},
};
const Preset kMeshPresets[] = {{"Tripo", "tripo", "https://api.tripo3d.ai/v2/openapi", "", "TRIPO_API_KEY"}};
const Preset kMotionPresets[] = {{"BVH over HTTP", "bvh-http", "", "", "MOTION_API_KEY"}};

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
        field("Format", e.api, "anthropic, openai, gemini, tripo, bvh-http");
        field("Address", e.url, "https://...");
        field("Model", e.model, "model name, as the service calls it");
        field("Key name", e.keyEnv, "name of the key, for example OFFICE_LLM_KEY");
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
    roleEditor(app, "llm", "Language model", compact ? "Writes the motions. Pick your service, paste its key, press Test." : "Writes the motions and the Blender commands. Any Anthropic-format or OpenAI-compatible service works.", kLlmPresets, 6, compact);
    roleEditor(app, "mesh", "3D service", "Builds the 3D model for a new character.", kMeshPresets, 1, compact);
    if (!compact || ImGui::CollapsingHeader("Optional services")) {
        roleEditor(app, "image", "Image model (optional)", "Paints a concept picture first. Without it the 3D service works from the text.", kImagePresets, 2, compact);
        roleEditor(app, "vision", "Vision model (optional)", "Looks at rendered frames and at reference videos. Leave empty to use the language model, if it accepts pictures.", kLlmPresets, 6, compact);
        roleEditor(app, "motion", "Motion model (optional)", "A text-to-motion service that answers with BVH. See docs/PROVIDERS.md for the small contract.", kMotionPresets, 1, compact);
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
