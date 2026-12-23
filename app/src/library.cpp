// Character library, built-in motion bank and the pipeline that creates a character.
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <random>
#include "http.h"
#include "studio.h"

namespace fs = std::filesystem;

namespace px {

// ---- small helpers ----------------------------------------------------------------------
std::string dataRoot() {
    wchar_t buf[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    fs::path dir = fs::path(buf).parent_path();
    for (int up = 0; up < 3; ++up) {
        if (fs::exists(dir / "assets" / "motions")) break;
        dir = dir.parent_path();
    }
    std::string s = narrow(dir.wstring());
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

std::string timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tm);
    return b;
}

std::string slug(const std::string& text) {
    std::string s;
    for (unsigned char c : text) {
        if (std::isalnum(c)) s.push_back((char)std::tolower(c));
        else if (!s.empty() && s.back() != '-') s.push_back('-');
    }
    while (!s.empty() && s.back() == '-') s.pop_back();
    if (s.size() > 32) s.resize(32);
    return s.empty() ? "plush" : s;
}

static fs::path upath(const std::string& utf8) { return fs::path(widen(utf8)); }

// ---- library ----------------------------------------------------------------------------
void Library::open(const std::string& root) {
    dir_ = root + "/library";
    std::error_code ec;
    fs::create_directories(upath(dir_), ec);
    items.clear();
    for (auto& entry : fs::directory_iterator(upath(dir_), ec)) {
        if (!entry.is_directory()) continue;
        std::string id = narrow(entry.path().filename().wstring());
        json m = json::parse(readFile(dir_ + "/" + id + "/meta.json"), nullptr, false);
        if (!m.is_object() || !fs::exists(entry.path() / "model.glb")) continue;
        auto item = std::make_unique<LibraryItem>();
        item->id = id;
        item->name = m.value("name", id);
        item->prompt = m.value("prompt", std::string());
        item->source = m.value("source", std::string());
        item->created = m.value("created", std::string());
        item->triangles = m.value("triangles", (size_t)0);
        item->fitNotes = m.value("notes", json::array());
        items.push_back(std::move(item));
    }
    std::sort(items.begin(), items.end(), [](auto& a, auto& b) { return a->created < b->created; });
}

LibraryItem* Library::find(const std::string& id) {
    for (auto& i : items)
        if (i->id == id) return i.get();
    return nullptr;
}

Character* Library::load(LibraryItem& item, std::string* err) {
    if (item.character) return item.character.get();
    auto ch = std::make_unique<Character>();
    ch->id = item.id;
    ch->name = item.name;
    if (!loadCharacterGlb(*ch, folder(item.id) + "/model.glb", err)) return nullptr;
    ch->id = item.id;
    if (ch->name.empty()) ch->name = item.name;
    item.character = std::move(ch);
    return item.character.get();
}

LibraryItem* Library::add(std::unique_ptr<Character> ch, const json& fitNotes, const std::string& conceptImage, std::string* err) {
    std::mt19937 rng((unsigned)std::chrono::steady_clock::now().time_since_epoch().count());
    std::string id;
    do {
        char hex[8];
        std::snprintf(hex, sizeof hex, "%04x", (unsigned)(rng() & 0xffff));
        id = slug(ch->name) + "-" + hex;
    } while (fs::exists(upath(folder(id))));
    std::error_code ec;
    fs::create_directories(upath(folder(id)), ec);
    ch->id = id;
    if (!saveCharacterGlb(*ch, folder(id) + "/model.glb", err)) return nullptr;
    auto item = std::make_unique<LibraryItem>();
    item->id = id; item->name = ch->name; item->prompt = ch->prompt; item->source = ch->source;
    item->created = timestamp(); item->triangles = ch->triangles(); item->fitNotes = fitNotes;
    json meta = {{"id", id}, {"name", item->name}, {"prompt", item->prompt}, {"source", item->source},
                 {"created", item->created}, {"triangles", item->triangles}, {"notes", fitNotes}};
    writeFile(folder(id) + "/meta.json", meta.dump(1));
    if (!conceptImage.empty()) {
        bool jpeg = conceptImage.size() > 2 && (unsigned char)conceptImage[0] == 0xFF && (unsigned char)conceptImage[1] == 0xD8;
        writeFile(folder(id) + (jpeg ? "/concept.jpg" : "/concept.png"), conceptImage);
    }
    item->character = std::move(ch);
    items.push_back(std::move(item));
    return items.back().get();
}

bool Library::remove(const std::string& id) {
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i]->id == id) {
            std::error_code ec;
            fs::remove_all(upath(folder(id)), ec);
            items.erase(items.begin() + i);
            return !ec;
        }
    return false;
}

