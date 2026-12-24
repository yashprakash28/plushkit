#include "providers.h"
#include <chrono>
#include <cstdlib>
#include <thread>
#include <windows.h>
#include <algorithm>
#include "http.h"
#include "process.h"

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
    // A command-line tool has a command where a service has an address. It is kept in `url`.
    if (e.api == "cli" && e.url.empty() && j.contains("command") && j["command"].is_string()) e.url = j["command"].get<std::string>();
    for (auto it = j.begin(); it != j.end(); ++it)
        if (it.key() != "api" && it.key() != "url" && it.key() != "model" && it.key() != "key_env" && it.key() != "command") e.extra[it.key()] = it.value();
    return e;
}

json writeEndpoint(const Endpoint& e) {
    json j = e.extra.is_object() ? e.extra : json::object();
    j["api"] = e.api; j["url"] = e.url; j["model"] = e.model; j["key_env"] = e.keyEnv;
    if (e.api == "cli") { j["command"] = e.url; j["url"] = ""; }
    return j;
}

std::string dataUrl(const Picture& p) { return "data:" + (p.mime.empty() ? std::string("image/png") : p.mime) + ";base64," + base64Encode(p.bytes); }

bool cancelled(const std::atomic<bool>* c) { return c && c->load(); }

// ---- office gateways ---------------------------------------------------------------------------
// A gateway in front of a model often wants its key in a header of its own, or lives at a
// path of its own. Two optional fields in a row of providers.json cover that:
//   "headers": {"api-key": "{key}", "x-team": "tv-ux"}    sent with every request, {key} = the key
//   "path": "/chat/completions?api-version=..."           replaces the standard path. "" = the url is complete
// Returns true when one of the headers carried the key, so the standard one is left out.
bool gatewayHeaders(const Endpoint& e, const std::string& key, Headers& headers) {
    bool carried = false;
    if (!e.extra.contains("headers") || !e.extra["headers"].is_object()) return false;
    for (auto it = e.extra["headers"].begin(); it != e.extra["headers"].end(); ++it) {
        if (!it.value().is_string()) continue;
        std::string value = it.value().get<std::string>();
        for (size_t at = value.find("{key}"); at != std::string::npos; at = value.find("{key}", at + key.size())) { value.replace(at, 5, key); carried = true; }
        headers.push_back({it.key(), value});
    }
    return carried;
}

