#include "motion_session.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>

namespace px {

std::string jsonText(const json& j, const char* key, const std::string& fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : fallback;
}

double jsonNumber(const json& j, const char* key, double fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    double v = it->get<double>();
    return v == v ? v : fallback;
}

bool jsonFlag(const json& j, const char* key, bool fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    return it != j.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

namespace {

double timeOf(const json& c) { return jsonNumber(c, "t", 0); }
std::string opOf(const json& c) { return jsonText(c, "op"); }
std::string partOf(const json& c) { return jsonText(c, "part"); }
bool isBookkeeping(const std::string& k) { return k == "id" || k == "part" || k == "seed"; }
bool isFaceField(const std::string& k) { return k != "op" && k != "t" && k != "ease" && !isBookkeeping(k); }

std::string defaultLabel(const std::string& id) {
    static const std::map<std::string, std::string> known = {
        {"posture", "Body pose"}, {"face", "Face"}, {"hands", "Hands"}, {"feet", "Feet"}, {"drift", "Sway"}};
    auto it = known.find(id);
    if (it != known.end()) return it->second;
    std::string s = id;
    for (char& c : s)
        if (c == '_' || c == '-') c = ' ';
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 'a' + 'A');
    return s.empty() ? "Part" : s;
}

std::string shorten(std::string s, size_t limit) {
    if (s.size() <= limit) return s;
    s.resize(limit);
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();  // do not cut a UTF-8 character in half
    if (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0xC0) s.pop_back();
    return s;
}

std::string percent(double strength) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", (int)std::lround(strength * 100));
    return b;
}

// Makes "duration", "loop", "loop_start" and "beats" consistent with the commands.
void tidyTiming(json& plan) {
    double last = 0;
    for (auto& c : plan["commands"]) last = std::max(last, timeOf(c));
    double duration = std::max(1.0, std::min(20.0, std::max(jsonNumber(plan, "duration", 6), std::min(last, 20.0))));
    plan["duration"] = duration;
    bool loop = jsonFlag(plan, "loop", false);
    plan["loop"] = loop;
    plan["loop_start"] = loop ? std::max(0.0, std::min(duration - .5, jsonNumber(plan, "loop_start", 0))) : 0.0;
    json beats = json::array();
    if (plan.contains("beats") && plan["beats"].is_array())
        for (auto& b : plan["beats"]) {
            if (!b.is_object() || !b.contains("t") || !b["t"].is_number() || jsonText(b, "label").empty() || beats.size() >= 12) continue;
            beats.push_back({{"t", std::max(0.0, std::min(duration, timeOf(b)))}, {"label", shorten(jsonText(b, "label"), 28)}});
        }
    std::stable_sort(beats.begin(), beats.end(), [](const json& a, const json& b) { return timeOf(a) < timeOf(b); });
    plan["beats"] = beats;
}

}  // namespace

// ---- plans --------------------------------------------------------------------------------------
void migratePlan(json& plan) {
    if (!plan.is_object() || !plan.contains("commands") || !plan["commands"].is_array()) return;
    json& cmds = plan["commands"];
    for (size_t i = cmds.size(); i-- > 0;)
        if (!cmds[i].is_object()) cmds.erase(cmds.begin() + (std::ptrdiff_t)i);
    std::vector<size_t> order(cmds.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return timeOf(cmds[a]) < timeOf(cmds[b]); });
    int next = std::max(1, (int)jsonNumber(plan, "next_id", 1));
    for (size_t n = 0; n < order.size(); ++n) {
        json& c = cmds[order[n]];
        const std::string op = opOf(c);
        if (jsonText(c, "id").empty()) c["id"] = "c" + std::to_string(next++);
        if (partOf(c).empty()) c["part"] = op == "face" ? "face" : op == "hand" ? "hands" : op == "foot" ? "feet" : op == "noise" ? "drift" : "posture";
        if (op == "noise" && !(c.contains("seed") && c["seed"].is_number())) c["seed"] = (int)n;
    }
    plan["next_id"] = next;

    // the parts list: the ones the plan names, then any others the commands use. Posture first.
    std::vector<std::string> used;
    for (auto& c : cmds)
        if (std::find(used.begin(), used.end(), partOf(c)) == used.end()) used.push_back(partOf(c));
    json parts = json::array();
    auto add = [&](const std::string& id, const std::string& label) {
        for (auto& p : parts)
            if (jsonText(p, "id") == id) return;
        if (std::find(used.begin(), used.end(), id) == used.end()) return;  // a part with no commands has nothing to show
        parts.push_back({{"id", id}, {"label", label.empty() ? defaultLabel(id) : shorten(label, 28)}});
    };
    if (plan.contains("parts") && plan["parts"].is_array()) {
        for (auto& p : plan["parts"])
            if (jsonText(p, "id") == "posture") add("posture", jsonText(p, "label"));
        add("posture", {});
        for (auto& p : plan["parts"]) add(jsonText(p, "id"), jsonText(p, "label"));
    }
    add("posture", {});
    for (auto& id : used) add(id, {});
    plan["parts"] = parts;

    json strengths = json::object();
    if (plan.contains("strengths") && plan["strengths"].is_object())
        for (auto& p : parts) {
            const std::string id = jsonText(p, "id");
            double v = jsonNumber(plan["strengths"], id.c_str(), 1);
            if (std::fabs(v - 1) > 1e-6) strengths[id] = std::max(0.0, std::min(1.5, v));
        }
    plan["strengths"] = strengths;
}

