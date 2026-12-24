// The studio window: start-up, the frame loop, the library sidebar and the 3D viewport.
#include <windows.h>
#include <commdlg.h>
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include "app.h"
#include "ui.h"
#include "http.h"

namespace fs = std::filesystem;
using namespace px;

namespace px {

// ---- file dialogs -------------------------------------------------------------------------
std::string openFileDialog(GLFWwindow* w, const wchar_t* filter) {
    wchar_t file[1024] = L"";
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = glfwGetWin32Window(w);
    o.lpstrFilter = filter;
    o.lpstrFile = file;
    o.nMaxFile = 1024;
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&o) ? narrow(file) : std::string();
}

std::string saveFileDialog(GLFWwindow* w, const wchar_t* filter, const wchar_t* ext, const std::string& suggested) {
    wchar_t file[1024] = L"";
    wcsncpy_s(file, widen(suggested).c_str(), _TRUNCATE);
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = glfwGetWin32Window(w);
    o.lpstrFilter = filter;
    o.lpstrFile = file;
    o.nMaxFile = 1024;
    o.lpstrDefExt = ext;
    o.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&o) ? narrow(file) : std::string();
}

unsigned textureFromBytes(Renderer& r, const std::string& bytes) {
    int w, h, n;
    uint8_t* px = stbi_load_from_memory((const uint8_t*)bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
    if (!px) return 0;
    unsigned t = r.makeTexture(px, w, h);
    stbi_image_free(px);
    return t;
}

// Renders the stages' motions frame by frame, side by side, into an MP4. They are drawn as they
// look in the app: breathing and blinking included, and a motion that repeats goes round twice.
bool App::saveVideo(const std::vector<Stage*>& stages, const std::string& path, std::string* err) {
    if (!character || stages.empty()) { if (err) *err = "nothing to record"; return false; }
    const int n = (int)stages.size();
    const int cellW = n == 1 ? 960 : (n == 2 ? 800 : 640), cellH = n == 1 ? 960 : 800;
    const int W = cellW * n, H = cellH, fps = 30;
    std::vector<Clip> clips;
    float length = 0;
    for (auto* s : stages) {
        if (!s->entry) { if (err) *err = "nothing to record"; return false; }
        clips.push_back(bakeAlive(character->rig, s->entry->clip));
        const Clip& c = clips.back();
        length = std::max(length, c.loop ? c.duration() * 2 - c.loopStart : c.duration() + .6f);
    }
    VideoWriter writer;
    if (!writer.open(path, W, H, fps, err)) return false;
    Target t;
    renderer.resize(t, cellW, cellH);
    std::vector<uint8_t> frame((size_t)W * H * 4);
    RenderOptions opt = options;
    opt.skeleton = false;
    Camera cam;
    const int total = (int)(length * fps);
    for (int f = 0; f < total; ++f) {
        for (int i = 0; i < n; ++i) {
            const Clip& clip = clips[(size_t)i];
            float time = (float)f / fps;
            time = clip.loop ? loopTime(time, clip.duration(), clip.loopStart) : std::min(time, clip.duration());
            Skin skin;
            character->rig.skinMatrices(clip.sample(time), skin);
            renderer.draw(t, *character, skin, cam, opt);
            std::vector<uint8_t> px = renderer.readPixels(t);
            for (int y = 0; y < cellH; ++y)
                std::copy(px.begin() + (size_t)y * cellW * 4, px.begin() + (size_t)(y + 1) * cellW * 4, frame.begin() + ((size_t)y * W + (size_t)i * cellW) * 4);
        }
        if (!writer.add(frame.data())) { if (err) *err = "could not write a video frame"; renderer.destroy(t); return false; }
    }
    renderer.destroy(t);
    return writer.close();
}

// ---- App ----------------------------------------------------------------------------------
void App::notify(const std::string& text) {
    toast = text;
    toastUntil = glfwGetTime() + 6;
}

const Clip* App::idleFor(const std::string& mood) {
    auto it = idles.find(mood);
    if (it != idles.end()) return &it->second;
    it = idles.find("neutral");
    return it == idles.end() ? nullptr : &it->second;
}

void App::select(LibraryItem* it) {
    if (!it) {
        main.player = Player();  // lets go of the clip it was playing before the motions are dropped
        item = nullptr; character = nullptr;
        main.entry.reset(); compare.clear(); comparing = false; history.clear(); current.reset(); draft.reset();
        return;
    }
    std::string err;
    Character* ch = library.load(*it, &err);
    if (!ch) { notify("Could not open " + it->name + ": " + err); return; }
    bool uploaded = false;
    for (auto& p : ch->parts) uploaded |= p.vao != 0;
    if (!uploaded) renderer.upload(*ch);
    item = it;
    character = ch;
    idles.clear();
    for (int i = 0; i < IDLE_COUNT; ++i)
        if (const BankMotion* m = bank.find(std::string("idle_") + IDLE_NAMES[i])) {
            Clip c = bakeScript(ch->rig, m->script);
            c.engine = "built-in";
            idles[IDLE_NAMES[i]] = std::move(c);
        }
    main.player = Player((unsigned)glfwGetTime() * 7 + 1);
    main.player.setRig(&ch->rig);
    main.player.setIdle(idleFor("neutral"));
    main.player.idleFor = [this](const std::string& mood) { return idleFor(mood); };
    main.entry.reset();
    compare.clear();
    comparing = false;
    history.clear();
    current.reset();
    draft.reset();
    motionError.clear();
    motionNote.clear();
    loadClips();
}

std::string ClipEntry::title() const {
    std::string t = jsonText(clip.script, "title");
    if (t.empty()) t = clip.name;
    return t.empty() ? (prompt.empty() ? std::string("Motion") : prompt) : t;
}

// One file per version: library/<character>/clips/NNN-name.json. A file holds the plan (so the
// motion can be changed again), the frames Blender baked (so it plays at once) and where the
// version came from.
void App::saveClip(ClipEntry& e) {
    if (!item) return;
    std::string dir = library.folder(item->id) + "/clips";
    std::error_code ec;
    fs::create_directories(fs::path(widen(dir)), ec);
    if (e.file.empty()) {
        // highest number + 1: counting files would reuse a number after one was deleted
        int highest = 0;
        for (auto& f : fs::directory_iterator(fs::path(widen(dir)), ec)) highest = std::max(highest, std::atoi(narrow(f.path().filename().wstring()).c_str()));
        char num[16];
        std::snprintf(num, sizeof num, "%03d", highest + 1);
        e.file = dir + "/" + num + "-" + slug(e.title()) + (e.version > 1 ? "-v" + std::to_string(e.version) : "") + ".json";
    }
    json changes = json::array();
    for (auto& c : e.changes) changes.push_back({c.first, c.second});
    json j = {{"format", 2}, {"name", e.clip.name}, {"engine", e.engine}, {"prompt", e.prompt}, {"idle", e.clip.idle}, {"fps", e.clip.fps},
              {"seconds", e.seconds}, {"log", e.log}, {"script", e.clip.script},
              {"motion_id", e.motionId}, {"version", e.version}, {"parent", e.parent}, {"request", e.request}, {"summary", e.summary},
              {"changes", changes}, {"kept", e.kept}, {"rig", e.rig}};
    json frames = json::array();
    for (auto& pose : e.baked) {
        json row = json::array();
        for (auto& b : pose) for (float v : {b.t.x, b.t.y, b.t.z, b.r.x, b.r.y, b.r.z, b.r.w, b.s.x, b.s.y, b.s.z}) row.push_back(std::round(v * 1e5f) / 1e5f);
        frames.push_back(row);
    }
    j["frames"] = frames;
    j["breath"] = e.clip.breath; j["breath_rate"] = e.clip.breathRate;
    if (!writeFile(e.file, j.dump())) notify("Could not save the motion in " + dir);
}

// Reads every saved motion of the selected character. Files from before versions existed, and
// motions made by engines this app no longer has, still open: the first as one-version motions
// that can be changed, the second to play and export.
void App::loadClips() {
    if (!item || !character) return;
    std::string dir = library.folder(item->id) + "/clips";
    std::error_code ec;
    std::vector<std::string> files;
    for (auto& f : fs::directory_iterator(fs::path(widen(dir)), ec))
        if (f.path().extension() == ".json") files.push_back(narrow(f.path().wstring()));
    std::sort(files.begin(), files.end());
    for (auto& file : files) {
        try {
            json j = json::parse(readFile(file), nullptr, false);
            if (!j.is_object()) continue;
            auto e = std::make_shared<ClipEntry>();
            e->file = file;
            std::replace(e->file.begin(), e->file.end(), '\\', '/');
            e->engine = jsonText(j, "engine");
            e->prompt = jsonText(j, "prompt");
            e->seconds = jsonNumber(j, "seconds", 0);
            if (j.contains("log") && j["log"].is_array())
                for (auto& l : j["log"]) if (l.is_string()) e->log.push_back(l.get<std::string>());
            if (j.contains("frames") && j["frames"].is_array() && !j["frames"].empty()) {
                for (auto& row : j["frames"]) {
                    if (!row.is_array() || row.size() != BONE_COUNT * 10) continue;
                    Pose pose;
                    for (int b = 0; b < BONE_COUNT; ++b) {
                        auto v = [&](int k) { return row[(size_t)(b * 10 + k)].get<float>(); };
                        pose[b].t = {v(0), v(1), v(2)}; pose[b].r = {v(3), v(4), v(5), v(6)}; pose[b].s = {v(7), v(8), v(9)};
                    }
                    e->clip.frames.push_back(pose);
                }
                e->clip.fps = (float)jsonNumber(j, "fps", 30);
                if (j.contains("breath") && j["breath"].is_array()) e->clip.breath = j["breath"].get<std::vector<float>>();
                if (j.contains("breath_rate") && j["breath_rate"].is_array()) e->clip.breathRate = j["breath_rate"].get<std::vector<float>>();
                if (j.contains("script")) e->clip.script = j["script"];
            } else {  // a motion script from the engine that wrote key poses: bake it again
                ScriptCheck c = validateScript(j.contains("script") ? j["script"] : json::object());
                if (!c.problems.empty()) continue;
                e->clip = bakeScript(character->rig, c.clean);
            }
            if (e->clip.frames.empty()) continue;
            e->clip.name = jsonText(j, "name", "motion");
            e->clip.idle = jsonText(j, "idle", "neutral");
            e->clip.engine = e->engine; e->clip.prompt = e->prompt;
            e->clip.loop = false; e->clip.loopStart = 0;
            e->baked = e->clip.frames;
            std::string stem = narrow(fs::path(widen(file)).stem().wstring());
            e->motionId = jsonText(j, "motion_id", "file-" + stem);
            e->version = std::max(1, (int)jsonNumber(j, "version", 1));
            e->parent = std::max(0, (int)jsonNumber(j, "parent", 0));
            e->request = jsonText(j, "request", e->prompt);
            e->summary = jsonText(j, "summary");
            e->kept = jsonText(j, "kept");
            e->rig = jsonText(j, "rig");
            if (j.contains("changes") && j["changes"].is_array())
                for (auto& c : j["changes"])
                    if (c.is_array() && c.size() == 2 && c[0].is_string() && c[1].is_string()) e->changes.push_back({c[0].get<std::string>(), c[1].get<std::string>()});
            const json& plan = e->clip.script;
            e->editable = e->engine == "blender" && plan.is_object() && plan.contains("commands") && plan["commands"].is_array() && !plan["commands"].empty();
            if (e->editable) migratePlan(e->clip.script);
            setLooping(*e, e->editable && jsonFlag(e->clip.script, "loop"));
            history.push_back(e);
        } catch (const std::exception&) {
            continue;  // a damaged file must not stop the others from loading
        }
    }
}

}  // namespace px