// ---- motion bank ------------------------------------------------------------------------
bool MotionBank::load(const std::string& file, std::string* err) {
    json j = json::parse(readFile(file), nullptr, false);
    if (!j.is_object() || !j.contains("motions")) { if (err) *err = "cannot read " + file; return false; }
    for (auto& m : j["motions"]) {
        BankMotion b;
        b.name = m.value("name", std::string());
        b.kind = m.value("kind", std::string("action"));
        if (m.contains("tags")) for (auto& t : m["tags"]) b.tags.push_back(t.get<std::string>());
        ScriptCheck c = validateScript(m.value("script", json::object()));
        if (!c.problems.empty()) { if (err) *err += b.name + ": " + c.problems[0] + ". "; continue; }
        b.script = c.clean;
        motions.push_back(std::move(b));
    }
    return !motions.empty();
}

const BankMotion* MotionBank::find(const std::string& name) const {
    for (auto& m : motions)
        if (m.name == name) return &m;
    return nullptr;
}

const BankMotion* MotionBank::match(const std::string& prompt, float* confidence) const {
    std::vector<std::string> words;
    std::string w;
    for (unsigned char c : prompt + " ") {
        if (std::isalnum(c) || c == '\'') w.push_back((char)std::tolower(c));
        else if (!w.empty()) { words.push_back(w); w.clear(); }
    }
    const BankMotion* best = nullptr;
    float bestScore = 0;
    for (auto& m : motions) {
        if (m.kind != "action") continue;
        float score = 0;
        for (size_t i = 0; i < words.size(); ++i)
            for (auto& t : m.tags)
                if (words[i] == t) score += 1.f + .5f / (1.f + (float)i);  // earlier words count a little more
        if (score > bestScore) { bestScore = score; best = &m; }
    }
    if (confidence) *confidence = bestScore > 0 ? std::min(1.f, bestScore / 2.f) : 0;
    return best;
}

// ---- creating a character ---------------------------------------------------------------
static const char* kConceptPrompt =
    "Product photo of one cute chubby plush toy: %s. A stuffed animal with soft short fur. It stands upright on two short legs, "
    "facing the camera straight on, in a T-pose: both arms stretched straight out sideways, level with the shoulders, far from the body. Legs apart. Big round head, simple "
    "smooth rounded shapes, no clothes, no accessories. The face is completely blank: no eyes, no nose, no mouth. Full body in frame, "
    "symmetrical, plain light grey background, soft even light.";

static const char* kMeshPrompt =
    "A cute chubby plush toy %s, stuffed animal, soft short fur. Standing upright on two short legs, facing forward, in a T-pose: both arms stretched "
    "straight out sideways, level with the shoulders, far from the body. Legs apart. Big round head with a blank face (no eyes, no mouth), simple smooth shapes. "
    "Full body, symmetrical.";

static std::string fill(const char* pattern, const std::string& what) {
    std::string p = pattern;
    size_t at = p.find("%s");
    return at == std::string::npos ? p : p.replace(at, 2, what);
}

// "a small orange fox with a white tummy" -> "Small Orange Fox"
static std::string niceName(const std::string& prompt) {
    std::vector<std::string> words;
    std::string w;
    for (char c : prompt + " ") {
        if (c == ' ' || c == ',' || c == '.') { if (!w.empty()) words.push_back(w); w.clear(); }
        else w.push_back(c);
    }
    std::string out;
    for (auto& word : words) {
        std::string lower = word;
        for (char& c : lower) c = (char)std::tolower((unsigned char)c);
        if (out.empty() && (lower == "a" || lower == "an" || lower == "the")) continue;
        if (lower == "with" || lower == "who" || lower == "that" || out.size() + word.size() > 22) break;
        word[0] = (char)std::toupper((unsigned char)word[0]);
        out += (out.empty() ? "" : " ") + word;
    }
    return out.empty() ? "Plush" : out;
}