std::vector<std::string> checkPlan(json& plan) {
    std::vector<std::string> bad;
    if (!plan.is_object() || !plan.contains("commands") || !plan["commands"].is_array()) {
        bad.push_back("The reply must be one JSON object with a \"commands\" list.");
        return bad;
    }
    json& cmds = plan["commands"];
    if (cmds.empty()) bad.push_back("\"commands\" is empty: there is nothing to animate.");
    if (cmds.size() > 200) bad.push_back("Too many commands. The limit is 120.");
    int n = 0;
    for (auto& c : cmds) {
        ++n;
        if (!c.is_object() || opOf(c).empty()) { bad.push_back("command " + std::to_string(n) + " must be an object with an \"op\""); continue; }
        for (const char* k : {"id", "seed"}) c.erase(k);  // these are the app's to give
        if (c.contains("part") && !c["part"].is_string()) c.erase("part");
        if (c.contains("t") && !c["t"].is_number()) bad.push_back("command " + std::to_string(n) + ": \"t\" must be a number of seconds");
    }
    if (!bad.empty()) return bad;
    plan.erase("next_id");
    plan.erase("strengths");
    plan["title"] = shorten(jsonText(plan, "title", "Motion"), 60);
    plan["summary"] = shorten(jsonText(plan, "summary"), 240);
    plan["idle"] = jsonText(plan, "idle", "neutral");
    tidyTiming(plan);
    migratePlan(plan);
    return bad;
}