// ---- window -------------------------------------------------------------------------------
namespace {

void applyStyle(float scale) {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsLight();
    s.WindowRounding = 0; s.FrameRounding = 6; s.GrabRounding = 6; s.PopupRounding = 8; s.ChildRounding = 8; s.TabRounding = 6;
    s.WindowPadding = ImVec2(16, 14); s.FramePadding = ImVec2(10, 7); s.ItemSpacing = ImVec2(8, 8); s.ScrollbarSize = 13;
    s.WindowBorderSize = 0; s.FrameBorderSize = 1; s.ChildBorderSize = 1;
    auto c = [](int r, int g, int b, int a = 255) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a / 255.f); };
    ImVec4* col = s.Colors;
    col[ImGuiCol_Text] = c(43, 38, 34);
    col[ImGuiCol_TextDisabled] = c(128, 116, 106);
    col[ImGuiCol_WindowBg] = c(255, 253, 250);
    col[ImGuiCol_ChildBg] = c(255, 253, 250, 0);
    col[ImGuiCol_PopupBg] = c(255, 253, 250);
    col[ImGuiCol_Border] = c(221, 211, 200);
    col[ImGuiCol_FrameBg] = c(255, 255, 255);
    col[ImGuiCol_FrameBgHovered] = c(248, 241, 233);
    col[ImGuiCol_FrameBgActive] = c(243, 233, 222);
    col[ImGuiCol_Button] = c(243, 235, 226);
    col[ImGuiCol_ButtonHovered] = c(234, 222, 209);
    col[ImGuiCol_ButtonActive] = c(222, 207, 191);
    col[ImGuiCol_Header] = c(240, 226, 212);
    col[ImGuiCol_HeaderHovered] = c(245, 234, 223);
    col[ImGuiCol_HeaderActive] = c(232, 214, 197);
    col[ImGuiCol_Tab] = c(243, 235, 226);
    col[ImGuiCol_TabHovered] = c(234, 222, 209);
    col[ImGuiCol_TabSelected] = c(255, 253, 250);
    col[ImGuiCol_TabSelectedOverline] = c(163, 71, 42);
    col[ImGuiCol_CheckMark] = c(163, 71, 42);
    col[ImGuiCol_SliderGrab] = c(163, 71, 42);
    col[ImGuiCol_PlotHistogram] = c(163, 71, 42);
    col[ImGuiCol_Separator] = c(221, 211, 200);
    col[ImGuiCol_ScrollbarBg] = c(0, 0, 0, 0);
    col[ImGuiCol_TitleBgActive] = c(240, 226, 212);
    s.ScaleAllSizes(scale);
}

