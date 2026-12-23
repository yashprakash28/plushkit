// Small pieces shared by the simple view (ui_simple.cpp) and the advanced panels (ui_panels.cpp).
#pragma once
#include <memory>
#include <string>
#include "imgui.h"
#include "app.h"

namespace px {

bool primaryButton(const char* label, bool enabled = true, ImVec2 size = ImVec2(0, 0));
void heading(const char* text);
void note(const std::string& text);
void errorText(const std::string& text);
bool running(const std::unique_ptr<Task>& t);
void taskProgress(const std::unique_ptr<Task>& t, bool showLog);
std::string engineLabel(const std::string& key);
// Runs one motion engine. Reads the reference video first when there is one.
MotionResult runEngine(App& app, const Config& cfg, const Rig& rig, const std::string& engine, MotionRequest req, const std::string& videoPath,
                       const SheetRenderer& sheet, const Step& step, const std::atomic<bool>* cancel);
std::shared_ptr<ClipEntry> toEntry(MotionResult& r, const std::string& prompt);
unsigned textureFromBytes(Renderer& r, const std::string& bytes);  // app.cpp

struct Preset {
    const char* label; const char* api; const char* url; const char* model; const char* keyEnv;
};
// The Settings rows. `compact` folds the technical fields away.
void drawSettingsRows(App& app, bool compact);

void drawSimplePanel(App& app);  // the default right-hand panel
void drawDialogs(App& app);      // New character, Settings, delete confirmation

}  // namespace px