std::vector<std::string> applyEdits(json& plan, const json& reply, std::set<std::string>& touched) {
    std::vector<std::string> bad;
    if (!reply.is_object()) { bad.push_back("The reply must be one JSON object."); return bad; }
    json out = plan;
    json& cmds = out["commands"];
    std::set<std::string> changed;
    auto find = [&](const std::string& id) {
        for (size_t i = 0; i < cmds.size(); ++i)
            if (jsonText(cmds[i], "id") == id) return (int)i;
        return -1;
    };
    auto list = [&](const char* key) {
        if (!reply.contains(key) || reply[key].is_null()) return json::array();
        if (reply[key].is_array()) return reply[key];
        bad.push_back(std::string("\"") + key + "\" must be a list");
        return json::array();
    };
    for (auto& e : list("edit")) {
        if (!e.is_object() || jsonText(e, "id").empty() || !e.contains("set") || !e["set"].is_object()) { bad.push_back("each edit needs an \"id\" and a \"set\" object"); continue; }
        int i = find(jsonText(e, "id"));
        if (i < 0) { bad.push_back("edit: there is no command \"" + jsonText(e, "id") + "\""); continue; }
        changed.insert(partOf(cmds[(size_t)i]));
        for (auto it = e["set"].begin(); it != e["set"].end(); ++it) {
            if (it.key() == "op" || isBookkeeping(it.key())) { bad.push_back("edit: \"" + it.key() + "\" cannot be changed. Remove the command and add a new one instead."); continue; }
            if (it.key() == "t" && !it.value().is_number()) { bad.push_back("edit: \"t\" must be a number of seconds"); continue; }
            if (it.key() == "bones" && it.value().is_object() && cmds[(size_t)i].contains("bones") && cmds[(size_t)i]["bones"].is_object()) {
                for (auto b = it.value().begin(); b != it.value().end(); ++b) cmds[(size_t)i]["bones"][b.key()] = b.value();
            } else {
                cmds[(size_t)i][it.key()] = it.value();
            }
        }
    }
    for (auto& r : list("remove")) {
        int i = r.is_string() ? find(r.get<std::string>()) : -1;
        if (i < 0) { bad.push_back("remove: there is no command " + r.dump()); continue; }
        changed.insert(partOf(cmds[(size_t)i]));
        cmds.erase(cmds.begin() + i);
    }
    int next = std::max(1, (int)jsonNumber(out, "next_id", 1));
    for (auto c : list("add")) {
        if (!c.is_object() || opOf(c).empty() || partOf(c).empty()) { bad.push_back("each added command needs an \"op\" and a \"part\""); continue; }
        if (c.contains("t") && !c["t"].is_number()) { bad.push_back("add: \"t\" must be a number of seconds"); continue; }
        c["id"] = "c" + std::to_string(next);
        if (opOf(c) == "noise") c["seed"] = next;
        ++next;
        changed.insert(partOf(c));
        cmds.push_back(c);
    }
    out["next_id"] = next;

    // labels for new parts, before the list is rebuilt from the commands
    if (reply.contains("parts") && reply["parts"].is_array()) {
        if (!out.contains("parts") || !out["parts"].is_array()) out["parts"] = json::array();
        for (auto& p : reply["parts"]) {
            if (!p.is_object() || jsonText(p, "id").empty()) continue;
            bool found = false;
            for (auto& q : out["parts"])
                if (jsonText(q, "id") == jsonText(p, "id")) { if (!jsonText(p, "label").empty()) q["label"] = jsonText(p, "label"); found = true; }
            if (!found) out["parts"].push_back(p);
        }
    }
    if (reply.contains("strength") && reply["strength"].is_object()) {
        if (!out.contains("strengths") || !out["strengths"].is_object()) out["strengths"] = json::object();
        for (auto it = reply["strength"].begin(); it != reply["strength"].end(); ++it) {
            bool known = false;
            for (auto& c : cmds) known |= partOf(c) == it.key();
            if (!known) { bad.push_back("strength: there is no part \"" + it.key() + "\""); continue; }
            if (!it.value().is_number()) { bad.push_back("strength: \"" + it.key() + "\" must be a number from 0 to 1.5"); continue; }
            double v = std::max(0.0, std::min(1.5, it.value().get<double>()));
            if (std::fabs(v - jsonNumber(out["strengths"], it.key().c_str(), 1)) > 1e-6) changed.insert(it.key());
            out["strengths"][it.key()] = v;
        }
    }
    for (const char* k : {"title", "summary", "idle"})
        if (reply.contains(k) && reply[k].is_string()) out[k] = shorten(reply[k].get<std::string>(), k == std::string("summary") ? 240 : 60);
    for (const char* k : {"duration", "loop_start"})
        if (reply.contains(k) && reply[k].is_number()) out[k] = reply[k];
    if (reply.contains("loop") && reply["loop"].is_boolean()) out["loop"] = reply["loop"];
    if (reply.contains("beats") && reply["beats"].is_array()) out["beats"] = reply["beats"];
    if (cmds.empty()) bad.push_back("That would remove every command. Keep at least the posture.");
    if (!bad.empty()) return bad;
    tidyTiming(out);
    migratePlan(out);
    plan = std::move(out);
    touched.insert(changed.begin(), changed.end());
    return bad;
}

std::vector<std::pair<std::string, std::string>> planParts(const json& plan) {
    std::vector<std::pair<std::string, std::string>> out;
    if (plan.is_object() && plan.contains("parts") && plan["parts"].is_array())
        for (auto& p : plan["parts"])
            if (!jsonText(p, "id").empty()) out.push_back({jsonText(p, "id"), jsonText(p, "label", defaultLabel(jsonText(p, "id")))});
    return out;
}

std::string partLabel(const json& plan, const std::string& id) {
    for (auto& p : planParts(plan))
        if (p.first == id) return p.second;
    return defaultLabel(id);
}

double partStrength(const json& plan, const std::string& id) {
    return plan.is_object() && plan.contains("strengths") ? jsonNumber(plan["strengths"], id.c_str(), 1) : 1;
}