unsigned loadThumbnail(App& app, const std::string& file) {
    int w, h, n;
    std::string bytes = readFile(file);
    if (bytes.empty()) return 0;
    uint8_t* px = stbi_load_from_memory((const uint8_t*)bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
    if (!px) return 0;
    unsigned t = app.renderer.makeTexture(px, w, h);
    stbi_image_free(px);
    return t;
}

// Draws the character once at rest and keeps the picture as its library thumbnail.
void makeThumbnail(App& app, LibraryItem& it) {
    it.thumbnailTried = true;
    std::string file = app.library.folder(it.id) + "/thumb.png";
    if ((it.thumbnail = loadThumbnail(app, file))) return;
    std::string err;
    Character* ch = app.library.load(it, &err);
    if (!ch) return;
    bool uploaded = false;
    for (auto& p : ch->parts) uploaded |= p.vao != 0;
    if (!uploaded) app.renderer.upload(*ch);
    Target t;
    app.renderer.resize(t, 256, 256);
    Camera cam;
    cam.yaw = 16; cam.pitch = 6; cam.distance = 2.9f; cam.target = {0, .54f, 0};
    Skin skin;
    ch->rig.skinMatrices(solvePose(ch->rig, restControls(), 0), skin);
    RenderOptions opt;
    app.renderer.draw(t, *ch, skin, cam, opt);
    std::vector<uint8_t> px = app.renderer.readPixels(t);
    stbi_write_png(file.c_str(), 256, 256, 4, px.data(), 256 * 4);
    it.thumbnail = app.renderer.makeTexture(px.data(), 256, 256);
    app.renderer.destroy(t);
}

void drawLibrary(App& app, float width, float height, int& tab) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::Begin("library", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::TextDisabled("PLUSH STUDIO");
    ImGui::Text("Library");
    ImGui::SameLine(width - 150 * ImGui::GetIO().FontGlobalScale - 16);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.64f, .28f, .165f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.72f, .33f, .2f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button("+ New character")) {
        if (app.advanced) tab = 1;  // the Create tab
        else app.showNew = true;    // the small dialog
    }
    ImGui::PopStyleColor(3);
    ImGui::Separator();
    ImGui::BeginChild("items", ImVec2(0, 0));
    const float cell = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f;
    int column = 0;
    bool madeOne = false;
    for (auto& ptr : app.library.items) {
        LibraryItem& it = *ptr;
        if (!it.thumbnailTried && !madeOne) { makeThumbnail(app, it); madeOne = true; }  // one per frame keeps the UI smooth
        ImGui::PushID(it.id.c_str());
        if (column) ImGui::SameLine();
        ImGui::BeginGroup();
        bool selected = app.item == &it;
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("pick", ImVec2(cell, cell + ImGui::GetTextLineHeight() + 6))) app.select(&it);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImU32 border = selected ? IM_COL32(163, 71, 42, 255) : (ImGui::IsItemHovered() ? IM_COL32(190, 170, 150, 255) : IM_COL32(221, 211, 200, 255));
        dl->AddRectFilled(p, ImVec2(p.x + cell, p.y + cell), IM_COL32(236, 228, 219, 255), 10);
        if (it.thumbnail) dl->AddImageRounded((ImTextureID)(intptr_t)it.thumbnail, p, ImVec2(p.x + cell, p.y + cell), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 10);
        dl->AddRect(p, ImVec2(p.x + cell, p.y + cell), border, 10, 0, selected ? 3.f : 1.f);
        std::string label = it.name;
        while (label.size() > 3 && ImGui::CalcTextSize(label.c_str()).x > cell - 4) label.pop_back();
        dl->AddText(ImVec2(p.x + 2, p.y + cell + 4), IM_COL32(43, 38, 34, 255), label.c_str());
        if (ImGui::BeginPopupContextItem("menu")) {
            ImGui::TextDisabled("%s", it.name.c_str());
            ImGui::Separator();
            std::error_code ec;
            if (fs::exists(fs::path(widen(app.library.folder(it.id) + "/raw.glb")), ec)) {
                static FitOptions fit;
                if (ImGui::MenuItem("Facing backwards? Flip it")) { fit.flipFront = !fit.flipFront; app.rerig(&it, fit); }
                if (ImGui::MenuItem("Facing sideways? Turn it")) { fit.quarterTurns = (fit.quarterTurns + 1) & 3; app.rerig(&it, fit); }
                ImGui::Separator();
            }
            if (ImGui::MenuItem("Export model (GLB)...")) {
                std::string err;
                Character* ch = app.library.load(it, &err);
                std::string f = ch ? saveFileDialog(app.window, L"glTF binary\0*.glb\0", L"glb", slug(it.name) + ".glb") : std::string();
                if (!f.empty()) app.notify(exportGlb(*ch, {}, f, &err) ? "Saved " + f : "Export failed: " + err);
            }
            if (ImGui::MenuItem("Delete...")) app.pendingDelete = it.id;
            ImGui::EndPopup();
        } else if (ImGui::IsItemHovered() && !it.source.empty()) {
            ImGui::SetTooltip("%s\n%s\nRight-click for more", it.name.c_str(), it.source.c_str());
        }
        ImGui::EndGroup();
        ImGui::PopID();
        column = (column + 1) % 2;
    }
    if (app.library.items.empty()) ImGui::TextWrapped("No characters yet. Press \"+ New character\".");
    ImGui::EndChild();
    ImGui::End();
}

