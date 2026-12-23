// GLB (binary glTF 2.0) reading and writing.
// Characters are stored as ordinary skinned GLB files, so they open in Blender, Unity, Unreal
// or any glTF viewer. The few things glTF has no place for (bone tips, the face size, where
// the character came from) go into the scene's "extras".
#include <cstdio>
#include <cstring>
#include <fstream>
#include "cgltf.h"
#include "json.hpp"
#include "stb_image.h"
#include "stb_image_write.h"
#include "character.h"
#include "motion.h"

namespace px {

using json = nlohmann::json;

bool exportGlb(const Character& ch, const std::vector<const Clip*>& clips, const std::string& path, std::string* err);

namespace {

struct Builder {
    json j;
    std::vector<uint8_t> bin;
    int view(const void* data, size_t bytes, int target = 0) {
        while (bin.size() % 4) bin.push_back(0);
        json v = {{"buffer", 0}, {"byteOffset", bin.size()}, {"byteLength", bytes}};
        if (target) v["target"] = target;
        const uint8_t* p = (const uint8_t*)data;
        bin.insert(bin.end(), p, p + bytes);
        j["bufferViews"].push_back(v);
        return (int)j["bufferViews"].size() - 1;
    }
    int accessor(const void* data, size_t count, int componentType, const char* type, size_t bytesEach, int target = 0) {
        json a = {{"bufferView", view(data, count * bytesEach, target)}, {"componentType", componentType}, {"count", count}, {"type", type}};
        j["accessors"].push_back(a);
        return (int)j["accessors"].size() - 1;
    }
};

void pngToVector(void* ctx, void* data, int size) {
    auto* out = (std::vector<uint8_t>*)ctx;
    out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
}

const char* surfaceName(Surface s) { return s == Surface::Glossy ? "glossy" : (s == Surface::Matte ? "matte" : "plush"); }

}  // namespace

bool exportGlb(const Character& ch, const std::vector<const Clip*>& clips, const std::string& path, std::string* err) {
    Builder b;
    json& j = b.j;
    j["asset"] = {{"version", "2.0"}, {"generator", "Plush Studio"}};
    j["bufferViews"] = json::array();
    j["accessors"] = json::array();
    const Rig& rig = ch.rig;

    // joints
    json nodes = json::array();
    for (int i = 0; i < BONE_COUNT; ++i) {
        Vec3 o = rig.offset(i);
        nodes.push_back({{"name", BONE_NAME[i]}, {"translation", {o.x, o.y, o.z}}});
    }
    for (int i = 0; i < BONE_COUNT; ++i)
        if (BONE_PARENT[i] >= 0) nodes[BONE_PARENT[i]]["children"].push_back(i);
    std::vector<float> inverseBind;
    json jointList = json::array();
    for (int i = 0; i < BONE_COUNT; ++i) {
        Mat4 m = translation(-rig.rest[i]);
        inverseBind.insert(inverseBind.end(), m.m, m.m + 16);
        jointList.push_back(i);
    }
    j["skins"] = {{{"joints", jointList}, {"skeleton", 0}, {"inverseBindMatrices", b.accessor(inverseBind.data(), BONE_COUNT, 5126, "MAT4", 64)}}};

    // images
    j["images"] = json::array(); j["textures"] = json::array(); j["samplers"] = {{{"magFilter", 9729}, {"minFilter", 9987}}};
    for (auto& img : ch.images) {
        std::vector<uint8_t> bytes = img.encoded;
        std::string mime = img.mime;
        if (bytes.empty() && !img.rgba.empty()) { stbi_write_png_to_func(pngToVector, &bytes, img.w, img.h, 4, img.rgba.data(), img.w * 4); mime = "image/png"; }
        j["images"].push_back({{"bufferView", b.view(bytes.data(), bytes.size())}, {"mimeType", mime.empty() ? "image/png" : mime}});
        j["textures"].push_back({{"source", j["images"].size() - 1}, {"sampler", 0}});
    }

    // meshes
    j["materials"] = json::array(); j["meshes"] = json::array();
    json sceneNodes = {0};
    for (auto& part : ch.parts) {
        if (part.verts.empty()) continue;
        size_t n = part.verts.size();
        std::vector<float> pos(n * 3), nrm(n * 3), uv(n * 2), col(n * 3), wgt(n * 4);
        std::vector<uint8_t> jnt(n * 4);
        Vec3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
        for (size_t i = 0; i < n; ++i) {
            const Vertex& v = part.verts[i];
            Vec3 nn = normalize(v.nrm);
            std::memcpy(&pos[i * 3], &v.pos, 12); std::memcpy(&nrm[i * 3], &nn, 12);
            uv[i * 2] = v.u; uv[i * 2 + 1] = v.v;
            col[i * 3] = v.r; col[i * 3 + 1] = v.g; col[i * 3 + 2] = v.b;
            std::memcpy(&jnt[i * 4], v.joints, 4); std::memcpy(&wgt[i * 4], v.weights, 16);
            lo = vmin(lo, v.pos); hi = vmax(hi, v.pos);
        }
        json attr;
        attr["POSITION"] = b.accessor(pos.data(), n, 5126, "VEC3", 12, 34962);
        j["accessors"].back()["min"] = {lo.x, lo.y, lo.z};
        j["accessors"].back()["max"] = {hi.x, hi.y, hi.z};
        attr["NORMAL"] = b.accessor(nrm.data(), n, 5126, "VEC3", 12, 34962);
        attr["TEXCOORD_0"] = b.accessor(uv.data(), n, 5126, "VEC2", 8, 34962);
        attr["COLOR_0"] = b.accessor(col.data(), n, 5126, "VEC3", 12, 34962);
        attr["JOINTS_0"] = b.accessor(jnt.data(), n, 5121, "VEC4", 4, 34962);
        attr["WEIGHTS_0"] = b.accessor(wgt.data(), n, 5126, "VEC4", 16, 34962);
        int indices = b.accessor(part.indices.data(), part.indices.size(), 5125, "SCALAR", 4, 34963);
        json pbr = {{"metallicFactor", 0.0}, {"roughnessFactor", part.surface == Surface::Glossy ? 0.15 : 1.0}};
        if (part.image >= 0 && part.image < (int)ch.images.size()) pbr["baseColorTexture"] = {{"index", part.image}};
        j["materials"].push_back({{"name", surfaceName(part.surface)}, {"pbrMetallicRoughness", pbr}, {"doubleSided", true}});
        j["meshes"].push_back({{"name", part.name}, {"primitives", {{{"attributes", attr}, {"indices", indices}, {"material", j["materials"].size() - 1}}}}});
        nodes.push_back({{"name", part.name}, {"mesh", j["meshes"].size() - 1}, {"skin", 0}});
        sceneNodes.push_back(nodes.size() - 1);
    }
    j["nodes"] = nodes;

    // animations
    if (!clips.empty()) j["animations"] = json::array();
    for (const Clip* clip : clips) {
        if (!clip || clip->frames.empty()) continue;
        size_t frames = clip->frames.size();
        std::vector<float> times(frames);
        for (size_t f = 0; f < frames; ++f) times[f] = (float)f / clip->fps;
        int input = b.accessor(times.data(), frames, 5126, "SCALAR", 4);
        j["accessors"].back()["min"] = {0.0};
        j["accessors"].back()["max"] = {times.back()};
        json anim = {{"name", clip->name.empty() ? "motion" : clip->name}, {"samplers", json::array()}, {"channels", json::array()}};
        auto channel = [&](int bone, const char* pathName, const std::vector<float>& data, const char* type, size_t bytes) {
            int out = b.accessor(data.data(), frames, 5126, type, bytes);
            anim["samplers"].push_back({{"input", input}, {"output", out}, {"interpolation", "LINEAR"}});
            anim["channels"].push_back({{"sampler", anim["samplers"].size() - 1}, {"target", {{"node", bone}, {"path", pathName}}}});
        };
        for (int bone = 0; bone < BONE_COUNT; ++bone) {
            std::vector<float> t(frames * 3), r(frames * 4), s(frames * 3);
            bool moveT = false, moveS = false, moveR = false;
            for (size_t f = 0; f < frames; ++f) {
                const TRS& x = clip->frames[f][bone];
                std::memcpy(&t[f * 3], &x.t, 12); std::memcpy(&r[f * 4], &x.r, 16); std::memcpy(&s[f * 3], &x.s, 12);
                moveT |= length(x.t - clip->frames[0][bone].t) > 1e-6f;
                moveS |= length(x.s - Vec3(1, 1, 1)) > 1e-5f;
                moveR |= std::fabs(x.r.w) < .999999f;
            }
            if (moveR) channel(bone, "rotation", r, "VEC4", 16);
            if (moveT || length(clip->frames[0][bone].t - rig.offset(bone)) > 1e-6f) channel(bone, "translation", t, "VEC3", 12);
            if (moveS) channel(bone, "scale", s, "VEC3", 12);
        }
        if (!anim["channels"].empty()) j["animations"].push_back(anim);
    }

    json tips = json::object();
    for (int i = 0; i < BONE_COUNT; ++i) tips[BONE_NAME[i]] = {rig.tip[i].x, rig.tip[i].y, rig.tip[i].z};
    json extras = {{"plush", {{"version", 1}, {"name", ch.name}, {"prompt", ch.prompt}, {"source", ch.source}, {"height", rig.height}, {"faceSize", rig.faceSize}, {"tips", tips}}}};
    j["scenes"] = {{{"nodes", sceneNodes}, {"extras", extras}}};
    j["scene"] = 0;
    while (b.bin.size() % 4) b.bin.push_back(0);
    j["buffers"] = {{{"byteLength", b.bin.size()}}};

    std::string text = j.dump();
    while (text.size() % 4) text.push_back(' ');
    std::ofstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot write " + path; return false; }
    uint32_t header[3] = {0x46546C67, 2, (uint32_t)(12 + 8 + text.size() + 8 + b.bin.size())};
    uint32_t jsonChunk[2] = {(uint32_t)text.size(), 0x4E4F534A}, binChunk[2] = {(uint32_t)b.bin.size(), 0x004E4942};
    f.write((char*)header, 12); f.write((char*)jsonChunk, 8); f.write(text.data(), (std::streamsize)text.size());
    f.write((char*)binChunk, 8); f.write((char*)b.bin.data(), (std::streamsize)b.bin.size());
    return (bool)f;
}

bool saveCharacterGlb(const Character& ch, const std::string& path, std::string* err) { return exportGlb(ch, {}, path, err); }

namespace {

struct Loaded {
    cgltf_data* data = nullptr;
    ~Loaded() { if (data) cgltf_free(data); }
};

bool open(Loaded& l, const std::string& path, std::string* err) {
    cgltf_options options{};
    if (cgltf_parse_file(&options, path.c_str(), &l.data) != cgltf_result_success) { if (err) *err = "not a readable GLB: " + path; return false; }
    if (cgltf_load_buffers(&options, l.data, path.c_str()) != cgltf_result_success) { if (err) *err = "could not load GLB buffers: " + path; return false; }
    return true;
}

void readImages(cgltf_data* d, Character& ch, std::string* note) {
    for (cgltf_size i = 0; i < d->images_count; ++i) {
        Image img;
        const cgltf_image& src = d->images[i];
        if (src.buffer_view) {
            const uint8_t* p = (const uint8_t*)src.buffer_view->buffer->data + src.buffer_view->offset;
            img.encoded.assign(p, p + src.buffer_view->size);
            img.mime = src.mime_type ? src.mime_type : "image/png";
            int comp = 0;
            uint8_t* px = stbi_load_from_memory(p, (int)src.buffer_view->size, &img.w, &img.h, &comp, 4);
            if (px) { img.rgba.assign(px, px + (size_t)img.w * img.h * 4); stbi_image_free(px); }
            else if (note) *note += "texture " + std::to_string(i) + " has a format this app cannot read (" + img.mime + "). ";
        }
        ch.images.push_back(std::move(img));
    }
}

// Reads one primitive into a part. `transform` is applied to positions and normals.
void readPrimitive(cgltf_data* d, const cgltf_primitive& prim, const Mat4* transform, const int* jointMap, MeshPart& part) {
    const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr, *col = nullptr, *jnt = nullptr, *wgt = nullptr;
    for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
        const cgltf_attribute& at = prim.attributes[a];
        if (at.type == cgltf_attribute_type_position) pos = at.data;
        else if (at.type == cgltf_attribute_type_normal) nrm = at.data;
        else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) uv = at.data;
        else if (at.type == cgltf_attribute_type_color && at.index == 0) col = at.data;
        else if (at.type == cgltf_attribute_type_joints && at.index == 0) jnt = at.data;
        else if (at.type == cgltf_attribute_type_weights && at.index == 0) wgt = at.data;
    }
    if (!pos) return;
    Vec3 factor(1, 1, 1);
    if (prim.material && prim.material->has_pbr_metallic_roughness) {
        const float* f = prim.material->pbr_metallic_roughness.base_color_factor;
        factor = {f[0], f[1], f[2]};
        const cgltf_texture* tex = prim.material->pbr_metallic_roughness.base_color_texture.texture;
        if (tex && tex->image) part.image = (int)(tex->image - d->images);
    }
    uint32_t base = (uint32_t)part.verts.size();
    for (cgltf_size i = 0; i < pos->count; ++i) {
        Vertex v;
        float f[4] = {0, 0, 0, 0};
        cgltf_accessor_read_float(pos, i, f, 3); v.pos = {f[0], f[1], f[2]};
        if (nrm) { cgltf_accessor_read_float(nrm, i, f, 3); v.nrm = {f[0], f[1], f[2]}; }
        if (uv) { cgltf_accessor_read_float(uv, i, f, 2); v.u = f[0]; v.v = f[1]; }
        v.r = factor.x; v.g = factor.y; v.b = factor.z;
        if (col) { f[0] = f[1] = f[2] = 1; cgltf_accessor_read_float(col, i, f, col->type == cgltf_type_vec4 ? 4 : 3); v.r *= f[0]; v.g *= f[1]; v.b *= f[2]; }
        if (jnt && wgt && jointMap) {
            cgltf_uint q[4] = {0, 0, 0, 0};
            cgltf_accessor_read_uint(jnt, i, q, 4);
            cgltf_accessor_read_float(wgt, i, v.weights, 4);
            for (int k = 0; k < 4; ++k) v.joints[k] = (uint8_t)jointMap[q[k]];
        }
        if (transform) {
            v.pos = transformPoint(*transform, v.pos);
            Vec3 n = v.nrm;
            v.nrm = normalize(Vec3(transform->at(0, 0) * n.x + transform->at(0, 1) * n.y + transform->at(0, 2) * n.z,
                                   transform->at(1, 0) * n.x + transform->at(1, 1) * n.y + transform->at(1, 2) * n.z,
                                   transform->at(2, 0) * n.x + transform->at(2, 1) * n.y + transform->at(2, 2) * n.z));
        }
        part.verts.push_back(v);
    }
    if (prim.indices) {
        for (cgltf_size i = 0; i < prim.indices->count; ++i) part.indices.push_back(base + (uint32_t)cgltf_accessor_read_index(prim.indices, i));
    } else {
        for (cgltf_size i = 0; i < pos->count; ++i) part.indices.push_back(base + (uint32_t)i);
    }
    if (!nrm) {  // no normals in the file: build smooth ones
        for (size_t i = base; i < part.verts.size(); ++i) part.verts[i].nrm = {};
        for (size_t t = 0; t + 2 < part.indices.size(); t += 3) {
            Vertex &a = part.verts[part.indices[t]], &b2 = part.verts[part.indices[t + 1]], &c = part.verts[part.indices[t + 2]];
            Vec3 n = cross(b2.pos - a.pos, c.pos - a.pos);
            a.nrm += n; b2.nrm += n; c.nrm += n;
        }
        for (size_t i = base; i < part.verts.size(); ++i) part.verts[i].nrm = normalize(part.verts[i].nrm);
    }
}

}  // namespace