bool partSpan(const json& plan, const std::string& id, float& from, float& to) {
    bool any = false;
    if (!plan.is_object() || !plan.contains("commands") || !plan["commands"].is_array()) return false;
    for (auto& c : plan["commands"]) {
        if (partOf(c) != id || !c.is_object() || !c.contains("t") || !c["t"].is_number()) continue;
        float t = (float)timeOf(c);
        from = any ? std::min(from, t) : t;
        to = any ? std::max(to, t) : t;
        any = true;
    }
    return any;
}

// ---- strengths -----------------------------------------------------------------------------------
namespace {

json scaleCommands(const json& plan, const Rig& rig) {
    json cmds = plan["commands"];
    bool plain = true;
    for (auto& p : planParts(plan)) plain &= std::fabs(partStrength(plan, p.first) - 1) < 1e-6;
    if (plain) return cmds;  // 100% everywhere: exactly the stored commands
    const double sp = partStrength(plan, "posture");
    std::vector<const json*> posture;
    for (auto& c : plan["commands"])
        if (partOf(c) == "posture") posture.push_back(&c);
    std::stable_sort(posture.begin(), posture.end(), [](const json* a, const json* b) { return timeOf(*a) < timeOf(*b); });
    // The latest posture command at or before t that passes `has`. A part that starts before the
    // posture has settled uses the first one.
    auto held = [&](double t, const auto& has) {
        const json* best = nullptr;
        for (auto* p : posture)
            if (has(*p) && (timeOf(*p) <= t || !best)) best = p;
        return best;
    };
    auto mix = [&](double value, double centre, double s) { return sp * centre + s * (value - centre); };
    auto mix3 = [&](json& v, const json* centre, double s) {
        if (!v.is_array() || v.size() != 3) return;
        for (size_t i = 0; i < 3; ++i) {
            if (!v[i].is_number()) continue;
            double c = centre && centre->is_array() && centre->size() == 3 && (*centre)[i].is_number() ? (*centre)[i].get<double>() : 0;
            v[i] = mix(v[i].get<double>(), c, s);
        }
    };
    for (auto& c : cmds) {
        const std::string op = opOf(c), part = partOf(c);
        const bool isPosture = part == "posture";
        const double s = partStrength(plan, part), t = timeOf(c);
        if (op == "pose" && c.contains("bones") && c["bones"].is_object()) {
            for (auto it = c["bones"].begin(); it != c["bones"].end(); ++it) {
                const std::string bone = it.key();
                const json* p = isPosture ? nullptr : held(t, [&](const json& q) { return opOf(q) == "pose" && q.contains("bones") && q["bones"].is_object() && q["bones"].contains(bone); });
                mix3(it.value(), p ? &(*p)["bones"][bone] : nullptr, s);
            }
        } else if (op == "hips" || op == "root" || op == "foot") {
            const std::string side = jsonText(c, "side");
            const json* p = isPosture ? nullptr : held(t, [&](const json& q) { return opOf(q) == op && jsonText(q, "side") == side && q.contains("offset"); });
            if (c.contains("offset")) mix3(c["offset"], p ? &(*p)["offset"] : nullptr, s);
            for (const char* k : {"turn", "pitch"})
                if (c.contains(k) && c[k].is_number()) c[k] = mix(c[k].get<double>(), p ? jsonNumber(*p, k, 0) : 0, s);
        } else if (op == "hand" && c.contains("target") && c["target"].is_array() && c["target"].size() == 3) {
            // a reach shrinks toward the resting hand
            const Vec3 h = rig.rest[jsonText(c, "side", "L") == "R" ? HAND_R : HAND_L];
            const double rest[3] = {h.x, h.y, h.z};
            for (size_t i = 0; i < 3; ++i)
                if (c["target"][i].is_number()) c["target"][i] = rest[i] + s * (c["target"][i].get<double>() - rest[i]);
        } else if (op == "noise") {
            c["strength"] = jsonNumber(c, "strength", 2) * s;
        } else if (op == "face") {
            if (isPosture) continue;  // the posture slider moves the body only: at 50% a sleeper must not half open its eyes
            const json* p = held(t, [](const json& q) { return opOf(q) == "face"; });
            std::set<std::string> names;
            for (auto it = c.begin(); it != c.end(); ++it)
                if (isFaceField(it.key())) names.insert(it.key());
            if (p)
                for (auto it = p->begin(); it != p->end(); ++it)
                    if (isFaceField(it.key())) names.insert(it.key());
            for (auto& name : names) {
                int i = controlByName(name);
                if (i < 0) continue;  // an unknown control is reported later, by the face check
                const ControlDef& d = controlDefs()[(size_t)i];
                // a face key is a complete face: what it leaves out is at rest. Measure from rest.
                const double centre = p ? jsonNumber(*p, name.c_str(), d.rest) - d.rest : 0;
                const double value = jsonNumber(c, name.c_str(), d.rest) - d.rest;
                c[name] = std::max((double)d.lo, std::min((double)d.hi, d.rest + centre + s * (value - centre)));
            }
        }
    }
    return cmds;
}

}  // namespace

