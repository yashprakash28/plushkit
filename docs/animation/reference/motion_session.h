// Reference logic for docs/animation/PLAN.md. Not compiled into the app yet: move it to app/src/motion_session.h/.cpp.
// Pure C++17 + nlohmann/json: no Windows, no OpenGL, so it can be unit tested anywhere.
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "json.hpp"
#include "rig.h"

namespace px {
using json = nlohmann::json;

inline double timeOf(const json& c) { return c.contains("t") && c["t"].is_number() ? c["t"].get<double>() : 0.0; }
inline bool isMeta(const std::string& k) { return k == "op" || k == "t" || k == "ease" || k == "id" || k == "part" || k == "seed"; }

// Gives every command an id, a part and (for noise) a fixed seed. Safe to call again: it only fills gaps.
// For clips made before parts existed the seed is the old list position, so they re-bake exactly as saved.
inline void migratePlan(json& plan) {
    json& cmds = plan["commands"];
    std::vector<size_t> order(cmds.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return timeOf(cmds[a]) < timeOf(cmds[b]); });
    int next = plan.value("next_id", 1);
    for (size_t n = 0; n < order.size(); ++n) {
        json& c = cmds[order[n]];
        if (!c.contains("id")) c["id"] = "c" + std::to_string(next++);
        std::string op = c.value("op", std::string());
        if (!c.contains("part")) c["part"] = op == "face" ? "face" : op == "hand" ? "hands" : op == "foot" ? "feet" : op == "noise" ? "drift" : "posture";
        if (op == "noise" && !c.contains("seed")) c["seed"] = (int)n;
    }
    plan["next_id"] = next;
}

// Applies the model's edits. On any problem `plan` is left untouched and the problems go back to the model.
inline std::vector<std::string> applyEdits(json& plan, const json& reply, std::set<std::string>& touched) {
    std::vector<std::string> bad;
    json out = plan;
    json& cmds = out["commands"];
    auto find = [&](const std::string& id) { for (size_t i = 0; i < cmds.size(); ++i) if (cmds[i].value("id", std::string()) == id) return (int)i; return -1; };
    auto list = [&](const char* key) { if (!reply.contains(key)) return json::array(); if (reply[key].is_array()) return reply[key]; bad.push_back(std::string("'") + key + "' must be a list"); return json::array(); };
    for (auto& e : list("edit")) {
        if (!e.is_object() || !e.contains("id") || !e["id"].is_string() || !e.contains("set") || !e["set"].is_object()) { bad.push_back("each edit needs 'id' and 'set'"); continue; }
        int i = find(e["id"]);
        if (i < 0) { bad.push_back("edit: no command '" + e["id"].get<std::string>() + "'"); continue; }
        touched.insert(cmds[i].value("part", std::string()));
        for (auto it = e["set"].begin(); it != e["set"].end(); ++it) {
            if (it.key() == "id" || it.key() == "op" || it.key() == "part" || it.key() == "seed") { bad.push_back("edit: '" + it.key() + "' cannot be changed"); continue; }
            if (it.key() == "bones" && it.value().is_object()) for (auto b = it.value().begin(); b != it.value().end(); ++b) cmds[i]["bones"][b.key()] = b.value();
            else cmds[i][it.key()] = it.value();
        }
    }
    for (auto& r : list("remove")) {
        int i = r.is_string() ? find(r) : -1;
        if (i < 0) { bad.push_back("remove: no command " + r.dump()); continue; }
        touched.insert(cmds[i].value("part", std::string()));
        cmds.erase(cmds.begin() + i);
    }
    int next = out.value("next_id", 1);
    for (auto c : list("add")) {
        if (!c.is_object() || !c.contains("op") || !c.contains("part") || !c["part"].is_string()) { bad.push_back("each added command needs 'op' and 'part'"); continue; }
        c["id"] = "c" + std::to_string(next);
        if (c["op"] == "noise") c["seed"] = next;
        ++next;
        touched.insert(c["part"].get<std::string>());
        cmds.push_back(c);
    }
    out["next_id"] = next;
    if (reply.contains("strength") && reply["strength"].is_object())
        for (auto it = reply["strength"].begin(); it != reply["strength"].end(); ++it) {
            bool known = false;
            for (auto& c : cmds) known |= c.value("part", std::string()) == it.key();
            if (!known || !it.value().is_number()) { bad.push_back("strength: no part '" + it.key() + "'"); continue; }
            out["strengths"][it.key()] = std::max(0.0, std::min(1.5, it.value().get<double>()));
            touched.insert(it.key());
        }
    for (const char* k : {"title", "summary", "duration", "idle", "loop", "loop_start", "beats"}) if (reply.contains(k)) out[k] = reply[k];
    if (reply.contains("parts") && reply["parts"].is_array())  // new parts are added, known ones get the new label
        for (auto& p : reply["parts"]) {
            if (!p.is_object() || !p.contains("id") || !p["id"].is_string()) { bad.push_back("each part needs 'id' and 'label'"); continue; }
            bool found = false;
            for (auto& q : out["parts"]) if (q.value("id", std::string()) == p["id"].get<std::string>()) { q = p; found = true; }
            if (!found) out["parts"].push_back(p);
        }
    if (bad.empty()) plan = std::move(out);
    return bad;
}