CreateResult rigMesh(const std::string& data, bool isPath, const std::string& name, const std::string& prompt,
                     const std::string& source, const FitOptions& fit, const Step& step) {
    CreateResult out;
    std::string path = data;
    if (!isPath) {
        path = dataRoot() + "/library/.incoming.glb";
        if (!writeFile(path, data)) { out.error = "cannot write a temporary file in the library folder"; return out; }
        out.rawGlb = data;
    }
    auto ch = std::make_unique<Character>();
    std::string note;
    bool loaded = loadRawGlb(*ch, path, &note);
    if (!isPath) { std::error_code ec; fs::remove(upath(path), ec); }
    if (!loaded) { out.error = note; return out; }
    if (!note.empty()) out.notes.push_back(note);
    ch->name = name; ch->prompt = prompt; ch->source = source;
    FitReport report;
    if (!autoFit(*ch, fit, report, step)) { out.error = "could not rig this model: " + report.error; return out; }
    for (auto& n : report.notes) out.notes.push_back(n);
    out.character = std::move(ch);
    out.ok = true;
    return out;
}

CreateResult createCharacter(const Config& cfg, const CreateRequest& req, const Step& step, const std::atomic<bool>* cancel) {
    CreateResult out;
    auto say = [&](float f, const std::string& s) { if (step) step(f, s); };
    std::string name = req.name.empty() ? niceName(req.prompt) : req.name;

    if (!req.species.empty()) {  // built-in generator, no AI
        say(.1f, "shaping the body");
        auto ch = std::make_unique<Character>();
        ch->name = name; ch->prompt = req.prompt; ch->source = "built-in shape (" + req.species + ")";
        buildPlushBody(speciesByName(req.species), *ch);
        say(.4f, "binding the body to the skeleton");
        computeSkinWeights(*ch, [&](float f) { say(.4f + f * .5f, "binding the body to the skeleton"); });
        addFace(*ch);
        out.character = std::move(ch);
        out.ok = true;
        return out;
    }
    if (!req.meshFile.empty()) {
        return rigMesh(req.meshFile, true, name, req.prompt, "imported file", req.fit,
                       [&](float f, const std::string& s) { say(f, s); });
    }
    if (!cfg.mesh.configured()) { out.error = "No 3D service is connected. Pick a built-in shape, import a GLB file, or add a 3D service in Settings."; return out; }

    Picture picture = req.picture;
    if (picture.bytes.empty() && req.makeConcept && cfg.image.configured()) {
        say(.03f, "painting a concept picture");
        Reply img = generateImage(cfg, fill(kConceptPrompt, req.prompt), cancel);
        if (img.ok) {
            picture.bytes = img.text;
            picture.mime = (unsigned char)img.text[0] == 0xFF ? "image/jpeg" : "image/png";
        } else out.notes.push_back("concept picture failed (" + img.error + "): the 3D service worked from the text instead");
    }
    out.conceptImage = picture.bytes;
    say(.08f, "asking the 3D service for a model (about 1 to 3 minutes)");
    Reply mesh = generateMesh(cfg, fill(kMeshPrompt, req.prompt), picture.bytes.empty() ? nullptr : &picture,
                              [&](float f, const std::string& s) { say(.08f + f * .62f, s); }, cancel);
    if (!mesh.ok) { out.error = mesh.error; return out; }
    std::string conceptBytes = out.conceptImage;
    std::vector<std::string> notes = out.notes;
    out = rigMesh(mesh.text, false, name, req.prompt, cfg.mesh.api + (picture.bytes.empty() ? " text-to-3D" : " image-to-3D"), req.fit,
                  [&](float f, const std::string& s) { say(.72f + f * .28f, s); });
    out.conceptImage = conceptBytes;
    out.notes.insert(out.notes.begin(), notes.begin(), notes.end());
    return out;
}

}  // namespace px
