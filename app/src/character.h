// A character: meshes skinned to the standard skeleton, plus its library record.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "mathx.h"
#include "rig.h"

namespace px {

struct Vertex {
    Vec3 pos, nrm;
    float u = 0, v = 0;
    float r = 1, g = 1, b = 1;
    uint8_t joints[4] = {0, 0, 0, 0};
    float weights[4] = {1, 0, 0, 0};
};

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::vector<uint8_t> encoded;  // original PNG or JPEG bytes when we have them (kept for export)
    std::string mime;
};

enum class Surface { Plush, Glossy, Matte };  // plush = soft fabric with a fuzzy rim

struct MeshPart {
    std::string name;
    std::vector<Vertex> verts;
    std::vector<uint32_t> indices;
    int image = -1;  // index into Character::images, -1 = vertex colours only
    Surface surface = Surface::Plush;
    // GPU handles, owned by the renderer
    unsigned vao = 0, vbo = 0, ebo = 0;
};

struct Character {
    std::string id, name;
    std::string prompt, source;  // what it was made from: "built-in", "tripo text_to_model", ...
    Rig rig;
    std::vector<MeshPart> parts;
    std::vector<Image> images;
    std::vector<unsigned> textures;  // GPU, parallel to images
    unsigned thumbnail = 0;          // GPU texture for the library grid
    size_t triangles() const {
        size_t n = 0;
        for (auto& p : parts) n += p.indices.size() / 3;
        return n;
    }
};

// ---- building blocks (meshgen.cpp, skin.cpp, face.cpp) -----------------------------------
struct Species {
    std::string name = "bear";
    Vec3 fur{.80f, .58f, .38f}, accent{.96f, .88f, .74f};
    std::string ears = "round";  // round | long | pointy | floppy
    std::string tail = "nub";    // nub | long | puff
    float headSize = 1, chubby = 1;
};
Species speciesByName(const std::string& name);  // bear, bunny, cat, puppy, panda
std::vector<std::string> speciesNames();

// Built-in generator: soft blobs -> mesh. Fills rig and the body part, no skin weights yet.
void buildPlushBody(const Species& sp, Character& out);

// Skin weights for the body from the rig, by distance measured through the inside of the mesh.
void computeSkinWeights(Character& ch, const std::function<void(float)>& progress = {});

// Adds animated eyes, brows and mouth onto the front of the head. Needs rig landmarks.
void addFace(Character& ch);

// GLB in and out (glbio.cpp)
bool saveCharacterGlb(const Character& ch, const std::string& path, std::string* err = nullptr);
bool loadCharacterGlb(Character& ch, const std::string& path, std::string* err = nullptr);
// Loads any GLB as plain geometry (for AI meshes that have no rig yet).
bool loadRawGlb(Character& ch, const std::string& path, std::string* err = nullptr);

}  // namespace px
