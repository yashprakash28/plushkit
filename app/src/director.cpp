// Motion scripts: check them, then bake them into clips.
// Scripts come from an LLM, from the built-in library or from a file. Nothing in a script is
// executed: it is only numbers on named controls, and every number is clamped to its range.
#include <cmath>
#include <cstring>
#include <sstream>
#include "motion.h"

namespace px {

const char* const IDLE_NAMES[] = {"neutral", "happy", "sad", "sleepy", "sulky", "excited"};
const int IDLE_COUNT = 6;

namespace {

const char* const EASES[] = {"smooth", "snap", "slow", "linear", "bounce"};

float applyEase(const std::string& ease, float u) {
    u = clampf(u, 0, 1);
    if (ease == "snap") return 1 - (1 - u) * (1 - u) * (1 - u);        // fast start, soft landing
    if (ease == "slow") return u * u;                                   // slow start
    if (ease == "linear") return u;
    if (ease == "bounce") { float c1 = 1.70158f, c3 = c1 + 1, m = u - 1; return 1 + c3 * m * m * m + c1 * m * m; }  // overshoot, settle
    return u * u * (3 - 2 * u);
}

// Body parts do not all move at once: eyes lead, then the head, then arms, ears and tail trail.
float lagFor(const char* control) {
    auto starts = [&](const char* p) { return std::strncmp(control, p, std::strlen(p)) == 0; };
    if (starts("gaze") || starts("eye") || starts("wink") || starts("brow")) return -.06f;
    if (starts("head")) return .03f;
    if (starts("arm") || starts("elbow")) return .07f;
    if (starts("ear") || starts("tail")) return .11f;
    return 0;
}

}  // namespace

std::string controlReference() {
    std::ostringstream o;
    for (auto& d : controlDefs()) o << "- " << d.name << " [" << d.lo << " to " << d.hi << ", rest " << d.rest << "] " << d.help << "\n";
    return o.str();
}

ScriptCheck validateScript(const json& s) {
    ScriptCheck out;
    if (!s.is_object()) { out.problems.push_back("the script must be a JSON object"); return out; }
    json& c = out.clean;
    c["title"] = s.value("title", std::string("motion")).substr(0, 80);
    c["loop"] = s.contains("loop") && s["loop"].is_boolean() && s["loop"].get<bool>();
    std::string idle = s.contains("idle") && s["idle"].is_string() ? s["idle"].get<std::string>() : "neutral";
    bool known = false;
    for (int i = 0; i < IDLE_COUNT; ++i) known |= idle == IDLE_NAMES[i];
    if (!known) { out.notes.push_back("unknown idle '" + idle + "', using neutral"); idle = "neutral"; }
    c["idle"] = idle;

    auto readControls = [&](const json& src, json& dst, const std::string& where) {
        for (auto it = src.begin(); it != src.end(); ++it) {
            if (it.key() == "t" || it.key() == "ease") continue;
            int idx = controlByName(it.key());
            if (idx < 0) { out.problems.push_back(where + ": unknown control '" + it.key() + "'"); continue; }
            if (!it.value().is_number()) { out.problems.push_back(where + ": '" + it.key() + "' must be a number"); continue; }
            const ControlDef& d = controlDefs()[idx];
            float v = it.value().get<float>();
            if (v != v) { out.problems.push_back(where + ": '" + it.key() + "' is not a number"); continue; }
            if (v < d.lo || v > d.hi) out.notes.push_back(where + ": " + it.key() + " clamped to its range");
            dst[it.key()] = clampf(v, d.lo, d.hi);
        }
    };
    c["hold"] = json::object();
    if (s.contains("hold")) {
        if (s["hold"].is_object()) readControls(s["hold"], c["hold"], "hold");
        else out.problems.push_back("'hold' must be an object");
    }
    c["keys"] = json::array();
    if (!s.contains("keys") || !s["keys"].is_array() || s["keys"].size() < 2) {
        out.problems.push_back("'keys' must be a list of at least 2 key poses");
        return out;
    }
    if (s["keys"].size() > 80) out.problems.push_back("too many keys, the limit is 80");
    float last = -1;
    int n = 0;
    for (auto& k : s["keys"]) {
        std::string where = "key " + std::to_string(n++);
        if (!k.is_object() || !k.contains("t") || !k["t"].is_number()) { out.problems.push_back(where + ": needs a number 't' (seconds)"); continue; }
        float t = k["t"].get<float>();
        if (t < 0 || t > 30) { out.problems.push_back(where + ": t must be between 0 and 30 seconds"); continue; }
        if (t <= last) { out.problems.push_back(where + ": t must be later than the key before it"); continue; }
        last = t;
        json key = json::object();
        key["t"] = t;
        std::string ease = k.contains("ease") && k["ease"].is_string() ? k["ease"].get<std::string>() : "smooth";
        bool ok = false;
        for (auto e : EASES) ok |= ease == e;
        if (!ok) { out.notes.push_back(where + ": unknown ease '" + ease + "', using smooth"); ease = "smooth"; }
        key["ease"] = ease;
        readControls(k, key, where);
        c["keys"].push_back(key);
    }
    if (c["keys"].size() < 2 && out.problems.empty()) out.problems.push_back("fewer than 2 usable keys");
    return out;
}

Clip bakeScript(const Rig& rig, const json& s) {
    Clip clip;
    clip.name = s.value("title", std::string("motion"));
    clip.loop = s.value("loop", false);
    clip.idle = s.value("idle", std::string("neutral"));
    clip.engine = "director";
    clip.script = s;
    const auto& defs = controlDefs();
    const int nc = (int)defs.size();

    // every key becomes a full set of control values
    Controls base = restControls();
    if (s.contains("hold"))
        for (auto it = s["hold"].begin(); it != s["hold"].end(); ++it) {
            int i = controlByName(it.key());
            if (i >= 0) base[i] = it.value().get<float>();
        }
    struct Key { float t; std::string ease; Controls v; };
    std::vector<Key> keys;
    for (auto& k : s["keys"]) {
        Key key{k["t"].get<float>(), k.value("ease", std::string("smooth")), base};
        for (auto it = k.begin(); it != k.end(); ++it) {
            int i = controlByName(it.key());
            if (i >= 0) key.v[i] = it.value().get<float>();
        }
        keys.push_back(std::move(key));
    }
    if (keys.empty()) return clip;
    const float start = keys.front().t, end = keys.back().t;
    const float span = std::max(end - start, 1e-3f);
    const int frameCount = (int)std::ceil(span * clip.fps) + 1;

    auto valueAt = [&](int control, float t) {
        if (clip.loop) { t = std::fmod(t - start, span); if (t < 0) t += span; t += start; }
        if (t <= keys.front().t) return keys.front().v[control];
        if (t >= keys.back().t) return keys.back().v[control];
        size_t k = 1;
        while (k + 1 < keys.size() && keys[k].t < t) ++k;
        const Key &a = keys[k - 1], &b = keys[k];
        float u = (t - a.t) / std::max(b.t - a.t, 1e-4f);
        return lerpf(a.v[control], b.v[control], applyEase(b.ease, u));
    };
    const int breathI = controlByName("breath"), rateI = controlByName("breath_rate");
    Controls c(nc);
    for (int f = 0; f < frameCount; ++f) {
        float t = start + (float)f / clip.fps;
        for (int i = 0; i < nc; ++i) c[i] = clampf(valueAt(i, t - lagFor(defs[i].name)), defs[i].lo, defs[i].hi);
        clip.frames.push_back(solvePose(rig, c, t));
        clip.breath.push_back(c[breathI]);
        clip.breathRate.push_back(c[rateI]);
    }
    return clip;
}

Pose Clip::sample(float t) const {
    if (frames.empty()) return Pose{};
    float f = clampf(t * fps, 0, (float)(frames.size() - 1));
    int i = (int)f;
    int j = std::min(i + 1, (int)frames.size() - 1);
    float u = f - (float)i;
    Pose out;
    for (int b = 0; b < BONE_COUNT; ++b) out[b] = blend(frames[i][b], frames[j][b], u);
    return out;
}

float Clip::sampleBreath(float t, float* rate) const {
    if (breath.empty()) { if (rate) *rate = 1; return 1; }
    int i = std::max(0, std::min((int)breath.size() - 1, (int)(t * fps)));
    if (rate) *rate = breathRate.empty() ? 1 : breathRate[i];
    return breath[i];
}

}  // namespace px
