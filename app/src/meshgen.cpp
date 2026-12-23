// Built-in plush generator. No AI involved: the body is a set of soft blobs (capsules) merged
// with a smooth union, then turned into triangles with surface nets. It gives the app its
// starter characters and a fallback when no 3D provider is configured.
#include <cmath>
#include <cstdint>
#include <vector>
#include "character.h"

namespace px {

namespace {

struct Blob {
    Vec3 a, b;
    float ra, rb;
    Vec3 color;
    bool torso = false;
};

float capsuleDistance(Vec3 p, const Blob& c) {
    Vec3 ab = c.b - c.a;
    float l2 = dot(ab, ab);
    float t = l2 > 1e-12f ? clampf(dot(p - c.a, ab) / l2, 0, 1) : 0;
    return length(p - c.a - ab * t) - lerpf(c.ra, c.rb, t);
}

struct Field {
    std::vector<Blob> blobs;
    float k = .028f;  // how softly the blobs melt into each other
    float at(Vec3 p) const {
        float s = 1e9f;
        bool first = true;
        for (auto& b : blobs) {
            float d = capsuleDistance(p, b);
            if (first) { s = d; first = false; continue; }
            float h = clampf(.5f + .5f * (s - d) / k, 0, 1);
            s = lerpf(s, d, h) - k * h * (1 - h);
        }
        return s;
    }
    Vec3 gradient(Vec3 p) const {
        const float e = .003f;
        return normalize({at(p + Vec3(e, 0, 0)) - at(p - Vec3(e, 0, 0)), at(p + Vec3(0, e, 0)) - at(p - Vec3(0, e, 0)),
                          at(p + Vec3(0, 0, e)) - at(p - Vec3(0, 0, e))});
    }
    Vec3 color(Vec3 p, Vec3 accent) const {
        float dmin = 1e9f;
        std::vector<float> d(blobs.size());
        for (size_t i = 0; i < blobs.size(); ++i) { d[i] = capsuleDistance(p, blobs[i]); dmin = std::min(dmin, d[i]); }
        Vec3 sum; float wsum = 0, torso = 0;
        for (size_t i = 0; i < blobs.size(); ++i) {
            float w = std::exp(-(d[i] - dmin) / .008f);
            sum += blobs[i].color * w; wsum += w;
            if (blobs[i].torso) torso += w;
        }
        Vec3 c = sum / wsum;
        // tummy patch on the front of the torso
        float e = (p.x / .105f) * (p.x / .105f) + ((p.y - .355f) / .125f) * ((p.y - .355f) / .125f);
        float patch = (p.z > 0 ? 1.f : 0.f) * smooth((1.05f - e) / .12f) * (torso / wsum);
        return lerp(c, accent, patch);
    }
};

}  // namespace

std::vector<std::string> speciesNames() { return {"bear", "bunny", "cat", "puppy", "panda"}; }

Species speciesByName(const std::string& name) {
    Species s;
    s.name = name;
    if (name == "bunny") { s.fur = {.95f, .93f, .90f}; s.accent = {.98f, .80f, .82f}; s.ears = "long"; s.tail = "puff"; }
    else if (name == "cat") { s.fur = {.62f, .63f, .68f}; s.accent = {.95f, .94f, .92f}; s.ears = "pointy"; s.tail = "long"; }
    else if (name == "puppy") { s.fur = {.90f, .74f, .50f}; s.accent = {.99f, .95f, .86f}; s.ears = "floppy"; s.tail = "long"; }
    else if (name == "panda") { s.fur = {.96f, .96f, .95f}; s.accent = {.99f, .99f, .98f}; s.ears = "round"; s.tail = "nub"; }
    else { s.name = "bear"; }
    return s;
}

void buildPlushBody(const Species& sp, Character& out) {
    Rig& rig = out.rig;
    const bool panda = sp.name == "panda";
    const Vec3 fur = sp.fur, accent = sp.accent;
    const Vec3 limb = panda ? Vec3(.13f, .13f, .15f) : fur;
    const Vec3 earColor = panda ? limb : fur;
    const float c = sp.chubby, hs = sp.headSize;

    // ---- joints (height is 1, measured to the top of the head without ears)
    const float headR = .205f * hs;
    const Vec3 headC(0, .775f, .012f);
    for (auto& p : rig.rest) p = {};
    rig.rest[ROOT] = {0, 0, 0};
    rig.rest[HIPS] = {0, .29f, 0};
    rig.rest[SPINE] = {0, .37f, 0};
    rig.rest[CHEST] = {0, .46f, 0};
    rig.rest[NECK] = {0, .555f, 0};
    rig.rest[HEAD] = {0, .60f, 0};
    rig.tip[HEAD] = headC + Vec3(0, headR, 0);
    rig.tip[HIPS] = rig.rest[SPINE];
    const Vec3 armDir = normalize(Vec3(.80f, -.60f, 0));  // relaxed A-pose
    for (int side = 0; side < 2; ++side) {
        float sx = side ? -1.f : 1.f;
        Vec3 mirror(sx, 1, 1);
        int arm = side ? ARM_R : ARM_L, fore = side ? FOREARM_R : FOREARM_L, hand = side ? HAND_R : HAND_L;
        int leg = side ? LEG_R : LEG_L, shin = side ? SHIN_R : SHIN_L, foot = side ? FOOT_R : FOOT_L;
        int ear = side ? EAR_R : EAR_L, ear2 = side ? EAR_R2 : EAR_L2;
        Vec3 shoulder(.145f * c, .515f, 0);
        rig.rest[arm] = shoulder * mirror;
        rig.rest[fore] = (shoulder + armDir * .105f) * mirror;
        rig.rest[hand] = (shoulder + armDir * .20f) * mirror;
        rig.tip[hand] = (shoulder + armDir * .26f) * mirror;
        rig.rest[leg] = Vec3(.095f * c, .25f, 0) * mirror;
        rig.rest[shin] = Vec3(.105f * c, .15f, .012f) * mirror;
        rig.rest[foot] = Vec3(.110f * c, .055f, 0) * mirror;
        rig.tip[foot] = Vec3(.112f * c, .045f, .095f) * mirror;
        Vec3 base, mid, tip;
        if (sp.ears == "long") { base = headC + Vec3(.075f, headR * .86f, -.01f); mid = base + Vec3(.012f, .13f, -.01f); tip = mid + Vec3(.012f, .14f, -.005f); }
        else if (sp.ears == "pointy") { base = headC + Vec3(.118f, headR * .72f, 0); mid = base + Vec3(.014f, .055f, 0); tip = mid + Vec3(.012f, .06f, 0); }
        else if (sp.ears == "floppy") { base = headC + Vec3(headR * .82f, headR * .52f, 0); mid = base + Vec3(.052f, -.085f, .005f); tip = mid + Vec3(.006f, -.10f, .01f); }
        else { base = headC + Vec3(headR * .68f, headR * .66f, 0); mid = base + Vec3(.03f, .035f, 0); tip = mid + Vec3(.02f, .028f, 0); }
        rig.rest[ear] = base * mirror; rig.rest[ear2] = mid * mirror; rig.tip[ear2] = tip * mirror;
    }
    rig.rest[TAIL] = {0, .255f, -.135f * c};
    rig.tip[TAIL] = sp.tail == "long" ? Vec3(0, .43f, -.27f) : Vec3(0, .265f, -.195f * c);
    rig.height = 1;
    // face bones get their place in addFace(); park them at the head centre for now
    for (int b = EYE_L; b <= MOUTH_LOW; ++b) rig.rest[b] = headC;

    // ---- blobs
    Field f;
    auto add = [&](Vec3 a, Vec3 b, float ra, float rb, Vec3 col, bool torso = false) { f.blobs.push_back({a, b, ra, rb, col, torso}); };
    add({0, .30f, 0}, {0, .455f, 0}, .168f * c, .135f * c, fur, true);                          // torso
    add(headC + Vec3(-.03f, 0, 0), headC + Vec3(.03f, 0, 0), headR, headR, fur);                // head, a little wide
    add(headC + Vec3(0, -.062f * hs, .15f * hs), headC + Vec3(0, -.062f * hs, .175f * hs), .074f * hs, .066f * hs, accent);  // muzzle
    for (int side = 0; side < 2; ++side) {
        int arm = side ? ARM_R : ARM_L, fore = side ? FOREARM_R : FOREARM_L, hand = side ? HAND_R : HAND_L;
        int leg = side ? LEG_R : LEG_L, shin = side ? SHIN_R : SHIN_L, foot = side ? FOOT_R : FOOT_L;
        int ear = side ? EAR_R : EAR_L, ear2 = side ? EAR_R2 : EAR_L2;
        add(rig.rest[arm], rig.rest[fore], .060f, .056f, limb);
        add(rig.rest[fore], rig.tip[hand] - (rig.tip[hand] - rig.rest[hand]) * .25f, .056f, .054f, limb);
        add(rig.rest[leg], rig.rest[shin], .078f, .072f, limb);
        add(rig.rest[shin], rig.rest[foot], .072f, .068f, limb);
        add(rig.rest[foot] + Vec3(0, .008f, 0), rig.tip[foot] - Vec3(0, 0, .03f) + Vec3(0, .018f, 0), .064f, .060f, limb);
        Vec3 e0 = rig.rest[ear], e1 = rig.rest[ear2], e2 = rig.tip[ear2];
        if (sp.ears == "long") { add(e0, e1, .040f, .046f, earColor); add(e1, e2 - (e2 - e1) * .15f, .046f, .034f, earColor); }
        else if (sp.ears == "pointy") { add(e0 - (e1 - e0) * .4f, e1, .062f, .040f, earColor); add(e1, e2, .040f, .010f, earColor); }
        else if (sp.ears == "floppy") { add(e0, e1, .042f, .052f, earColor * .82f); add(e1, e2 - (e2 - e1) * .2f, .052f, .042f, earColor * .82f); }
        else { add(e0, e1, .058f, .060f, earColor); add(e1, e1 + (e2 - e1) * .3f, .060f, .056f, earColor); }
    }
    if (sp.tail == "long") add(rig.rest[TAIL], rig.tip[TAIL], .034f, .028f, limb);
    else add(rig.rest[TAIL], rig.tip[TAIL] - Vec3(0, 0, -.02f), sp.tail == "puff" ? .058f : .042f, sp.tail == "puff" ? .056f : .038f, sp.tail == "puff" ? accent : limb);
    if (panda) {  // eye patches
        for (float sx : {-1.f, 1.f}) add(headC + Vec3(sx * .078f, .012f, headR * .86f), headC + Vec3(sx * .088f, -.02f, headR * .84f), .042f, .036f, limb);
    }

    // ---- sample the field on a grid
    const float h = .0105f;
    const Vec3 lo(-.46f, -.03f, -.34f), hi(.46f, 1.42f, .34f);
    const int nx = (int)((hi.x - lo.x) / h) + 1, ny = (int)((hi.y - lo.y) / h) + 1, nz = (int)((hi.z - lo.z) / h) + 1;
    auto at = [&](int i, int j, int k) { return (size_t)((k * ny + j) * nx + i); };
    std::vector<float> V((size_t)nx * ny * nz);
    for (int k = 0; k < nz; ++k)
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                Vec3 p = lo + Vec3((float)i, (float)j, (float)k) * h;
                float d = f.at(p);
                V[at(i, j, k)] = std::max(d, -p.y);  // flat soles: cut everything below the floor
            }

