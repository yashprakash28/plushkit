// Small pieces the panels share.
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
unsigned textureFromBytes(Renderer& r, const std::string& bytes);  // app.cpp

struct Preset {
    const char* label; const char* api; const char* url; const char* model; const char* keyEnv;
};
// The Settings rows. `compact` folds the technical fields away.
void drawSettingsRows(App& app, bool compact);

void drawDialogs(App& app);      // New character, Settings, delete confirmation (ui_simple.cpp)

}  // namespace px