bool loadCharacterGlb(Character& ch, const std::string& path, std::string* err) {
    Loaded l;
    if (!open(l, path, err)) return false;
    cgltf_data* d = l.data;
    if (d->skins_count == 0) { if (err) *err = "this GLB has no skeleton: " + path; return false; }
    const cgltf_skin& skin = d->skins[0];
    std::vector<int> jointMap(skin.joints_count, 0);
    bool seen[BONE_COUNT] = {};
    Rig& rig = ch.rig;
    for (cgltf_size i = 0; i < skin.joints_count; ++i) {
        const cgltf_node* n = skin.joints[i];
        int b = n->name ? boneByName(n->name) : -1;
        if (b < 0) { if (err) *err = std::string("unknown bone '") + (n->name ? n->name : "?") + "': not a Plush Studio character"; return false; }
        jointMap[i] = b;
        seen[b] = true;
        float m[16];
        cgltf_node_transform_world(n, m);
        rig.rest[b] = {m[12], m[13], m[14]};
    }
    for (int b = 0; b < BONE_COUNT; ++b)
        if (!seen[b]) { if (err) *err = std::string("bone '") + BONE_NAME[b] + "' is missing"; return false; }
    for (int b = 0; b < BONE_COUNT; ++b) rig.tip[b] = rig.rest[b];
    rig.height = 1;
    if (d->scenes_count && d->scenes[0].extras.data) {
        json e = json::parse(d->scenes[0].extras.data, nullptr, false);
        if (e.is_object() && e.contains("plush")) {
            const json& p = e["plush"];
            ch.name = p.value("name", ch.name); ch.prompt = p.value("prompt", std::string()); ch.source = p.value("source", std::string());
            rig.height = p.value("height", 1.f); rig.faceSize = p.value("faceSize", .03f);
            if (p.contains("tips"))
                for (int b = 0; b < BONE_COUNT; ++b)
                    if (p["tips"].contains(BONE_NAME[b])) { auto& t = p["tips"][BONE_NAME[b]]; rig.tip[b] = {t[0].get<float>(), t[1].get<float>(), t[2].get<float>()}; }
        }
    }
    readImages(d, ch, nullptr);
    ch.parts.clear();
    for (cgltf_size n = 0; n < d->nodes_count; ++n) {
        const cgltf_node& node = d->nodes[n];
        if (!node.mesh) continue;
        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = node.mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;
            MeshPart part;
            part.name = node.mesh->name ? node.mesh->name : "part";
            std::string mat = prim.material && prim.material->name ? prim.material->name : "plush";
            part.surface = mat == "glossy" ? Surface::Glossy : (mat == "matte" ? Surface::Matte : Surface::Plush);
            readPrimitive(d, prim, nullptr, jointMap.data(), part);
            if (!part.verts.empty()) ch.parts.push_back(std::move(part));
        }
    }
    if (ch.parts.empty()) { if (err) *err = "no meshes in " + path; return false; }
    return true;
}

bool loadRawGlb(Character& ch, const std::string& path, std::string* err) {
    Loaded l;
    if (!open(l, path, err)) return false;
    cgltf_data* d = l.data;
    std::string note;
    readImages(d, ch, &note);
    ch.parts.clear();
    for (cgltf_size n = 0; n < d->nodes_count; ++n) {
        const cgltf_node& node = d->nodes[n];
        if (!node.mesh) continue;
        Mat4 world;
        cgltf_node_transform_world(&node, world.m);
        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = node.mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;
            MeshPart part;
            part.name = "body";
            readPrimitive(d, prim, &world, nullptr, part);
            if (!part.verts.empty()) ch.parts.push_back(std::move(part));
        }
    }
    if (ch.parts.empty()) { if (err) *err = "no triangle meshes in " + path; return false; }
    if (err && !note.empty()) *err = note;
    return true;
}

}  // namespace px
