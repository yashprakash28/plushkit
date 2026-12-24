// A motion as something that can be changed: the plan behind a Blender motion, and the
// operations on it. Nothing here touches Windows, OpenGL, Blender or a language model, so all
// of it is covered by tests/animation/session_tests.cpp.
//
// A plan is the JSON kept in a clip's "script" field:
//   {"title", "summary", "idle", "duration", "loop", "loop_start",
//    "parts":     [{"id": "snore", "label": "Snore breathing"}, ...],
//    "beats":     [{"t": 0.8, "label": "Snore 1"}, ...],
//    "strengths": {"snore": 0.45},            how strongly each part plays, 1 = as written
//    "next_id":   20,
//    "commands":  [{"id": "c1", "part": "posture", "op": "pose", "t": 0.8, ...}, ...]}
// The language model writes commands and parts. The app adds "id", "seed" and "next_id".
#pragma once
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "json.hpp"
#include "rig.h"

namespace px {

using json = nlohmann::json;

// Readers that never throw, whatever a language model put in the field.
std::string jsonText(const json& j, const char* key, const std::string& fallback = {});
double jsonNumber(const json& j, const char* key, double fallback = 0);
bool jsonFlag(const json& j, const char* key, bool fallback = false);

// Checks and tidies a plan a language model just wrote. Returns what is wrong, in words the
// model can act on. An empty list means the plan is usable; it has then been migrated too.
std::vector<std::string> checkPlan(json& plan);

// Gives every command an id, a part and (for noise) a fixed seed, and lists the parts.
// Safe to call again: it only fills gaps. Plans from before parts existed keep baking exactly
// as they did, because a noise command's seed becomes its old position in the list.
void migratePlan(json& plan);

// Applies a language model's edits: {"strength", "edit", "add", "remove", "parts", ...}.
// On any problem the plan is left untouched and the problems are returned.
// `touched` receives the ids of the parts the edits changed.
std::vector<std::string> applyEdits(json& plan, const json& reply, std::set<std::string>& touched);

// The commands Blender gets: part strengths applied, bookkeeping fields removed from face
// keys, face keys that share a moment merged.
//   centre = what the "posture" part holds at that moment (rest, when posture says nothing)
//   value  = posture strength * centre + part strength * (value - centre)
json compileCommands(const json& plan, const Rig& rig);

std::string partLabel(const json& plan, const std::string& id);
double partStrength(const json& plan, const std::string& id);
// Parts in display order: (id, label).
std::vector<std::pair<std::string, std::string>> planParts(const json& plan);
// First and last moment a part has a timed command. False when it has none.
bool partSpan(const json& plan, const std::string& id, float& from, float& to);

// What differs between two versions, as (what, how) rows for the screen, such as
// ("Snore breathing", "100% -> 45%"). `kept` receives the labels of parts that did not change.
std::vector<std::pair<std::string, std::string>> describeChanges(const json& before, const json& after,
                                                                 const std::set<std::string>& touched, std::string* kept);

// ---- checking that the rest stayed the same ---------------------------------------------------
// Bones the given parts drive, in either version. Arms that follow a hand target and legs that
// follow the hips are included when the body they hang from is.
std::set<int> drivenBones(const json& before, const json& after, const std::set<std::string>& parts);
// Bones outside `expected` whose own rotation differs by more than `degrees` between two bakes
// of the same length, as text. Empty when nothing else moved, or when the lengths differ.
std::vector<std::string> unexpectedMoves(const std::vector<Pose>& a, const std::vector<Pose>& b, const std::set<int>& expected,
                                         float degrees = .5f);

// ---- looping ----------------------------------------------------------------------------------
// Time inside a clip that plays 0..duration once and then repeats loopStart..duration.
float loopTime(float t, float duration, float loopStart);
// Eases the last `seconds` of the frames into the frame at loopStart, so the repeat has no jump.
void closeLoop(std::vector<Pose>& frames, float fps, float loopStart, float seconds = .4f);

// Changes when the skeleton's joints move, so a motion baked for an older rig can be found.
std::string rigHash(const Rig& rig);

}  // namespace px