std::string gatewayUrl(const Endpoint& e, const std::string& standardPath) {
    if (e.extra.contains("path") && e.extra["path"].is_string()) return e.url + e.extra["path"].get<std::string>();
    if (e.url.size() >= standardPath.size() && e.url.compare(e.url.size() - standardPath.size(), standardPath.size(), standardPath) == 0) return e.url;  // already complete
    return e.url + standardPath;
}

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
    // Anthropic's own API takes x-api-key. A gateway in front of it usually wants a bearer token,
    // or a header of its own ("headers" in the row).
    if (gatewayHeaders(e, key, headers)) {}
    else if (e.extra.value("auth", std::string("x-api-key")) == "bearer") headers.push_back({"authorization", "Bearer " + key});
    else headers.push_back({"x-api-key", key});
    // Ask the API to re-run a declined request on a fallback model. Only Anthropic's own
    // endpoint knows this option, and it can be switched off with "fallbacks": false.
    bool fallbacks = e.url.find("api.anthropic.com") != std::string::npos && e.extra.value("fallbacks", true);
    for (int attempt = 0; attempt < 2; ++attempt) {
        json send = body;
        Headers h = headers;
        if (fallbacks) { send["fallbacks"] = "default"; h.push_back({"anthropic-beta", "server-side-fallback-2026-07-01"}); }
        HttpResponse r = httpRequest("POST", gatewayUrl(e, "/v1/messages"), h, send.dump(), 300, cancel);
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
    if (!gatewayHeaders(e, key, headers) && !key.empty()) headers.push_back({"authorization", "Bearer " + key});
    HttpResponse r = httpRequest("POST", gatewayUrl(e, "/chat/completions"), headers, body.dump(), 300, cancel);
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

// ---- LLM: a command-line tool (Gemini CLI, Codex CLI, Claude Code, ...) ------------------------
// For where there is no API key to give the app, but a command-line AI tool is installed and
// signed in. The row's command is run once per request, through cmd.exe so that .cmd launchers
// work. The whole request goes to its standard input; what it prints is the reply.
//   "llm": {"api": "cli", "command": "gemini -p \"Answer the request on standard input.\"", "model": "", "key_env": ""}
// {model} in the command is replaced by the row's model. "timeout" (seconds, default 300) is optional.
// If the row names a key and one is saved, the tool gets it as an environment variable of that name.
Reply chatCli(const Config& cfg, const Endpoint& e, const std::string& system, const std::vector<ChatTurn>& turns, const std::atomic<bool>* cancel) {
    Reply out;
    for (auto& t : turns)
        if (!t.pictures.empty()) { out.error = "A command-line tool cannot be shown pictures. To use a reference video, connect a vision model in Settings."; return out; }
    // one text: the instructions, then the conversation so far
    std::string prompt = system;
    if (!prompt.empty()) prompt += "\n\n";
    if (turns.size() == 1) prompt += turns[0].text;
    else {
        prompt += "THE CONVERSATION SO FAR\n";
        for (auto& t : turns) prompt += (t.role == "assistant" ? "\nYOU REPLIED:\n" : "\nREQUEST:\n") + t.text + "\n";
        prompt += "\nNow answer the last request.";
    }
    prompt += "\n";
    const std::string work = cfg.root + "/library/.cli";  // a folder of its own: such tools like to look around
    CreateDirectoryW(widen(cfg.root + "/library").c_str(), nullptr);
    CreateDirectoryW(widen(work).c_str(), nullptr);
    if (!writeFile(work + "/request.txt", prompt)) { out.error = "cannot write library/.cli/request.txt"; return out; }
    std::string command = e.url;
    for (size_t at = command.find("{model}"); at != std::string::npos; at = command.find("{model}", at + e.model.size())) command.replace(at, 7, e.model);
    std::string key = cfg.key(e);
    if (!e.keyEnv.empty() && !key.empty()) SetEnvironmentVariableW(widen(e.keyEnv).c_str(), widen(key).c_str());
    int timeout = 300;
    if (e.extra.contains("timeout") && e.extra["timeout"].is_number()) timeout = std::max(5, e.extra["timeout"].get<int>());
    // /s: cmd takes everything between the outer quotes as it is, inner quotes included
    ProcessResult run = runProcess("cmd.exe /d /s /c \"" + command + "\"", work, work + "/request.txt", work + "/reply.txt", work + "/errors.txt", timeout, cancel);
    if (run.cancelled || cancelled(cancel)) { out.error = "cancelled"; return out; }
    if (!run.started) { out.error = "The command could not be started. Check it in Settings: " + command; return out; }
    if (run.timedOut) { out.error = "The command did not finish within " + std::to_string(timeout) + " seconds: " + command; return out; }
    std::string text = readFile(work + "/reply.txt");
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
        std::string why = readFile(work + "/errors.txt").substr(0, 300);
        for (char& c : why)
            if (c == '\n' || c == '\r') c = ' ';
        out.error = "The command printed no answer (exit code " + std::to_string(run.code) + "). " +
                    (why.empty() ? "Run it once in a terminal to see whether it is installed and signed in: " + command : "It said: " + why);
        return out;
    }
    // Asked for JSON output, such tools wrap the answer: {"response": "..."}. Take it out.
    json wrapped = json::parse(text, nullptr, false);
    if (wrapped.is_object())
        for (const char* k : {"response", "result", "output", "text"})
            if (wrapped.contains(k) && wrapped[k].is_string()) { text = wrapped[k].get<std::string>(); break; }
    out.ok = true;
    out.text = std::move(text);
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
    blenderPath = j.value("blender", json::object()).value("path", std::string());
}

bool Config::save(std::string* err) const {
    json j = {{"_about", "One row per AI role. See docs/PROVIDERS.md. Keys never go in this file: they live in config/keys.json or in environment variables."},
              {"llm", writeEndpoint(llm)}, {"vision", writeEndpoint(vision)}, {"image", writeEndpoint(image)},
              {"mesh", writeEndpoint(mesh)}, {"blender", {{"path", blenderPath}}}};
    if (!writeFile(root + "/config/providers.json", j.dump(1))) { if (err) *err = "cannot write config/providers.json"; return false; }
    return true;
}

Endpoint& Config::role(const std::string& name) {
    if (name == "vision") return vision;
    if (name == "image") return image;
    if (name == "mesh") return mesh;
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
    if (e.api == "cli") return chatCli(cfg, e, system, turns, cancel);
    Reply r;
    r.error = "unknown LLM api '" + e.api + "', use 'anthropic', 'openai' or 'cli'";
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
    return "?";
}

}  // namespace px