json compileCommands(const json& plan, const Rig& rig) {
    json out = json::array();
    if (!plan.is_object() || !plan.contains("commands") || !plan["commands"].is_array()) return out;
    json in = scaleCommands(plan, rig);
    // Face keys are checked by validateScript(), which rejects names it does not know, and the
    // engine skips a face key that shares its moment with an earlier one. So the bookkeeping
    // comes off here, and keys of different parts at the same moment become one.
    std::map<long, size_t> faceAt;
    for (auto& c : in) {
        if (opOf(c) != "face") { out.push_back(c); continue; }
        for (const char* k : {"id", "part", "seed"}) c.erase(k);
        long key = std::lround(timeOf(c) * 1000);
        auto it = faceAt.find(key);
        if (it == faceAt.end()) { faceAt[key] = out.size(); out.push_back(c); }
        else
            for (auto v = c.begin(); v != c.end(); ++v) out[it->second][v.key()] = v.value();
    }
    std::stable_sort(out.begin(), out.end(), [](const json& a, const json& b) { return timeOf(a) < timeOf(b); });
    return out;
}

// ---- what changed ----------------------------------------------------------------------------------
std::vector<std::pair<std::string, std::string>> describeChanges(const json& before, const json& after,
                                                                 const std::set<std::string>& touched, std::string* kept) {
    std::vector<std::pair<std::string, std::string>> rows;
    std::set<std::string> listed;
    auto has = [](const json& plan, const std::string& id) {
        for (auto& p : planParts(plan))
            if (p.first == id) return true;
        return false;
    };
    for (auto& p : planParts(after)) {
        double a = partStrength(before, p.first), b = partStrength(after, p.first);
        if (!has(before, p.first)) { rows.push_back({p.second, "new"}); listed.insert(p.first); }
        else if (std::fabs(a - b) > 1e-6) { rows.push_back({p.second, percent(a) + " \xE2\x86\x92 " + percent(b)}); listed.insert(p.first); }
        else if (touched.count(p.first)) { rows.push_back({p.second, "changed"}); listed.insert(p.first); }
    }
    for (auto& p : planParts(before))
        if (!has(after, p.first)) rows.push_back({p.second, "removed"});
    double da = jsonNumber(before, "duration", 0), db = jsonNumber(after, "duration", 0);
    if (std::fabs(da - db) > .05) {
        char t[48];
        std::snprintf(t, sizeof t, "%.1f s \xE2\x86\x92 %.1f s", da, db);
        rows.push_back({"Length", t});
    }
    if (jsonFlag(before, "loop") != jsonFlag(after, "loop")) rows.push_back({"Repeats", jsonFlag(after, "loop") ? "now repeats" : "plays once"});
    if (kept) {
        kept->clear();
        for (auto& p : planParts(after))
            if (!listed.count(p.first)) *kept += (kept->empty() ? "" : ", ") + p.second;
    }
    return rows;
}

