// Unit tests for the parts of the animation flow that need no Windows, Blender or language model.
//   cmake -S . -B build-tests -DPLUSH_TESTS_ONLY=ON && cmake --build build-tests && ctest --test-dir build-tests
// or directly:
//   g++ -std=c++17 -Iapp/src -Ithird_party/single tests/animation/session_tests.cpp
//       app/src/motion_session.cpp app/src/rig.cpp app/src/director.cpp app/src/player.cpp -o session_tests
#include <cmath>
#include <cstdio>
#include <string>
#include "motion.h"
#include "motion_session.h"

using namespace px;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("FAILED line %d: %s\n", __LINE__, #cond); } } while (0)
static bool near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) < eps; }

static Rig testRig() {
    Rig rig;
    for (auto& p : rig.rest) p = {};
    for (auto& p : rig.tip) p = {};
    rig.rest[HIPS] = {0, .29f, 0}; rig.rest[SPINE] = {0, .37f, 0}; rig.rest[CHEST] = {0, .46f, 0};
    rig.rest[NECK] = {0, .555f, 0}; rig.rest[HEAD] = {0, .60f, 0}; rig.tip[HEAD] = {0, 1, 0};
    for (int side = 0; side < 2; ++side) {
        float sx = side ? -1.f : 1.f;
        rig.rest[side ? ARM_R : ARM_L] = {sx * .145f, .515f, 0}; rig.rest[side ? FOREARM_R : FOREARM_L] = {sx * .23f, .45f, 0};
        rig.rest[side ? HAND_R : HAND_L] = {sx * .30f, .40f, 0}; rig.tip[side ? HAND_R : HAND_L] = {sx * .35f, .36f, 0};
        rig.rest[side ? LEG_R : LEG_L] = {sx * .095f, .25f, 0}; rig.rest[side ? SHIN_R : SHIN_L] = {sx * .105f, .15f, .012f};
        rig.rest[side ? FOOT_R : FOOT_L] = {sx * .11f, .055f, 0}; rig.tip[side ? FOOT_R : FOOT_L] = {sx * .11f, .045f, .095f};
        rig.rest[side ? EAR_R : EAR_L] = {sx * .14f, .92f, 0}; rig.rest[side ? EAR_R2 : EAR_L2] = {sx * .17f, .96f, 0};
        rig.tip[side ? EAR_R2 : EAR_L2] = {sx * .19f, .99f, 0};
    }
    rig.rest[TAIL] = {0, .255f, -.135f}; rig.tip[TAIL] = {0, .265f, -.195f};
    for (int b = EYE_L; b <= MOUTH_LOW; ++b) rig.rest[b] = {0, .8f, .2f};
    rig.height = 1; rig.faceSize = .028f;
    return rig;
}

// What a language model would send for "do snoring".
static json snoring() {
    return json::parse(R"({
     "title": "Snoring", "summary": "Nods off, then snores.", "idle": "sleepy", "duration": 8, "loop": true, "loop_start": 0.8,
     "parts": [{"id": "posture", "label": "Head droop"}, {"id": "snore", "label": "Snore breathing"}, {"id": "ear_twitch", "label": "Ear twitch"}],
     "beats": [{"t": 0, "label": "Nod off"}, {"t": 0.8, "label": "Snore 1"}],
     "commands": [
      {"op": "pose", "part": "posture", "t": 0.8, "bones": {"spine": [14, 0, 0], "head": [20, 0, 10], "ear_L": [8, 0, -22]}},
      {"op": "hips", "part": "posture", "t": 0.8, "offset": [0, -0.05, 0]},
      {"op": "face", "part": "posture", "t": 0.7, "eye_open": 0, "mouth_open": 0.1},
      {"op": "pose", "part": "snore", "t": 2.1, "bones": {"spine": [4, 0, 0], "head": [-4, 0, 10]}},
      {"op": "face", "part": "snore", "t": 2.1, "eye_open": 0, "mouth_open": 0.85},
      {"op": "pose", "part": "snore", "t": 3.2, "bones": {"spine": [14, 0, 0], "head": [20, 0, 10]}},
      {"op": "pose", "part": "ear_twitch", "t": 4.4, "bones": {"ear_L": [8, 0, 10]}},
      {"op": "noise", "part": "drift", "bone": "head", "strength": 2, "speed": 0.5}
     ]})");
}