void drawStage(App& app, Stage& stage, ImVec2 pos, ImVec2 size, float dt, bool interactive) {
    int w = std::max(16, (int)size.x), h = std::max(16, (int)size.y);
    app.renderer.resize(stage.target, w, h);
    if (app.character && !stage.failed) {
        Skin skin;
        app.character->rig.skinMatrices(stage.player.update(dt), skin);
        Camera cam = app.camera;
        float aspect = (float)w / (float)h;
        if (aspect < .8f) cam.distance *= .8f / aspect;  // a narrow column: step back so the whole character fits
        app.renderer.draw(stage.target, *app.character, skin, cam, app.options);
    } else {
        app.renderer.clear(stage.target, app.options.background);
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddImage((ImTextureID)(intptr_t)stage.target.color, pos, ImVec2(pos.x + size.x, pos.y + size.y), ImVec2(0, 1), ImVec2(1, 0));
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton(stage.label.empty() ? "stage" : stage.label.c_str(), size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    if (interactive || ImGui::IsItemHovered()) {
        ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
            app.camera.yaw -= io.MouseDelta.x * .35f;
            app.camera.pitch = clampf(app.camera.pitch + io.MouseDelta.y * .25f, -10, 70);
        }
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) app.camera.distance = clampf(app.camera.distance * (1 - io.MouseWheel * .08f), 1.4f, 7);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) app.camera = Camera{};
    }
}