std::set<int> drivenBones(const json& before, const json& after, const std::set<std::string>& parts) {
    std::set<int> bones;
    bool anyHand = false;
    auto legs = [&] { for (int b : {LEG_L, SHIN_L, FOOT_L, LEG_R, SHIN_R, FOOT_R}) bones.insert(b); };
    for (const json* plan : {&before, &after}) {
        if (!plan->is_object() || !plan->contains("commands") || !(*plan)["commands"].is_array()) continue;
        for (auto& c : (*plan)["commands"]) {
            const std::string op = opOf(c);
            anyHand |= op == "hand";
            if (!parts.count(partOf(c))) continue;
            const bool right = jsonText(c, "side") == "R";
            if (op == "pose" && c.contains("bones") && c["bones"].is_object()) {
                for (auto it = c["bones"].begin(); it != c["bones"].end(); ++it) {
                    int b = boneByName(it.key());
                    if (b >= 0) bones.insert(b);
                }
            } else if (op == "hips") { bones.insert(HIPS); }
            else if (op == "root") { bones.insert(ROOT); }
            else if (op == "foot") { for (int b : {right ? LEG_R : LEG_L, right ? SHIN_R : SHIN_L, right ? FOOT_R : FOOT_L}) bones.insert(b); }
            else if (op == "hand") { for (int b : {right ? ARM_R : ARM_L, right ? FOREARM_R : FOREARM_L, right ? HAND_R : HAND_L}) bones.insert(b); }
            else if (op == "noise") { int b = boneByName(jsonText(c, "bone")); if (b >= 0) bones.insert(b); }
            else if (op == "face") { for (int b = EYE_L; b <= MOUTH_LOW; ++b) bones.insert(b); bones.insert(TAIL); }
        }
    }
    const bool body = bones.count(ROOT) || bones.count(HIPS) || bones.count(SPINE) || bones.count(CHEST);
    if (bones.count(ROOT) || bones.count(HIPS)) legs();  // the feet stay planted, so the legs follow the hips
    if (body && anyHand)                                  // an arm reaching for a point follows the body it hangs from
        for (int b : {ARM_L, FOREARM_L, HAND_L, ARM_R, FOREARM_R, HAND_R}) bones.insert(b);
    return bones;
}

std::vector<std::string> unexpectedMoves(const std::vector<Pose>& a, const std::vector<Pose>& b, const std::set<int>& expected, float degrees) {
    std::vector<std::string> out;
    if (a.size() != b.size() || a.empty()) return out;
    for (int bone = 0; bone < BONE_COUNT; ++bone) {
        if (expected.count(bone)) continue;
        float turn = 0, shift = 0;
        for (size_t f = 0; f < a.size(); ++f) {
            const TRS &x = a[f][(size_t)bone], &y = b[f][(size_t)bone];
            float d = std::fabs(x.r.x * y.r.x + x.r.y * y.r.y + x.r.z * y.r.z + x.r.w * y.r.w);
            turn = std::max(turn, deg(2 * std::acos(std::min(1.f, d))));
            shift = std::max(shift, std::max(length(x.t - y.t), length(x.s - y.s)));
        }
        if (turn <= degrees && shift <= .004f) continue;
        char t[96];
        if (turn > degrees) std::snprintf(t, sizeof t, "%s turned by %.1f degrees", BONE_NAME[bone], turn);
        else std::snprintf(t, sizeof t, "%s shifted a little", BONE_NAME[bone]);
        out.push_back(t);
    }
    return out;
}

// ---- looping --------------------------------------------------------------------------------------
float loopTime(float t, float duration, float loopStart) {
    if (duration <= 0 || t < duration) return t;
    float span = duration - loopStart;
    return span > 1e-3f ? loopStart + std::fmod(t - loopStart, span) : duration;
}

void closeLoop(std::vector<Pose>& frames, float fps, float loopStart, float seconds) {
    if (frames.size() < 3) return;
    const int last = (int)frames.size() - 1;
    const int first = std::max(0, std::min(last - 1, (int)std::lround(loopStart * fps)));
    const int n = std::min(last - first, (int)std::lround(seconds * fps));
    if (n <= 0) return;
    const Pose target = frames[(size_t)first];
    for (int i = 0; i <= n; ++i) {
        float w = smooth((float)i / (float)n);
        Pose& f = frames[(size_t)(last - n + i)];
        for (int b = 0; b < BONE_COUNT; ++b) f[(size_t)b] = blend(f[(size_t)b], target[(size_t)b], w);
    }
}

std::string rigHash(const Rig& rig) {
    uint64_t h = 1469598103934665603ull;
    auto mixIn = [&](float v) {
        int32_t q = (int32_t)std::lround(v * 10000);
        for (int i = 0; i < 4; ++i) { h ^= (uint64_t)((q >> (i * 8)) & 255); h *= 1099511628211ull; }
    };
    for (int b = 0; b < EYE_L; ++b) {  // the body. Face bones do not go to Blender
        for (float v : {rig.rest[b].x, rig.rest[b].y, rig.rest[b].z, rig.tip[b].x, rig.tip[b].y, rig.tip[b].z}) mixIn(v);
    }
    char t[20];
    std::snprintf(t, sizeof t, "%016llx", (unsigned long long)h);
    return t;
}

}  // namespace px
