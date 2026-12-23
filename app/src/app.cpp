// The studio window: start-up, the frame loop, the library sidebar and the 3D viewport.
#include <windows.h>
#include <commdlg.h>
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <algorithm>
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

// Renders the stages' clips frame by frame, side by side, into an MP4.
bool App::saveVideo(const std::vector<Stage*>& stages, const std::string& path, std::string* err) {
    if (!character || stages.empty()) { if (err) *err = "nothing to record"; return false; }
    const int n = (int)stages.size();
    const int cellW = n == 1 ? 960 : (n == 2 ? 800 : 640), cellH = n == 1 ? 960 : 800;
    const int W = cellW * n, H = cellH, fps = 30;
    float length = 0;
    for (auto* s : stages) length = std::max(length, s->entry->clip.duration());
    VideoWriter writer;
    if (!writer.open(path, W, H, fps, err)) return false;
    Target t;
    renderer.resize(t, cellW, cellH);
    std::vector<uint8_t> frame((size_t)W * H * 4);
    RenderOptions opt = options;
    opt.skeleton = false;
    Camera cam;
    const int total = (int)((length + .6f) * fps);
    for (int f = 0; f < total; ++f) {
        for (int i = 0; i < n; ++i) {
            const Clip& clip = stages[i]->entry->clip;
            Skin skin;
            character->rig.skinMatrices(clip.sample(std::min((float)f / fps, clip.duration())), skin);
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
    if (!it) { item = nullptr; character = nullptr; return; }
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
    selectedClip = -1;
    loadClips();
}

void App::play(std::shared_ptr<ClipEntry> entry) {
    if (!entry || !character) return;
    main.entry = entry;
    main.player.play(&entry->clip);
}

Picture App::renderSheet(const Rig& rig, const Clip& clip, int frames) {
    Picture out;
    if (!character || clip.frames.empty()) return out;
    const int cols = 4, rows = (frames + cols - 1) / cols, cell = 384;
    Target t;
    renderer.resize(t, cell, cell);
    std::vector<uint8_t> sheet((size_t)cols * cell * rows * cell * 4, 255);
    Camera cam;
    cam.yaw = 14; cam.pitch = 6; cam.distance = 3.3f;
    RenderOptions opt = options;
    opt.fur = false; opt.skeleton = false;
    for (int i = 0; i < frames; ++i) {
        float time = clip.duration() * (float)i / (float)std::max(1, frames - 1);
        Skin skin;
        rig.skinMatrices(clip.sample(time), skin);
        renderer.draw(t, *character, skin, cam, opt);
        std::vector<uint8_t> px = renderer.readPixels(t);
        int cx = (i % cols) * cell, cy = (i / cols) * cell;
        for (int y = 0; y < cell; ++y)
            std::copy(px.begin() + (size_t)y * cell * 4, px.begin() + (size_t)(y + 1) * cell * 4, sheet.begin() + ((size_t)(cy + y) * cols * cell + cx) * 4);
    }
    renderer.destroy(t);
    out.mime = "image/jpeg";
    stbi_write_jpg_to_func([](void* ctx, void* data, int size) { ((std::string*)ctx)->append((const char*)data, size); }, &out.bytes,
                           cols * cell, rows * cell, 4, sheet.data(), 85);
    return out;
}

SheetRenderer App::sheetService() {
    return [this](const Rig& rig, const Clip& clip, int frames) {
        auto promise = std::make_shared<std::promise<Picture>>();
        std::future<Picture> future = promise->get_future();
        const Rig* r = &rig;
        const Clip* c = &clip;
        postToMain([this, promise, r, c, frames] { promise->set_value(renderSheet(*r, *c, frames)); });
        return future.get();
    };
}

void App::saveClip(const ClipEntry& e) {
    if (!item) return;
    std::string dir = library.folder(item->id) + "/clips";
    std::error_code ec;
    fs::create_directories(fs::path(widen(dir)), ec);
    int n = 1;
    for (auto& f : fs::directory_iterator(fs::path(widen(dir)), ec)) { (void)f; ++n; }
    char num[8];
    std::snprintf(num, sizeof num, "%03d", n);
    json j = {{"name", e.clip.name}, {"engine", e.engine}, {"prompt", e.prompt}, {"idle", e.clip.idle}, {"fps", e.clip.fps},
              {"seconds", e.seconds}, {"log", e.log}, {"script", e.clip.script}};
    if (e.engine != "director" && e.engine != "built-in") {  // these cannot be re-baked from the script
        json frames = json::array();
        for (auto& pose : e.clip.frames) {
            json row = json::array();
            for (auto& b : pose) for (float v : {b.t.x, b.t.y, b.t.z, b.r.x, b.r.y, b.r.z, b.r.w, b.s.x, b.s.y, b.s.z}) row.push_back(std::round(v * 1e5f) / 1e5f);
            frames.push_back(row);
        }
        j["frames"] = frames;
        j["breath"] = e.clip.breath; j["breath_rate"] = e.clip.breathRate;
    }
    writeFile(dir + "/" + num + "-" + slug(e.prompt.empty() ? e.clip.name : e.prompt) + ".json", j.dump());
}

void App::loadClips() {
    if (!item || !character) return;
    std::string dir = library.folder(item->id) + "/clips";
    std::error_code ec;
    std::vector<std::string> files;
    for (auto& f : fs::directory_iterator(fs::path(widen(dir)), ec))
        if (f.path().extension() == ".json") files.push_back(narrow(f.path().wstring()));
    std::sort(files.begin(), files.end());
    for (auto& file : files) {
        json j = json::parse(readFile(file), nullptr, false);
        if (!j.is_object()) continue;
        auto e = std::make_shared<ClipEntry>();
        e->engine = j.value("engine", std::string());
        e->prompt = j.value("prompt", std::string());
        e->seconds = j.value("seconds", 0.0);
        if (j.contains("log")) for (auto& l : j["log"]) e->log.push_back(l.get<std::string>());
        if (j.contains("frames") && j["frames"].is_array() && !j["frames"].empty()) {
            for (auto& row : j["frames"]) {
                if (row.size() != BONE_COUNT * 10) continue;
                Pose pose;
                for (int b = 0; b < BONE_COUNT; ++b) {
                    auto v = [&](int k) { return row[b * 10 + k].get<float>(); };
                    pose[b].t = {v(0), v(1), v(2)}; pose[b].r = {v(3), v(4), v(5), v(6)}; pose[b].s = {v(7), v(8), v(9)};
                }
                e->clip.frames.push_back(pose);
            }
            e->clip.fps = j.value("fps", 30.f);
            if (j.contains("breath")) e->clip.breath = j["breath"].get<std::vector<float>>();
            if (j.contains("breath_rate")) e->clip.breathRate = j["breath_rate"].get<std::vector<float>>();
            e->clip.script = j.value("script", json());
        } else {
            ScriptCheck c = validateScript(j.value("script", json::object()));
            if (!c.problems.empty()) continue;
            e->clip = bakeScript(character->rig, c.clean);
        }
        if (e->clip.frames.empty()) continue;
        e->clip.name = j.value("name", std::string("motion"));
        e->clip.idle = j.value("idle", std::string("neutral"));
        e->clip.engine = e->engine; e->clip.prompt = e->prompt;
        history.push_back(e);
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
    if (app.comparing && !app.compare.empty()) {
        float cw = width / (float)app.compare.size();
        for (size_t i = 0; i < app.compare.size(); ++i) {
            Stage& s = *app.compare[i];
            ImVec2 p(x + cw * (float)i, 0);
            ImGui::PushID((int)i);
            drawStage(app, s, p, ImVec2(cw, height), dt, false);
            ImGui::PopID();
            if (i) dl->AddLine(p, ImVec2(p.x, height), IM_COL32(221, 211, 200, 255), 1);
            const float top = app.advanced ? pad + ImGui::GetFontSize() * 2.2f : pad;  // below the view switches, when they show
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 1.15f, ImVec2(p.x + pad, top), ink, s.label.c_str());
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(p.x + pad, top + ImGui::GetFontSize() * 1.5f), soft, s.note.c_str(), nullptr, cw - pad * 2);
        }
    } else {
        drawStage(app, app.main, ImVec2(x, 0), ImVec2(width, height), dt, false);
        if (app.character) {
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 1.25f, ImVec2(x + pad, pad), ink, app.item->name.c_str());
            const Clip* c = app.main.player.current();
            std::string line;
            if (app.main.entry && c == &app.main.entry->clip) {
                char t[64];
                std::snprintf(t, sizeof t, "  %.1f / %.1f s", std::min(app.main.player.time(), c->duration()), c->duration());
                line = "Playing: " + c->name + " (" + app.main.entry->engine + ")" + t;
            } else if (c) line = "Idle: " + c->idle;
            dl->AddText(ImVec2(x + pad, pad + ImGui::GetFontSize() * 1.6f), soft, line.c_str());
            dl->AddText(ImVec2(x + pad, height - pad - ImGui::GetFontSize()), soft, "Drag to turn, scroll to zoom, double-click to reset");
        } else {
            const char* msg = "Pick a character from the library, or create a new one.";
            ImVec2 ts = ImGui::CalcTextSize(msg);
            dl->AddText(ImVec2(x + (width - ts.x) * .5f, height * .5f), soft, msg);
        }
    }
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
        ImVec2 p(x + (width - ts.x) * .5f - 14, height - ts.y - 70);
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
    // Self-test options: --uishot out.png [--tab 0..3] [--frames N] [--select id] [--animate "prompt"] [--engine key]
    //   [--create species:bear|file:x.glb|ai:prompt] [--compare "prompt|director,offline"] [--wait seconds]
    std::map<std::string, std::string> arg;
    for (int i = 1; i < argc; ++i) {
        std::string k = argv[i];
        if (k.rfind("--", 0) == 0) { if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) arg[k] = argv[++i]; else arg[k] = "1"; }
    }
    const bool selfTest = arg.count("--uishot") > 0;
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
    if (fs::exists("C:/Windows/Fonts/segoeui.ttf")) io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf", fontSize);
    else { ImFontConfig fc; fc.SizePixels = std::round(13 * sx); io.Fonts->AddFontDefault(&fc); }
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
        writeFile(arg["--dump-prompt"] + "/director_prompt.txt", directorSystemPrompt(app.bank));
        writeFile(arg["--dump-prompt"] + "/blender_prompt.txt", blenderSystemPrompt(tmp.rig));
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
    app.autoAnimate = arg.count("--animate") ? arg["--animate"] : "";
    app.autoEngine = arg.count("--engine") ? arg["--engine"] : "auto";
    app.autoReview = arg.count("--review") > 0;
    app.autoVideo = arg.count("--video") ? arg["--video"] : "";
    app.autoCreate = arg.count("--create") ? arg["--create"] : "";
    app.autoCompare = arg.count("--compare") ? arg["--compare"] : "";
    if (!app.autoAnimate.empty()) wantedTab = tab = 0;
    if (!app.autoCreate.empty()) wantedTab = tab = 1;
    if (!app.autoCompare.empty()) wantedTab = tab = 2;
    if (arg.count("--yaw")) app.camera.yaw = (float)std::atof(arg["--yaw"].c_str());
    Target screen;
    int frameNo = 0, quietFrames = 0;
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
                const char* names[] = {"Animate", "Create", "Compare", "Settings"};
                for (int i = 0; i < 4; ++i) {
                    ImGuiTabItemFlags flags = wantedTab == i ? ImGuiTabItemFlags_SetSelected : 0;
                    if (ImGui::BeginTabItem(names[i], nullptr, flags)) {
                        tab = i;
                        ImGui::BeginChild("content", ImVec2(0, 0), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
                        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
                        if (i == 0) drawAnimatePanel(app);
                        else if (i == 1) drawCreatePanel(app);
                        else if (i == 2) drawComparePanel(app);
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
            drawSimplePanel(app);
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
        }
        ImGui::EndChild();
        // footer: the two things that are always reachable
        ImGui::Separator();
        if (ImGui::Button("Settings")) app.showSettings = true;
        ImGui::SameLine();
        ImGui::Checkbox("Advanced", &app.advanced);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Shows every option: all four engines, the vision check, reference video,\nmotion files, the full Create and Compare screens, and view switches.");
        drawDialogs(app);
        ImGui::End();

        ImGui::Render();
        if (selfTest) {
            // draw the whole window into a picture instead of onto the (hidden) screen
            app.renderer.resize(screen, fbw, fbh);
            app.renderer.beginTarget(screen, Vec3(.94f, .90f, .86f));
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            auto busyTask = [](const std::unique_ptr<Task>& t) { return t && t->running.load(); };
            bool busy = busyTask(app.motionTask) || busyTask(app.createTask) || busyTask(app.compareTask) || busyTask(app.testTask) ||
                        !app.autoAnimate.empty() || !app.autoCreate.empty() || !app.autoCompare.empty();
            if (busy || frameNo < 20) idleSince = -1;
            else if (idleSince < 0) idleSince = glfwGetTime();
            (void)quietFrames;
            if (idleSince >= 0 && glfwGetTime() - idleSince >= waitAfter) {
                std::vector<uint8_t> px = app.renderer.readPixels(screen);
                // ImGui draws top-down into a bottom-up framebuffer: readPixels already flipped it for us
                stbi_write_png(arg["--uishot"].c_str(), fbw, fbh, 4, px.data(), fbw * 4);
                std::string e2;
                if (arg.count("--savevideo")) {
                    std::vector<Stage*> stages;
                    if (app.comparing) { for (auto& st : app.compare) if (st->entry) stages.push_back(st.get()); }
                    else if (app.main.entry) stages.push_back(&app.main);
                    bool ok = app.saveVideo(stages, arg["--savevideo"], &e2);
                    std::printf("video: %s %s\n", ok ? "saved" : "FAILED", e2.c_str());
                }
                if (arg.count("--exportglb") && app.character && app.main.entry) {
                    std::vector<const Clip*> clips = {&app.main.entry->clip};
                    bool ok = exportGlb(*app.character, clips, arg["--exportglb"], &e2);
                    std::printf("glb: %s %s\n", ok ? "saved" : "FAILED", e2.c_str());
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
    for (auto* t : {&app.motionTask, &app.createTask, &app.compareTask, &app.testTask})
        if (*t) (*t)->cancel = true;
    app.motionTask.reset(); app.createTask.reset(); app.compareTask.reset(); app.testTask.reset();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(app.window);
    glfwTerminate();
    return 0;
}