void drawViewport(App& app, float x, float width, float height, float dt) {
    ImGui::SetNextWindowPos(ImVec2(x, 0));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(app.options.background.x, app.options.background.y, app.options.background.z, 1));
    ImGui::Begin("viewport", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                          ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = IM_COL32(60, 52, 46, 255), soft = IM_COL32(120, 108, 98, 255);
    const float pad = 16;
    const float timeline = timelineHeight(app);  // the strip under the character, when a motion is open
    const float stageH = height - timeline;
    if (app.comparing && !app.compare.empty()) {
        float cw = width / (float)app.compare.size();
        for (size_t i = 0; i < app.compare.size(); ++i) {
            Stage& s = *app.compare[i];
            ImVec2 p(x + cw * (float)i, 0);
            ImGui::PushID((int)i);
            drawStage(app, s, p, ImVec2(cw, stageH), dt, false);
            ImGui::PopID();
            if (i) dl->AddLine(p, ImVec2(p.x, stageH), IM_COL32(221, 211, 200, 255), 1);
            const float top = app.advanced ? pad + ImGui::GetFontSize() * 2.2f : pad;  // below the view switches, when they show
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 1.25f, ImVec2(p.x + pad, top), ink, s.label.c_str());
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + pad, top + ImGui::GetFontSize() * 1.6f), soft, s.note.c_str(), nullptr, cw - pad * 2);
        }
    } else {
        drawStage(app, app.main, ImVec2(x, 0), ImVec2(width, stageH), dt, false);
        if (app.character) {
            auto shown = app.shown();
            std::string title = shown ? shown->title() : app.item->name, line;
            if (!shown) line = "Idle, breathing and blinking";
            else if (app.busy() && app.working == "change") line = "This version keeps playing while the change is made";
            else if (app.busy() && app.working == "rig") line = "Updating for the new rig";
            else if (shown->version == 0) line = "Slider change, not kept yet";
            else if (!shown->editable) line = "Made by an earlier engine";
            else line = "Version " + std::to_string(shown->version);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 1.25f, ImVec2(x + pad, pad), ink, title.c_str());
            dl->AddText(ImVec2(x + pad, pad + ImGui::GetFontSize() * 1.6f), soft, line.c_str());
            if (!shown) dl->AddText(ImVec2(x + pad, stageH - pad - ImGui::GetFontSize()), soft, "Drag to turn, scroll to zoom, double-click to reset");
        } else {
            const char* msg = "Pick a character from the library, or create a new one.";
            ImVec2 ts = ImGui::CalcTextSize(msg);
            dl->AddText(ImVec2(x + (width - ts.x) * .5f, stageH * .5f), soft, msg);
        }
    }
    if (timeline > 0) drawTimeline(app, x, stageH, width, timeline);
    if (app.advanced) {
        // view switches, top right
        ImGui::SetCursorScreenPos(ImVec2(x + width - 250 * ImGui::GetIO().FontGlobalScale, pad - 4));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 3));
        ImGui::Checkbox("Fur", &app.options.fur);
        ImGui::SameLine();
        ImGui::Checkbox("Skeleton", &app.options.skeleton);
        ImGui::SameLine();
        bool alive = app.main.player.alive;
        if (ImGui::Checkbox("Alive", &alive)) { app.main.player.alive = alive; for (auto& s : app.compare) s->player.alive = alive; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Breathing, blinking and soft ears and tail, added on top of every motion");
        ImGui::PopStyleVar();
    }
    if (!app.toast.empty() && glfwGetTime() < app.toastUntil) {
        ImVec2 ts = ImGui::CalcTextSize(app.toast.c_str(), nullptr, false, width - 80);
        ImVec2 p(x + (width - ts.x) * .5f - 14, stageH - ts.y - 70);
        dl->AddRectFilled(p, ImVec2(p.x + ts.x + 28, p.y + ts.y + 20), IM_COL32(43, 38, 34, 235), 10);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + 14, p.y + 10), IM_COL32_WHITE, app.toast.c_str(), nullptr, width - 80);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// First start with an empty library: make the starter characters with the built-in generator.