// Turns stored commands + part strengths into the commands Blender gets.
//   centre = what the "posture" part holds at that moment (or rest, when posture says nothing)
//   value  = posture strength * centre + part strength * (value - centre)
// So "snore 45%" shrinks the snore around the drooped head and leaves the droop alone.
inline json scaleCommands(const json& plan, const Rig& rig) {
    json cmds = plan["commands"];
    json str = plan.value("strengths", json::object());
    auto strength = [&](const std::string& p) { return str.value(p, 1.0); };
    bool plain = true;
    for (auto& s : str) plain &= std::fabs(s.get<double>() - 1.0) < 1e-6;
    if (plain) return cmds;  // 100% everywhere: byte for byte the stored commands
    const double sp = strength("posture");
    std::vector<const json*> posture;
    for (auto& c : plan["commands"]) if (c.value("part", std::string()) == "posture") posture.push_back(&c);
    std::stable_sort(posture.begin(), posture.end(), [](const json* a, const json* b) { return timeOf(*a) < timeOf(*b); });
    // the latest posture command at or before t that passes `has`; a part that starts before the posture settles uses the first one
    auto held = [&](double t, auto has) { const json* best = nullptr; for (auto* p : posture) if (has(*p) && (timeOf(*p) <= t || !best)) best = p; return best; };
    auto mix = [&](double v, double c, double s) { return sp * c + s * (v - c); };
    auto mix3 = [&](json& v, const json* c, double s) { if (v.is_array() && v.size() == 3) for (int i = 0; i < 3; ++i) if (v[i].is_number()) v[i] = mix(v[i].get<double>(), c && c->is_array() && c->size() == 3 && (*c)[i].is_number() ? (*c)[i].get<double>() : 0, s); };
    for (auto& c : cmds) {
        const std::string op = c.value("op", std::string()), part = c.value("part", std::string());
        const bool isPosture = part == "posture";
        const double s = strength(part), t = timeOf(c);
        if (op == "pose" && c.contains("bones") && c["bones"].is_object()) {
            for (auto it = c["bones"].begin(); it != c["bones"].end(); ++it) {
                const json* p = isPosture ? nullptr : held(t, [&](const json& q) { return q.value("op", std::string()) == "pose" && q.contains("bones") && q["bones"].contains(it.key()); });
                mix3(it.value(), p ? &(*p)["bones"][it.key()] : nullptr, s);
            }
        } else if (op == "hips" || op == "root" || op == "foot") {
            const json* p = isPosture ? nullptr : held(t, [&](const json& q) { return q.value("op", std::string()) == op && q.value("side", std::string()) == c.value("side", std::string()) && q.contains("offset"); });
            if (c.contains("offset")) mix3(c["offset"], p ? &(*p)["offset"] : nullptr, s);
            for (const char* k : {"turn", "pitch"}) if (c.contains(k) && c[k].is_number()) c[k] = mix(c[k].get<double>(), p ? p->value(k, 0.0) : 0.0, s);
        } else if (op == "hand" && c.contains("target") && c["target"].is_array() && c["target"].size() == 3) {
            const Vec3 h = rig.rest[c.value("side", std::string("L")) == "R" ? HAND_R : HAND_L];
            const double rest[3] = {h.x, h.y, h.z};
            for (int i = 0; i < 3; ++i) if (c["target"][i].is_number()) c["target"][i] = rest[i] + s * (c["target"][i].get<double>() - rest[i]);
        } else if (op == "noise") {
            c["strength"] = c.value("strength", 2.0) * s;
        } else if (op == "face") {
            if (isPosture) continue;  // the posture slider moves the body only: at 50% a sleeper must not half open its eyes
            const json* p = held(t, [](const json& q) { return q.value("op", std::string()) == "face"; });
            std::set<std::string> names;
            for (auto it = c.begin(); it != c.end(); ++it) if (!isMeta(it.key())) names.insert(it.key());
            if (p) for (auto it = p->begin(); it != p->end(); ++it) if (!isMeta(it.key())) names.insert(it.key());
            for (auto& n : names) {
                int i = controlByName(n);
                if (i < 0) continue;
                const double rest = controlDefs()[i].rest;
                const double centre = p && p->contains(n) && (*p)[n].is_number() ? (*p)[n].get<double>() - rest : 0;  // measured from rest
                const double v = c.contains(n) && c[n].is_number() ? c[n].get<double>() - rest : 0;
                c[n] = std::max((double)controlDefs()[i].lo, std::min((double)controlDefs()[i].hi, rest + centre + s * (v - centre)));
            }
        }
    }
    return cmds;
}