    // ---- surface nets: one vertex in every cell the surface passes through
    MeshPart body;
    body.name = "body";
    std::vector<int> cellVertex((size_t)nx * ny * nz, -1);
    static const int corner[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}};
    static const int edge[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int k = 0; k + 1 < nz; ++k)
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) {
                float v[8]; int inside = 0;
                for (int n = 0; n < 8; ++n) { v[n] = V[at(i + corner[n][0], j + corner[n][1], k + corner[n][2])]; inside += v[n] < 0; }
                if (inside == 0 || inside == 8) continue;
                Vec3 sum; int count = 0;
                for (auto& e : edge) {
                    float a = v[e[0]], b = v[e[1]];
                    if ((a < 0) == (b < 0)) continue;
                    float t = a / (a - b);
                    Vec3 pa((float)corner[e[0]][0], (float)corner[e[0]][1], (float)corner[e[0]][2]);
                    Vec3 pb((float)corner[e[1]][0], (float)corner[e[1]][1], (float)corner[e[1]][2]);
                    sum += lerp(pa, pb, t); ++count;
                }
                Vertex vert;
                vert.pos = lo + (Vec3((float)i, (float)j, (float)k) + sum / (float)count) * h;
                cellVertex[at(i, j, k)] = (int)body.verts.size();
                body.verts.push_back(vert);
            }
    // one quad for every grid edge that crosses the surface
    auto quad = [&](int a, int b, int c2, int d, bool flip) {
        if (a < 0 || b < 0 || c2 < 0 || d < 0) return;
        uint32_t q[6] = {(uint32_t)a, (uint32_t)b, (uint32_t)c2, (uint32_t)a, (uint32_t)c2, (uint32_t)d};
        if (flip) { std::swap(q[1], q[2]); std::swap(q[4], q[5]); }
        body.indices.insert(body.indices.end(), q, q + 6);
    };
    for (int k = 1; k + 1 < nz; ++k)
        for (int j = 1; j + 1 < ny; ++j)
            for (int i = 1; i + 1 < nx; ++i) {
                bool in0 = V[at(i, j, k)] < 0;
                if (in0 != (V[at(i + 1, j, k)] < 0))
                    quad(cellVertex[at(i, j - 1, k - 1)], cellVertex[at(i, j, k - 1)], cellVertex[at(i, j, k)], cellVertex[at(i, j - 1, k)], !in0);
                if (in0 != (V[at(i, j + 1, k)] < 0))
                    quad(cellVertex[at(i - 1, j, k - 1)], cellVertex[at(i - 1, j, k)], cellVertex[at(i, j, k)], cellVertex[at(i, j, k - 1)], !in0);
                if (in0 != (V[at(i, j, k + 1)] < 0))
                    quad(cellVertex[at(i - 1, j - 1, k)], cellVertex[at(i, j - 1, k)], cellVertex[at(i, j, k)], cellVertex[at(i - 1, j, k)], !in0);
            }

    // ---- normals and colours straight from the field
    for (auto& v : body.verts) {
        v.nrm = v.pos.y < .004f ? Vec3(0, -1, 0) : f.gradient(v.pos);
        Vec3 col = f.color(v.pos, accent);
        v.r = col.x; v.g = col.y; v.b = col.z;
    }
    // make every triangle face outward
    for (size_t t = 0; t + 2 < body.indices.size(); t += 3) {
        Vertex &a = body.verts[body.indices[t]], &b = body.verts[body.indices[t + 1]], &c2 = body.verts[body.indices[t + 2]];
        if (dot(cross(b.pos - a.pos, c2.pos - a.pos), a.nrm + b.nrm + c2.nrm) < 0) std::swap(body.indices[t + 1], body.indices[t + 2]);
    }
    out.parts.clear();
    out.parts.push_back(std::move(body));
}

}  // namespace px