void makeStarters(App& app) {
    app.createTask = std::make_unique<Task>();
    Task* task = app.createTask.get();
    task->running = true;
    task->set(0, "First start: making the starter characters");
    task->thread = std::thread([&app, task] {
        int n = 0;
        for (auto& name : speciesNames()) {
            CreateRequest req;
            req.species = name;
            req.name = std::string(1, (char)std::toupper(name[0])) + name.substr(1);
            req.prompt = "starter " + name;
            auto result = std::make_shared<CreateResult>(createCharacter(app.config, req, {}, &task->cancel));
            task->set((float)++n / 5.f, "First start: making the starter characters");
            app.postToMain([&app, result] {
                if (!result->ok) return;
                std::string err;
                LibraryItem* it = app.library.add(std::move(result->character), json::array(), {}, &err);
                if (it && !app.item) app.select(it);
            });
        }
        task->running = false;
    });
}

}  // namespace

int runStudio(int argc, char** argv) {
    // Self-test options, all optional:
    //   --uishot out.png      draw into a picture instead of a visible window, save it at the end and quit
    //   --do "step;step;..."  run steps one after the other (see App::runTestStep), for example
    //                         --do "animate:do snoring;change:softer snoring;shot:after.png"
    //   --select id  --advanced  --tab 0..2  --settings  --new  --yaw deg  --nofur  --wait seconds
    //   --create species:bear|file:x.glb|ai:prompt
    //   --llm-url http://127.0.0.1:port/v1 [--llm-api openai]   use a stand-in language model
    //   --dump-prompt folder  write the instructions the language model gets, and quit
    std::map<std::string, std::string> arg;
    for (int i = 1; i < argc; ++i) {
        std::string k = argv[i];
        if (k.rfind("--", 0) == 0) { if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) arg[k] = argv[++i]; else arg[k] = "1"; }
    }
    const bool selfTest = arg.count("--uishot") > 0 || arg.count("--do") > 0;
    if (!glfwInit()) { MessageBoxW(nullptr, L"Could not start the graphics system.", L"Plush Studio", MB_ICONERROR); return 1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_MAXIMIZED, selfTest ? GLFW_FALSE : GLFW_TRUE);
    if (selfTest) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    App app;
    app.window = glfwCreateWindow(1500, 900, "Plush Studio", nullptr, nullptr);
    if (!app.window) {
        MessageBoxW(nullptr, L"This PC's graphics driver does not offer OpenGL 3.3, which Plush Studio needs.\nUpdating the graphics driver usually fixes this.", L"Plush Studio", MB_ICONERROR);
        return 1;
    }
    glfwMakeContextCurrent(app.window);
    glfwSwapInterval(1);
    std::string err;
    if (!app.renderer.init(&err)) { MessageBoxW(nullptr, widen(err).c_str(), L"Plush Studio", MB_ICONERROR); return 1; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    float sx = 1, sy = 1;
    glfwGetWindowContentScale(app.window, &sx, &sy);
    const float fontSize = std::round(17 * sx);
    static const ImWchar glyphs[] = {0x0020, 0x00FF, 0x2190, 0x2193, 0};  // Latin, and the four arrows
    ImFont* font = nullptr;
    if (fs::exists("C:/Windows/Fonts/segoeui.ttf")) font = io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf", fontSize, nullptr, glyphs);
    if (!font) { ImFontConfig fc; fc.SizePixels = std::round(13 * sx); font = io.Fonts->AddFontDefault(&fc); }
    io.Fonts->Build();
    if (font && font->FindGlyphNoFallback((ImWchar)0x2192)) app.arrow = "\xE2\x86\x92";
    io.FontGlobalScale = 1;
    applyStyle(sx);
    ImGui_ImplGlfw_InitForOpenGL(app.window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    app.root = dataRoot();
    app.config.load(app.root);
    if (!app.bank.load(app.root + "/assets/motions/builtin.json", &err))
        MessageBoxW(nullptr, widen("The built-in motions could not be read (assets/motions/builtin.json). " + err).c_str(), L"Plush Studio", MB_ICONWARNING);
    // self-test: point the language model at a local stand-in server
    if (arg.count("--llm-url")) {
        app.config.llm.url = arg["--llm-url"]; app.config.llm.api = arg.count("--llm-api") ? arg["--llm-api"] : "openai";
        app.config.llm.model = "stand-in"; app.config.llm.keyEnv = "";
    }
    if (arg.count("--dump-prompt")) {
        Character tmp;
        buildPlushBody(speciesByName("bear"), tmp);
        addFace(tmp);
        writeFile(arg["--dump-prompt"] + "/create_prompt.txt", blenderSystemPrompt(tmp.rig, false));
        writeFile(arg["--dump-prompt"] + "/change_prompt.txt", blenderSystemPrompt(tmp.rig, true));
        return 0;
    }
    app.library.open(app.root);
    if (app.library.items.empty()) makeStarters(app);
    else app.select(app.library.items.front().get());

    int tab = 0, wantedTab = -1;
    if (arg.count("--tab")) wantedTab = tab = std::atoi(arg["--tab"].c_str());
    app.advanced = arg.count("--advanced") > 0 || arg.count("--tab") > 0;
    app.showSettings = arg.count("--settings") > 0;
    app.showNew = arg.count("--new") > 0;
    if (arg.count("--select")) if (LibraryItem* it = app.library.find(arg["--select"])) app.select(it);
    app.autoCreate = arg.count("--create") ? arg["--create"] : "";
    if (!app.autoCreate.empty()) wantedTab = tab = 1;
    if (arg.count("--do")) {
        std::string all = arg["--do"], step;
        for (char c : all + ";") {
            if (c != ';') { step.push_back(c); continue; }
            if (!step.empty()) app.testSteps.push_back(step);
            step.clear();
        }
    }
    if (arg.count("--yaw")) app.camera.yaw = (float)std::atof(arg["--yaw"].c_str());
    if (arg.count("--nofur")) app.options.fur = false;  // much faster where there is no graphics card
    Target screen;
    int frameNo = 0;
    const double waitAfter = arg.count("--wait") ? std::atof(arg["--wait"].c_str()) : 1.0;
    double idleSince = -1;
    double last = glfwGetTime();
    while (!glfwWindowShouldClose(app.window)) {
        glfwPollEvents();
        int fbw, fbh;
        glfwGetFramebufferSize(app.window, &fbw, &fbh);
        if (fbw == 0 || fbh == 0) { Sleep(50); continue; }  // minimised
        ++frameNo;
        for (;;) {
            std::function<void()> fn;
            {
                std::lock_guard<std::mutex> l(app.mainMutex);
                if (app.mainQueue.empty()) break;
                fn = std::move(app.mainQueue.front());
                app.mainQueue.pop_front();
            }
            fn();
        }
        double nowT = glfwGetTime();
        float dt = (float)(nowT - last);
        last = nowT;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        const float W = io.DisplaySize.x, H = io.DisplaySize.y;
        const float leftW = std::round(250 * sx), rightW = std::round(std::min(460 * sx, W * .36f));
        int before = tab;
        drawLibrary(app, leftW, H, tab);
        if (tab != before) wantedTab = tab;
        drawViewport(app, leftW, W - leftW - rightW, H, dt);

        ImGui::SetNextWindowPos(ImVec2(W - rightW, 0));
        ImGui::SetNextWindowSize(ImVec2(rightW, H));
        ImGui::Begin("panel", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
        ImGui::BeginChild("body", ImVec2(0, -footer));
        if (app.advanced) {
            if (ImGui::BeginTabBar("tabs")) {
                const char* names[] = {"Animate", "Create", "Settings"};
                for (int i = 0; i < 3; ++i) {
                    ImGuiTabItemFlags flags = wantedTab == i ? ImGuiTabItemFlags_SetSelected : 0;
                    if (ImGui::BeginTabItem(names[i], nullptr, flags)) {
                        tab = i;
                        ImGui::BeginChild("content", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
                        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
                        if (i == 0) drawAnimatePanel(app);
                        else if (i == 1) drawCreatePanel(app);
                        else drawSettingsPanel(app);
                        ImGui::PopTextWrapPos();
                        ImGui::EndChild();
                        ImGui::EndTabItem();
                    }
                }
                wantedTab = -1;
                ImGui::EndTabBar();
            }
        } else {
            ImGui::BeginChild("content", ImVec2(0, 0));
            ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
            drawAnimatePanel(app);
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
        }
        ImGui::EndChild();
        // footer: the two things that are always reachable
        ImGui::Separator();
        if (ImGui::Button("Settings")) app.showSettings = true;
        ImGui::SameLine();
        ImGui::Checkbox("Advanced", &app.advanced);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shows every option: the full Create and Settings screens,\nand switches for fur, skeleton and the alive layer.");
        drawDialogs(app);
        ImGui::End();

        ImGui::Render();
        if (selfTest) {
            // draw the whole window into a picture instead of onto the (hidden) screen
            app.renderer.resize(screen, fbw, fbh);
            app.renderer.beginTarget(screen, Vec3(.94f, .90f, .86f));
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            auto busyTask = [](const std::unique_ptr<Task>& t) { return t && t->running.load(); };
            const bool busy = busyTask(app.motionTask) || busyTask(app.createTask) || busyTask(app.testTask) || !app.autoCreate.empty();
            if (!app.testShot.empty()) {  // a picture a step asked for: this frame shows the state after that step
                std::vector<uint8_t> px = app.renderer.readPixels(screen);
                stbi_write_png(app.testShot.c_str(), fbw, fbh, 4, px.data(), fbw * 4);
                std::printf("shot: %s\n", app.testShot.c_str());
                app.testShot.clear();
            }
            if (busy || frameNo < 20) idleSince = -1;
            else if (idleSince < 0) idleSince = glfwGetTime();
            const bool settled = idleSince >= 0 && glfwGetTime() - idleSince >= .4;
            if (!app.testSteps.empty()) {
                // a step waits until the app is idle, unless it starts with "!" (such as "!cancel")
                std::string step = app.testSteps.front();
                const bool always = step[0] == '!';
                if (glfwGetTime() >= app.testWaitUntil && (always || settled)) {
                    app.testSteps.pop_front();
                    if (always) step.erase(0, 1);
                    std::printf("step: %s%s\n", step.c_str(), app.runTestStep(step) ? "" : "   (UNKNOWN STEP)");
                    std::fflush(stdout);
                    idleSince = -1;
                }
            } else if (idleSince >= 0 && glfwGetTime() - idleSince >= waitAfter && glfwGetTime() >= app.testWaitUntil) {
                if (arg.count("--uishot")) {
                    // ImGui draws top-down into a bottom-up framebuffer: readPixels already flipped it for us
                    std::vector<uint8_t> px = app.renderer.readPixels(screen);
                    stbi_write_png(arg["--uishot"].c_str(), fbw, fbh, 4, px.data(), fbw * 4);
                }
                std::fflush(stdout);
                glfwSetWindowShouldClose(app.window, 1);
            }
            glfwSwapBuffers(app.window);
            continue;
        }
        app.renderer.beginScreen(fbw, fbh, Vec3(.94f, .90f, .86f));
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(app.window);
    }
    // stop background work before the window goes away
    for (auto* t : {&app.motionTask, &app.createTask, &app.testTask})
        if (*t) (*t)->cancel = true;
    app.motionTask.reset(); app.createTask.reset(); app.testTask.reset();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(app.window);
    glfwTerminate();
    return 0;
}