static const json* command(const json& cmds, const char* part, const char* op, double t) {
    for (auto& c : cmds)
        if (jsonText(c, "part") == part && jsonText(c, "op") == op && near(jsonNumber(c, "t", -1), t)) return &c;
    return nullptr;
}

int main() {
    const Rig rig = testRig();

    {   // a fresh plan gets ids, a parts list and a noise seed
        json plan = snoring();
        CHECK(checkPlan(plan).empty());
        CHECK(plan["commands"].size() == 8);
        std::set<std::string> ids;
        for (auto& c : plan["commands"]) ids.insert(jsonText(c, "id"));
        CHECK(ids.size() == 8 && !ids.count(""));
        CHECK(planParts(plan).size() == 4 && planParts(plan)[0].first == "posture");
        CHECK(partLabel(plan, "snore") == "Snore breathing" && partLabel(plan, "drift") == "Sway");
        CHECK(plan["commands"][7].contains("seed"));
        json again = plan;
        migratePlan(again);
        CHECK(again == plan);  // migrating twice changes nothing
    }
    {   // what a model must not write is refused or dropped
        json none = json::parse(R"({"title": "x"})");
        CHECK(!checkPlan(none).empty());
        json bad = json::parse(R"({"commands": [{"op": "pose", "t": "soon"}, 5]})");
        CHECK(checkPlan(bad).size() == 2);
        json sneaky = json::parse(R"({"next_id": 900, "strengths": {"posture": 0}, "loop": "yes", "duration": "long",
                                      "commands": [{"op": "pose", "id": "c1", "seed": 3, "part": 7, "t": 30, "bones": {"head": [1, 2, 3]}}]})");
        CHECK(checkPlan(sneaky).empty());
        CHECK(jsonText(sneaky["commands"][0], "id") == "c1" && !sneaky["commands"][0].contains("seed"));
        CHECK(near(partStrength(sneaky, "posture"), 1) && !jsonFlag(sneaky, "loop") && near(jsonNumber(sneaky, "duration"), 20));
        CHECK(jsonText(sneaky["commands"][0], "part") == "posture");
    }
    {   // readers never throw on the wrong type
        json j = json::parse(R"({"a": 5, "b": "text", "c": [1], "d": true})");
        CHECK(jsonText(j, "a", "x") == "x" && near(jsonNumber(j, "b", 2), 2) && !jsonFlag(j, "c") && jsonFlag(j, "d"));
        CHECK(jsonText(json(3), "a", "y") == "y");
    }
    {   // a plan from before parts existed bakes as it did: the noise seed is the old list position
        json old = json::parse(R"({"title": "old", "duration": 6, "commands": [
            {"op": "noise", "bone": "head", "strength": 1.5, "speed": 0.4},
            {"op": "face", "t": 0.0, "eye_open": 0.3},
            {"op": "pose", "t": 0.5, "bones": {"head": [15, -5, -5]}},
            {"op": "noise", "bone": "spine", "strength": 1, "speed": 0.4},
            {"op": "hand", "side": "L", "t": 2.5, "target": [0.15, 0.62, 0.15]}]})");
        migratePlan(old);
        // The bridge numbered commands after sorting them by time, and noise has no time: the two
        // noise commands and the face key at 0 came first, in list order.
        CHECK(old["commands"][0]["seed"] == 0 && old["commands"][3]["seed"] == 2);
        CHECK(jsonText(old["commands"][2], "part") == "posture" && jsonText(old["commands"][4], "part") == "hands");
        json compiled = compileCommands(old, rig);
        CHECK(compiled.size() == 5);
        for (auto& c : compiled)
            if (jsonText(c, "op") == "noise") CHECK(c.contains("seed"));
    }
    {   // full strength: the stored commands go to Blender untouched
        json plan = snoring();
        checkPlan(plan);
        json compiled = compileCommands(plan, rig);
        CHECK(compiled.size() == plan["commands"].size());
        for (auto& c : compiled) {
            if (jsonText(c, "op") == "face") { CHECK(!c.contains("id") && !c.contains("part") && !c.contains("seed")); continue; }
            bool found = false;
            for (auto& s : plan["commands"]) found |= s == c;
            CHECK(found);
        }
    }
    {   // a softer snore shrinks around the drooped head and leaves the droop alone
        json plan = snoring();
        checkPlan(plan);
        json full = compileCommands(plan, rig);
        std::set<std::string> touched;
        CHECK(applyEdits(plan, json::parse(R"({"strength": {"snore": 0.45}})"), touched).empty());
        CHECK(touched.size() == 1 && touched.count("snore"));
        json soft = compileCommands(plan, rig);
        CHECK(near((*command(soft, "snore", "pose", 2.1))["bones"]["head"][0].get<double>(), 20 + .45 * (-4 - 20)));
        CHECK(near((*command(soft, "snore", "pose", 2.1))["bones"]["spine"][0].get<double>(), 14 + .45 * (4 - 14)));
        CHECK(near((*command(soft, "snore", "pose", 3.2))["bones"]["head"][0].get<double>(), 20));
        CHECK(*command(soft, "posture", "pose", .8) == *command(full, "posture", "pose", .8));
        CHECK(*command(soft, "ear_twitch", "pose", 4.4) == *command(full, "ear_twitch", "pose", 4.4));
        for (auto& c : soft)
            if (jsonText(c, "op") == "face" && near(jsonNumber(c, "t"), 2.1)) {
                CHECK(near(jsonNumber(c, "mouth_open"), .1 + .45 * (.85 - .1)));
                CHECK(near(jsonNumber(c, "eye_open", 9), 0));  // still asleep
            }
        // and back to 100% gives exactly what there was
        touched.clear();
        CHECK(applyEdits(plan, json::parse(R"({"strength": {"snore": 1}})"), touched).empty());
        CHECK(compileCommands(plan, rig) == full);
        CHECK(plan["strengths"].empty());
    }
    {   // less droop: the body comes up, the snore keeps its size, the eyes stay shut
        json plan = snoring();
        checkPlan(plan);
        std::set<std::string> touched;
        applyEdits(plan, json::parse(R"({"strength": {"posture": 0.5}})"), touched);
        json half = compileCommands(plan, rig);
        CHECK(near((*command(half, "posture", "pose", .8))["bones"]["head"][0].get<double>(), 10));
        CHECK(near((*command(half, "posture", "hips", .8))["offset"][1].get<double>(), -.025));
        CHECK(near((*command(half, "snore", "pose", 2.1))["bones"]["head"][0].get<double>(), 10 + (-4 - 20)));
        for (auto& c : half)
            if (jsonText(c, "op") == "face") CHECK(near(jsonNumber(c, "eye_open", 9), 0));
        // an ear twitch on a bone the posture also holds moves with the posture
        CHECK(near((*command(half, "ear_twitch", "pose", 4.4))["bones"]["ear_L"][2].get<double>(), .5 * -22 + (10 - -22)));
    }
    {   // a reach shrinks toward the resting hand, noise scales its strength
        json plan = json::parse(R"({"duration": 4, "commands": [
            {"op": "hand", "part": "pat", "side": "R", "t": 1, "target": [-0.1, 0.5, 0.2]},
            {"op": "hand", "part": "pat", "side": "R", "t": 2, "target": null},
            {"op": "noise", "part": "shiver", "bone": "spine", "strength": 4}]})");
        checkPlan(plan);
        std::set<std::string> touched;
        applyEdits(plan, json::parse(R"({"strength": {"pat": 0.5, "shiver": 1.5}})"), touched);
        json c = compileCommands(plan, rig);
        const json* reach = command(c, "pat", "hand", 1);
        CHECK(reach && near((*reach)["target"][0].get<double>(), -.30 + .5 * (-.1 - -.30)) && near((*reach)["target"][1].get<double>(), .40 + .5 * (.5 - .40)));
        CHECK(command(c, "pat", "hand", 2) && (*command(c, "pat", "hand", 2))["target"].is_null());
        for (auto& x : c)
            if (jsonText(x, "op") == "noise") CHECK(near(jsonNumber(x, "strength"), 6));
    }
    {   // face keys of two parts at the same moment become one key
        json plan = json::parse(R"({"duration": 4, "commands": [
            {"op": "face", "part": "posture", "t": 1, "eye_open": 0.2},
            {"op": "face", "part": "grin", "t": 1, "smile": 0.9},
            {"op": "face", "part": "grin", "t": 2, "smile": 0}]})");
        checkPlan(plan);
        json c = compileCommands(plan, rig);
        CHECK(c.size() == 2);
        CHECK(near(jsonNumber(c[0], "eye_open", 9), .2) && near(jsonNumber(c[0], "smile"), .9));
        // and the engine's face check accepts what comes out
        json keys = json::array({{{"t", 0}}});
        for (auto& k : c) { json key = k; key.erase("op"); keys.push_back(key); }
        CHECK(validateScript({{"title", "f"}, {"keys", keys}}).problems.empty());
    }
    {   // edits: a bad one changes nothing, a good one changes only what it names
        json plan = snoring();
        checkPlan(plan);
        const json before = plan;
        std::set<std::string> touched;
        auto bad = applyEdits(plan, json::parse(R"({"edit": [{"id": "c99", "set": {"t": 1}}, {"id": "c1", "set": {"op": "hips"}}],
                                                    "remove": ["zz"], "strength": {"nose": 1}, "add": [{"op": "pose"}]})"), touched);
        CHECK(bad.size() == 5 && plan == before && touched.empty());
        const std::string ear = jsonText(*command(plan["commands"], "ear_twitch", "pose", 4.4), "id");
        const std::string droop = jsonText(*command(plan["commands"], "posture", "pose", .8), "id");
        json reply = {{"summary", "bigger twitch, a tail flick"},
                      {"edit", {{{"id", ear}, {"set", {{"bones", {{"ear_L", {8, 0, 16}}}}}}}}},
                      {"add", {{{"op", "pose"}, {"part", "tail_flick"}, {"t", 4.3}, {"bones", {{"tail", {10, 25, 0}}}}},
                               {{"op", "noise"}, {"part", "tail_flick"}, {"bone", "tail"}, {"strength", 1}}}},
                      {"parts", {{{"id", "tail_flick"}, {"label", "Tail flick"}}}}};
        CHECK(applyEdits(plan, reply, touched).empty());
        CHECK(touched.size() == 2 && touched.count("ear_twitch") && touched.count("tail_flick"));
        CHECK(plan["commands"].size() == 10 && partLabel(plan, "tail_flick") == "Tail flick");
        for (auto& c : before["commands"]) {  // every other command is exactly as it was
            if (jsonText(c, "id") == ear) continue;
            bool same = false;
            for (auto& d : plan["commands"]) same |= d == c;
            CHECK(same);
        }
        std::set<std::string> ids;
        for (auto& c : plan["commands"]) ids.insert(jsonText(c, "id"));
        CHECK(ids.size() == 10);
        CHECK((*command(plan["commands"], "ear_twitch", "pose", 4.4))["bones"]["ear_L"][2] == 16);
        std::string kept;
        auto rows = describeChanges(before, plan, touched, &kept);
        CHECK(rows.size() == 2 && rows[0].first == "Ear twitch" && rows[0].second == "changed" && rows[1].second == "new");
        CHECK(kept == "Head droop, Snore breathing, Sway");
        // a set on "bones" replaces only the bones it names
        touched.clear();
        applyEdits(plan, {{"edit", {{{"id", droop}, {"set", {{"bones", {{"head", {25, 0, 10}}}}}}}}}}, touched);
        const json& d = (*command(plan["commands"], "posture", "pose", .8))["bones"];
        CHECK(d["head"][0] == 25 && d["spine"][0] == 14 && d.size() == 3);
        // removing a part's last command removes the part and its slider
        const std::string twitch = jsonText(*command(plan["commands"], "ear_twitch", "pose", 4.4), "id");
        touched.clear();
        applyEdits(plan, {{"remove", {twitch}}, {"strength", {{"snore", .5}}}}, touched);
        CHECK(planParts(plan).size() == 4 && partLabel(plan, "ear_twitch") == "Ear twitch" && near(partStrength(plan, "snore"), .5));
        bool listed = false;
        for (auto& p : planParts(plan)) listed |= p.first == "ear_twitch";
        CHECK(!listed);
        rows = describeChanges(before, plan, {}, nullptr);
        bool removed = false, softer = false;
        for (auto& r : rows) { removed |= r.first == "Ear twitch" && r.second == "removed"; softer |= r.first == "Snore breathing" && r.second.find("50%") != std::string::npos; }
        CHECK(removed && softer);
        // time and length changes are kept consistent
        touched.clear();
        applyEdits(plan, json::parse(R"({"duration": 12, "loop_start": 40, "beats": [{"t": 5, "label": "b"}, {"t": 1, "label": "a"}, {"t": "x"}]})"), touched);
        CHECK(near(jsonNumber(plan, "duration"), 12) && near(jsonNumber(plan, "loop_start"), 11.5) && plan["beats"].size() == 2 && plan["beats"][0]["label"] == "a");
        auto all = applyEdits(plan, json::parse(R"({"remove": []})"), touched);
        CHECK(all.empty());
    }
    {   // which bones a change may move
        json plan = snoring();
        checkPlan(plan);
        std::set<int> snore = drivenBones(plan, plan, {"snore"});
        CHECK(snore.count(SPINE) && snore.count(HEAD) && snore.count(MOUTH_LOW) && !snore.count(EAR_L) && !snore.count(LEG_L) && !snore.count(ARM_L));
        std::set<int> posture = drivenBones(plan, plan, {"posture"});
        CHECK(posture.count(HIPS) && posture.count(SHIN_R));
        Pose rest = rig.restPose();
        std::vector<Pose> a(30, rest), b(30, rest);
        b[10][HEAD].r = rotX(12);
        b[12][EAR_L].r = rotZ(3);
        CHECK(unexpectedMoves(a, b, snore).size() == 1);   // the ear, which the snore does not drive
        CHECK(unexpectedMoves(a, b, drivenBones(plan, plan, {"snore", "ear_twitch"})).empty());
        b.pop_back();
        CHECK(unexpectedMoves(a, b, snore).empty());        // different lengths cannot be compared
    }
    {   // looping
        for (float t : {0.f, 3.f, 7.99f, 8.f, 9.f, 17.5f, 80.25f}) CHECK(near(loopTime(t, 8, 0), std::fmod(t, 8.f), 1e-3));
        CHECK(near(loopTime(9, 8, .8f), 1.8) && near(loopTime(7, 8, .8f), 7) && near(loopTime(5, 0, 0), 5));
        Pose rest = rig.restPose();
        std::vector<Pose> frames(241, rest);
        for (size_t f = 0; f < frames.size(); ++f) frames[f][HEAD].r = rotX((float)f * .1f);
        const Pose target = frames[24];
        const Pose early = frames[100];
        closeLoop(frames, 30, .8f);
        float gap = 0;
        for (int b = 0; b < BONE_COUNT; ++b) gap = std::max(gap, std::fabs(frames.back()[b].r.x - target[b].r.x));
        CHECK(gap < 1e-5f);
        CHECK(near(frames[100][HEAD].r.x, early[HEAD].r.x));   // only the last moments are touched
        std::vector<Pose> two(2, rest);
        closeLoop(two, 30, 0);                                 // too short to close: left alone, no crash
    }
    {   // export bakes the breathing in
        Clip clip;
        clip.frames.assign(90, rig.restPose());
        clip.breath.assign(90, 1.5f); clip.breathRate.assign(90, 1);
        Clip alive = bakeAlive(rig, clip);
        float swell = 0;
        for (auto& f : alive.frames) swell = std::max(swell, std::fabs(f[CHEST].s.z - 1));
        CHECK(alive.frames.size() == 90 && swell > .01f);
        clip.loop = true; clip.loopStart = 1;
        alive = bakeAlive(rig, clip);
        CHECK(near(alive.frames.back()[CHEST].s.z, alive.frames[30][CHEST].s.z, 1e-5));
    }
    {   // a rig that moved is noticed
        Rig other = rig;
        CHECK(rigHash(rig) == rigHash(other) && rigHash(rig).size() == 16);
        other.rest[ARM_L].y += .01f;
        CHECK(rigHash(rig) != rigHash(other));
        other = rig;
        other.rest[EYE_L].x += .01f;  // the face does not go to Blender
        CHECK(rigHash(rig) == rigHash(other));
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
