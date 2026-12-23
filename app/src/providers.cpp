#include "providers.h"
#include <chrono>
#include <cstdlib>
#include <thread>
#include "http.h"

namespace px {

namespace {

std::string trimSlash(std::string u) {
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

Endpoint readEndpoint(const json& j) {
    Endpoint e;
    if (!j.is_object()) return e;
    e.api = j.value("api", std::string());
    e.url = trimSlash(j.value("url", std::string()));
    e.model = j.value("model", std::string());
    e.keyEnv = j.value("key_env", std::string());
    for (auto it = j.begin(); it != j.end(); ++it)
        if (it.key() != "api" && it.key() != "url" && it.key() != "model" && it.key() != "key_env") e.extra[it.key()] = it.value();
    return e;
}

json writeEndpoint(const Endpoint& e) {
    json j = e.extra.is_object() ? e.extra : json::object();
    j["api"] = e.api; j["url"] = e.url; j["model"] = e.model; j["key_env"] = e.keyEnv;
    return j;
}

std::string dataUrl(const Picture& p) { return "data:" + (p.mime.empty() ? std::string("image/png") : p.mime) + ";base64," + base64Encode(p.bytes); }

bool cancelled(const std::atomic<bool>* c) { return c && c->load(); }

// ---- LLM: Anthropic Messages API -----------------------------------------------------------
Reply chatAnthropic(const Config& cfg, const Endpoint& e, const std::string& system, const std::vector<ChatTurn>& turns, const std::atomic<bool>* cancel) {
    Reply out;
    json messages = json::array();
    for (auto& t : turns) {
        json content = json::array();
        for (auto& p : t.pictures)
            content.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", p.mime.empty() ? "image/png" : p.mime}, {"data", base64Encode(p.bytes)}}}});
        content.push_back({{"type", "text"}, {"text", t.text}});
        messages.push_back({{"role", t.role}, {"content", content}});
    }
    json body = {{"model", e.model}, {"max_tokens", e.extra.value("max_tokens", 16000)}, {"messages", messages}};
    if (!system.empty()) body["system"] = system;
    if (e.extra.contains("effort")) body["output_config"] = {{"effort", e.extra["effort"]}};
    Headers headers = {{"content-type", "application/json"}, {"anthropic-version", e.extra.value("version", std::string("2026-10-21"))}};
    std::string key = cfg.key(e);
    // Anthropic's own API takes x-api-key. A gateway in front of it usually wants a bearer token.
    if (e.extra.value("auth", std::string("x-api-key")) == "bearer") headers.push_back({"authorization", "Bearer " + key});
    else headers.push_back({"x-api-key", key});
    // Ask the API to re-run a declined request on a fallback model. Only Anthropic's own
    // endpoint knows this option, and it can be switched off with "fallbacks": false.
    bool fallbacks = e.url.find("api.anthropic.com") != std::string::npos && e.extra.value("fallbacks", true);
    for (int attempt = 0; attempt < 2; ++attempt) {
        json send = body;
        Headers h = headers;
        if (fallbacks) { send["fallbacks"] = "default"; h.push_back({"anthropic-beta", "server-side-fallback-2026-07-01"}); }
        HttpResponse r = httpRequest("POST", e.url + "/v1/messages", h, send.dump(), 300, cancel);
        if (r.status == 400 && fallbacks) { fallbacks = false; continue; }  // model or account without fallbacks: plain request
        if (!r.ok()) { out.error = r.summary(); return out; }
        json j = json::parse(r.body, nullptr, false);
        if (!j.is_object()) { out.error = "the server did not answer with JSON"; return out; }
        if (j.value("stop_reason", std::string()) == "refusal") { out.error = "the model declined this request"; return out; }
        if (j.contains("content") && j["content"].is_array())
            for (auto& block : j["content"])
                if (block.value("type", std::string()) == "text") out.text += block.value("text", std::string());
        if (out.text.empty()) { out.error = "the model returned no text (stop reason: " + j.value("stop_reason", std::string("?")) + ")"; return out; }
        out.ok = true;
        return out;
    }
    out.error = "request rejected";
    return out;
}

// ---- LLM: OpenAI-compatible chat completions (OpenAI, Gemini, Ollama, vLLM, most gateways) --
Reply chatOpenAI(const Config& cfg, const Endpoint& e, const std::string& system, const std::vector<ChatTurn>& turns, const std::atomic<bool>* cancel) {
    Reply out;
    json messages = json::array();
    if (!system.empty()) messages.push_back({{"role", "system"}, {"content", system}});
    for (auto& t : turns) {
        if (t.pictures.empty()) { messages.push_back({{"role", t.role}, {"content", t.text}}); continue; }
        json content = json::array();
        content.push_back({{"type", "text"}, {"text", t.text}});
        for (auto& p : t.pictures) content.push_back({{"type", "image_url"}, {"image_url", {{"url", dataUrl(p)}}}});
        messages.push_back({{"role", t.role}, {"content", content}});
    }
    json body = {{"model", e.model}, {"messages", messages}};
    if (e.extra.contains("max_tokens")) body["max_tokens"] = e.extra["max_tokens"];
    Headers headers = {{"content-type", "application/json"}};
    std::string key = cfg.key(e);
    if (!key.empty()) headers.push_back({"authorization", "Bearer " + key});
    HttpResponse r = httpRequest("POST", e.url + "/chat/completions", headers, body.dump(), 300, cancel);
    if (!r.ok()) { out.error = r.summary(); return out; }
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || !j.contains("choices") || !j["choices"].is_array() || j["choices"].empty()) { out.error = "unexpected answer: " + r.body.substr(0, 200); return out; }
    const json& content = j["choices"][0]["message"]["content"];
    if (content.is_string()) out.text = content.get<std::string>();
    else if (content.is_array())
        for (auto& part : content)
            if (part.is_object() && part.contains("text") && part["text"].is_string()) out.text += part["text"].get<std::string>();
    if (out.text.empty()) { out.error = "the model returned no text"; return out; }
    out.ok = true;
    return out;
}

Reply download(const std::string& url, const std::atomic<bool>* cancel) {
    Reply out;
    HttpResponse r = httpRequest("GET", url, {}, {}, 600, cancel);
    if (!r.ok()) { out.error = "download failed, " + r.summary(); return out; }
    out.ok = true;
    out.text = std::move(r.body);
    return out;
}

// ---- 3D: Tripo ---------------------------------------------------------------------------
Reply meshTripo(const Config& cfg, const Endpoint& e, const std::string& prompt, const Picture* picture, const Progress& progress, const std::atomic<bool>* cancel) {
    Reply out;
    std::string key = cfg.key(e);
    if (key.empty()) { out.error = "no Tripo key: set " + e.keyEnv + " in Settings"; return out; }
    Headers auth = {{"authorization", "Bearer " + key}};
    json task;
    if (picture) {
        if (progress) progress(.02f, "uploading the concept picture");
        std::string boundary = "----plushstudio7f3a9c";
        bool jpeg = picture->mime == "image/jpeg";
        std::string body = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"concept." + (jpeg ? "jpg" : "png") +
                           "\"\r\nContent-Type: " + (jpeg ? "image/jpeg" : "image/png") + "\r\n\r\n" + picture->bytes + "\r\n--" + boundary + "--\r\n";
        Headers h = auth;
        h.push_back({"content-type", "multipart/form-data; boundary=" + boundary});
        HttpResponse up = httpRequest("POST", e.url + "/upload/sts", h, body, 120, cancel);
        json uj = json::parse(up.body, nullptr, false);
        if (!up.ok() || !uj.is_object() || !uj.contains("data")) { out.error = "picture upload failed, " + up.summary(); return out; }
        task = {{"type", "image_to_model"}, {"file", {{"type", jpeg ? "jpg" : "png"}, {"file_token", uj["data"].value("image_token", std::string())}}}};
    } else {
        task = {{"type", "text_to_model"}, {"prompt", prompt.substr(0, 1000)},
                {"negative_prompt", "sitting, lying down, four legs, clothes, accessories, base, stand, several characters"}};
    }
    if (!e.model.empty()) task["model_version"] = e.model;
    task["texture"] = true; task["pbr"] = false;
    task["face_limit"] = e.extra.value("face_limit", 30000);
    Headers h = auth;
    h.push_back({"content-type", "application/json"});
    HttpResponse start = httpRequest("POST", e.url + "/task", h, task.dump(), 60, cancel);
    json sj = json::parse(start.body, nullptr, false);
    if (!start.ok() || !sj.is_object() || sj.value("code", -1) != 0) { out.error = "Tripo refused the task, " + start.summary(); return out; }
    std::string id = sj["data"].value("task_id", std::string());
    for (int tick = 0; tick < 400; ++tick) {  // up to about 20 minutes
        for (int i = 0; i < 30; ++i) {
            if (cancelled(cancel)) { out.error = "cancelled"; return out; }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        HttpResponse st = httpRequest("GET", e.url + "/task/" + id, auth, {}, 60, cancel);
        json j = json::parse(st.body, nullptr, false);
        if (!st.ok() || !j.is_object() || !j.contains("data")) continue;  // a hiccup while polling is not fatal
        const json& d = j["data"];
        std::string status = d.value("status", std::string());
        if (progress) progress(.05f + .85f * d.value("progress", 0) / 100.f, "Tripo: " + status + " " + std::to_string(d.value("progress", 0)) + "%");
        if (status == "success") {
            const json& o = d["output"];
            std::string url = o.value("pbr_model", o.value("model", o.value("base_model", std::string())));
            if (url.empty()) { out.error = "Tripo finished without a model file"; return out; }
            if (progress) progress(.92f, "downloading the model");
            return download(url, cancel);
        }
        if (status == "failed" || status == "cancelled" || status == "banned" || status == "expired" || status == "unknown") {
            out.error = "Tripo task ended with status '" + status + "'";
            return out;
        }
    }
    out.error = "Tripo took too long";
    return out;
}

}  // namespace

// ---- config ------------------------------------------------------------------------------
void Config::load(const std::string& rootDir) {
    root = rootDir;
    json j = json::parse(readFile(root + "/config/providers.json"), nullptr, false);
    if (!j.is_object()) j = json::object();
    llm = readEndpoint(j.value("llm", json::object()));
    vision = readEndpoint(j.value("vision", json::object()));
    image = readEndpoint(j.value("image", json::object()));
    mesh = readEndpoint(j.value("mesh", json::object()));
    motion = readEndpoint(j.value("motion", json::object()));
    blenderPath = j.value("blender", json::object()).value("path", std::string());
}

bool Config::save(std::string* err) const {
    json j = {{"_about", "One row per AI role. See docs/PROVIDERS.md. Keys never go in this file: they live in config/keys.json or in environment variables."},
              {"llm", writeEndpoint(llm)}, {"vision", writeEndpoint(vision)}, {"image", writeEndpoint(image)},
              {"mesh", writeEndpoint(mesh)}, {"motion", writeEndpoint(motion)}, {"blender", {{"path", blenderPath}}}};
    if (!writeFile(root + "/config/providers.json", j.dump(1))) { if (err) *err = "cannot write config/providers.json"; return false; }
    return true;
}

Endpoint& Config::role(const std::string& name) {
    if (name == "vision") return vision;
    if (name == "image") return image;
    if (name == "mesh") return mesh;
    if (name == "motion") return motion;
    return llm;
}

std::string Config::key(const Endpoint& e) const {
    if (e.keyEnv.empty()) return {};
    json k = json::parse(readFile(root + "/config/keys.json"), nullptr, false);
    if (k.is_object() && k.contains(e.keyEnv) && k[e.keyEnv].is_string() && !k[e.keyEnv].get<std::string>().empty()) return k[e.keyEnv].get<std::string>();
    const char* v = std::getenv(e.keyEnv.c_str());
    return v ? v : "";
}

void Config::setKey(const std::string& envName, const std::string& value) {
    if (envName.empty()) return;
    json k = json::parse(readFile(root + "/config/keys.json"), nullptr, false);
    if (!k.is_object()) k = json::object();
    if (value.empty()) k.erase(envName);
    else k[envName] = value;
    writeFile(root + "/config/keys.json", k.dump(1));
}

// ---- public calls ------------------------------------------------------------------------
Reply llmChat(const Config& cfg, const Endpoint& e, const std::string& system, const std::vector<ChatTurn>& turns, const std::atomic<bool>* cancel) {
    if (!e.configured()) { Reply r; r.error = "no language model is configured (Settings)"; return r; }
    if (e.api == "anthropic") return chatAnthropic(cfg, e, system, turns, cancel);
    if (e.api == "openai") return chatOpenAI(cfg, e, system, turns, cancel);
    Reply r;
    r.error = "unknown LLM api '" + e.api + "', use 'anthropic' or 'openai'";
    return r;
}

bool extractJson(const std::string& text, json& out) {
    // find the first balanced {...}, ignoring braces inside strings
    for (size_t start = text.find('{'); start != std::string::npos; start = text.find('{', start + 1)) {
        int depth = 0;
        bool inString = false, escape = false;
        for (size_t i = start; i < text.size(); ++i) {
            char c = text[i];
            if (inString) {
                if (escape) escape = false;
                else if (c == '\\') escape = true;
                else if (c == '"') inString = false;
                continue;
            }
            if (c == '"') inString = true;
            else if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) {
                json j = json::parse(text.substr(start, i - start + 1), nullptr, false);
                if (j.is_object()) { out = std::move(j); return true; }
                break;
            }
        }
    }
    return false;
}

Reply generateImage(const Config& cfg, const std::string& prompt, const std::atomic<bool>* cancel) {
    Reply out;
    const Endpoint& e = cfg.image;
    if (!e.configured()) { out.error = "no image model is configured"; return out; }
    std::string key = cfg.key(e);
    if (e.api == "gemini") {
        json body = {{"contents", {{{"role", "user"}, {"parts", {{{"text", prompt}}}}}}}, {"generationConfig", {{"responseModalities", {"TEXT", "IMAGE"}}}}};
        HttpResponse r = httpRequest("POST", e.url + "/models/" + e.model + ":generateContent", {{"content-type", "application/json"}, {"x-goog-api-key", key}}, body.dump(), 300, cancel);
        if (!r.ok()) { out.error = r.summary(); return out; }
        json j = json::parse(r.body, nullptr, false);
        if (j.is_object() && j.contains("candidates") && j["candidates"].is_array())
            for (auto& c : j["candidates"])
                if (c.contains("content") && c["content"].contains("parts"))
                    for (auto& p : c["content"]["parts"])
                        if (p.contains("inlineData")) { out.text = base64Decode(p["inlineData"].value("data", std::string())); out.ok = !out.text.empty(); return out; }
        out.error = "the image model returned no picture";
        return out;
    }
    if (e.api == "openai") {
        json body = {{"model", e.model}, {"prompt", prompt}, {"n", 1}, {"size", e.extra.value("size", std::string("1024x1024"))}};
        Headers h = {{"content-type", "application/json"}};
        if (!key.empty()) h.push_back({"authorization", "Bearer " + key});
        HttpResponse r = httpRequest("POST", e.url + "/images/generations", h, body.dump(), 300, cancel);
        if (!r.ok()) { out.error = r.summary(); return out; }
        json j = json::parse(r.body, nullptr, false);
        if (j.is_object() && j.contains("data") && j["data"].is_array() && !j["data"].empty()) {
            const json& d = j["data"][0];
            if (d.contains("b64_json") && d["b64_json"].is_string()) { out.text = base64Decode(d["b64_json"].get<std::string>()); out.ok = !out.text.empty(); return out; }
            if (d.contains("url") && d["url"].is_string()) return download(d["url"].get<std::string>(), cancel);
        }
        out.error = "the image model returned no picture";
        return out;
    }
    out.error = "unknown image api '" + e.api + "', use 'openai' or 'gemini'";
    return out;
}

Reply generateMesh(const Config& cfg, const std::string& prompt, const Picture* picture, const Progress& progress, const std::atomic<bool>* cancel) {
    const Endpoint& e = cfg.mesh;
    if (!e.configured()) { Reply r; r.error = "no 3D model service is configured"; return r; }
    if (e.api == "tripo") return meshTripo(cfg, e, prompt, picture, progress, cancel);
    Reply r;
    r.error = "unknown 3D api '" + e.api + "'. Built in: 'tripo'. Add another in providers.cpp (see docs/PROVIDERS.md)";
    return r;
}

Reply generateMotionBvh(const Config& cfg, const std::string& prompt, float seconds, const std::atomic<bool>* cancel) {
    Reply out;
    const Endpoint& e = cfg.motion;
    if (!e.configured()) { out.error = "no motion model is configured"; return out; }
    if (e.api != "bvh-http") { out.error = "unknown motion api '" + e.api + "'. Built in: 'bvh-http'"; return out; }
    json body = {{"prompt", prompt}, {"seconds", seconds}};
    if (!e.model.empty()) body["model"] = e.model;
    Headers h = {{"content-type", "application/json"}};
    std::string key = cfg.key(e);
    if (!key.empty()) h.push_back({"authorization", "Bearer " + key});
    HttpResponse r = httpRequest("POST", e.url, h, body.dump(), 600, cancel);
    if (!r.ok()) { out.error = r.summary(); return out; }
    // The service may answer with the BVH text itself, or JSON holding it or a link to it.
    if (r.body.find("HIERARCHY") != std::string::npos && r.body.find("MOTION") != std::string::npos && r.body.find('{') > r.body.find("HIERARCHY")) { out.ok = true; out.text = r.body; return out; }
    json j = json::parse(r.body, nullptr, false);
    if (j.is_object()) {
        if (j.contains("bvh") && j["bvh"].is_string()) { out.ok = true; out.text = j["bvh"].get<std::string>(); return out; }
        if (j.contains("url") && j["url"].is_string()) return download(j["url"].get<std::string>(), cancel);
    }
    if (r.body.find("HIERARCHY") != std::string::npos) { out.ok = true; out.text = r.body; return out; }
    out.error = "the motion service did not return BVH data";
    return out;
}

std::string testRole(const Config& cfg, const std::string& role) {
    if (role == "llm" || role == "vision") {
        const Endpoint& e = role == "llm" ? cfg.llm : cfg.visionOrLlm();
        if (!e.configured()) return "not set";
        Reply r = llmChat(cfg, e, "", {{"user", "Reply with the single word: ready", {}}});
        return r.ok ? "working (" + e.model + ")" : "failed: " + r.error;
    }
    if (role == "mesh") {
        const Endpoint& e = cfg.mesh;
        if (!e.configured()) return "not set";
        if (e.api != "tripo") return "unknown api '" + e.api + "'";
        HttpResponse r = httpRequest("GET", e.url + "/user/balance", {{"authorization", "Bearer " + cfg.key(e)}}, {}, 30);
        json j = json::parse(r.body, nullptr, false);
        if (r.ok() && j.is_object() && j.contains("data")) return "working, " + std::to_string(j["data"].value("balance", 0)) + " credits left";
        return "failed: " + r.summary();
    }
    if (role == "image") {
        const Endpoint& e = cfg.image;
        if (!e.configured()) return "not set";
        if (cfg.key(e).empty() && !e.keyEnv.empty()) return "no key in " + e.keyEnv;
        return "set (" + e.model + "), not tested: a test would generate a picture";
    }
    if (role == "motion") {
        const Endpoint& e = cfg.motion;
        if (!e.configured()) return "not set";
        return "set, not tested: a test would generate a motion";
    }
    return "?";
}

}  // namespace px