// What the engine calls. Face keys go through validateScript(), which rejects unknown names, so the bookkeeping
// fields must come off here. The engine also skips a face key that shares its time with an earlier one, so keys
// from different parts at the same moment are merged into one.
inline json compileCommands(const json& plan, const Rig& rig) {
    json in = scaleCommands(plan, rig), out = json::array();
    std::map<long, size_t> faceAt;
    for (auto& c : in) {
        if (c.value("op", std::string()) != "face") { out.push_back(c); continue; }
        for (const char* k : {"id", "part", "seed"}) c.erase(k);
        long key = std::lround(timeOf(c) * 1000);
        auto it = faceAt.find(key);
        if (it == faceAt.end()) { faceAt[key] = out.size(); out.push_back(c); }
        else for (auto v = c.begin(); v != c.end(); ++v) out[it->second][v.key()] = v.value();
    }
    // the engine reads face keys in list order and ignores any that go back in time: keep everything sorted
    std::stable_sort(out.begin(), out.end(), [](const json& a, const json& b) { return timeOf(a) < timeOf(b); });
    return out;
}

// ---- looping ---------------------------------------------------------------------------------
// Time inside a clip that plays 0..end once and then repeats loopStart..end. loopStart 0 = today's behaviour.
inline float loopTime(float t, float duration, float loopStart) {
    if (duration <= 0 || t < duration) return t;
    float span = duration - loopStart;
    return span > 1e-3f ? loopStart + std::fmod(t - loopStart, span) : duration;
}
// Eases the last `seconds` of the clip into the loop's first frame so the repeat has no jump.
inline void closeLoop(std::vector<Pose>& frames, float fps, float loopStart, float seconds = .4f) {
    if (frames.size() < 3) return;
    const int last = (int)frames.size() - 1, first = std::max(0, std::min(last - 1, (int)std::lround(loopStart * fps)));
    const int n = std::min(last - first, (int)std::lround(seconds * fps));
    const Pose target = frames[first];
    for (int i = 0; i <= n && n > 0; ++i) {
        float u = (float)i / n, w = u * u * (3 - 2 * u);
        for (int b = 0; b < BONE_COUNT; ++b) frames[last - n + i][b] = blend(frames[last - n + i][b], target[b], w);
    }
}
}  // namespace px
