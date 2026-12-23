// AI providers. Every AI service the app uses sits behind one of five roles, and each role
// is just a row in config/providers.json: which wire format ("api"), where ("url"), which
// model, and which key. Swapping Claude for an office gateway is an edit to that file (or
// to the Settings screen), not a rebuild.
//
//   role     what it does                       wire formats built in
//   llm      writes motion scripts, plans       anthropic | openai (any OpenAI-compatible server)
//   vision   looks at rendered frames / video   anthropic | openai
//   image    concept picture from text          openai | gemini
//   mesh     picture or text -> 3D model        tripo
//   motion   text -> skeleton motion (BVH)      bvh-http
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <vector>
#include "json.hpp"

namespace px {

using json = nlohmann::json;

struct Endpoint {
    std::string api, url, model, keyEnv;
    json extra = json::object();  // anything else from the config row, passed through
    bool configured() const { return !api.empty() && !url.empty(); }
};

struct Config {
    Endpoint llm, vision, image, mesh, motion;
    std::string blenderPath;
    std::string root;  // folder that holds config/, library/, assets/
    void load(const std::string& rootDir);
    bool save(std::string* err = nullptr) const;
    Endpoint& role(const std::string& name);
    // The key for an endpoint: config/keys.json first, then the environment variable.
    std::string key(const Endpoint& e) const;
    void setKey(const std::string& envName, const std::string& value);  // writes config/keys.json
    const Endpoint& visionOrLlm() const { return vision.configured() ? vision : llm; }
};

struct Picture {
    std::string mime, bytes;  // encoded PNG or JPEG
};

struct ChatTurn {
    std::string role;  // "user" or "assistant"
    std::string text;
    std::vector<Picture> pictures;
};

struct Reply {
    bool ok = false;
    std::string text, error;
};

using Progress = std::function<void(float fraction, const std::string& status)>;

Reply llmChat(const Config& cfg, const Endpoint& e, const std::string& system, const std::vector<ChatTurn>& turns,
              const std::atomic<bool>* cancel = nullptr);
// Pulls the first JSON object out of a model reply (handles code fences and chatter around it).
bool extractJson(const std::string& text, json& out);

Reply generateImage(const Config& cfg, const std::string& prompt, const std::atomic<bool>* cancel = nullptr);  // text = PNG/JPEG bytes
// Text and/or picture -> GLB bytes in reply.text.
Reply generateMesh(const Config& cfg, const std::string& prompt, const Picture* picture, const Progress& progress,
                   const std::atomic<bool>* cancel = nullptr);
// Text -> BVH text in reply.text.
Reply generateMotionBvh(const Config& cfg, const std::string& prompt, float seconds, const std::atomic<bool>* cancel = nullptr);
// A quick, cheap call that proves the role is reachable and the key is accepted.
std::string testRole(const Config& cfg, const std::string& role);

}  // namespace px
