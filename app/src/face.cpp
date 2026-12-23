// The animated face: eyes, brows, nose and mouth are small separate meshes placed on the
// front of the head and moved by their own bones. A face painted into a texture cannot blink
// or frown, so every character gets this one, whatever made its body.
#include <cmath>
#include <vector>
#include "character.h"

namespace px {

namespace {

struct Hit {
    bool ok = false;
    Vec3 pos, nrm;
};

// Ray straight back from the front (-Z direction) at (x, y); nearest hit on the body.
Hit castFront(const Character& ch, float x, float y) {
    Hit best;
    float bestZ = -1e9f;
    for (auto& part : ch.parts) {
        if (part.surface != Surface::Plush) continue;
        for (size_t t = 0; t + 2 < part.indices.size(); t += 3) {
            const Vec3 &a = part.verts[part.indices[t]].pos, &b = part.verts[part.indices[t + 1]].pos, &c = part.verts[part.indices[t + 2]].pos;
            if ((a.x < x && b.x < x && c.x < x) || (a.x > x && b.x > x && c.x > x)) continue;
            if ((a.y < y && b.y < y && c.y < y) || (a.y > y && b.y > y && c.y > y)) continue;
            float d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            if (std::fabs(d) < 1e-12f) continue;
            float u = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / d;
            float v = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / d;
            if (u < 0 || v < 0 || u + v > 1) continue;
            float z = a.z + (b.z - a.z) * u + (c.z - a.z) * v;
            if (z > bestZ) {
                bestZ = z;
                best.ok = true;
                best.pos = {x, y, z};
                best.nrm = normalize(cross(b - a, c - a));
                if (best.nrm.z < 0) best.nrm = -best.nrm;
            }
        }
    }
    return best;
}

// Ellipsoid with its flat axis along `normal`, rigidly bound to one bone.
void addEllipsoid(MeshPart& part, Vec3 centre, Vec3 normal, float rx, float ry, float depth, Vec3 color, int bone) {
    Vec3 right = normalize(cross(Vec3(0, 1, 0), normal)), up = cross(normal, right);
    const int rings = 10, segs = 16;
    uint32_t base = (uint32_t)part.verts.size();
    for (int r = 0; r <= rings; ++r) {
        float phi = PI * r / rings;
        for (int s = 0; s <= segs; ++s) {
            float th = 2 * PI * s / segs;
            Vec3 unit(std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th));  // y up, z toward viewer
            Vertex v;
            v.pos = centre + right * (unit.x * rx) + up * (unit.y * ry) + normal * (unit.z * depth);
            v.nrm = normalize(right * (unit.x / rx) + up * (unit.y / ry) + normal * (unit.z / depth));
            v.r = color.x; v.g = color.y; v.b = color.z;
            v.joints[0] = (uint8_t)bone;
            part.verts.push_back(v);
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < segs; ++s) {
            uint32_t a = base + r * (segs + 1) + s, b = a + segs + 1;
            uint32_t q[6] = {a, a + 1, b, a + 1, b + 1, b};
            part.indices.insert(part.indices.end(), q, q + 6);
        }
}

}  // namespace

void addFace(Character& ch) {
    Rig& rig = ch.rig;
    // drop an old face if there is one
    for (size_t i = ch.parts.size(); i-- > 0;)
        if (ch.parts[i].surface != Surface::Plush) ch.parts.erase(ch.parts.begin() + i);

    // The head is taken to be the ball between the head joint and the top of the head.
    Vec3 headC = lerp(rig.rest[HEAD], rig.tip[HEAD], .5f);
    float headR = length(rig.tip[HEAD] - rig.rest[HEAD]) * .5f;
    Hit centre = castFront(ch, headC.x, headC.y);
    if (centre.ok) headC.z = centre.pos.z - headR;  // nothing else is needed from the centre ray
    float eyeR = headR * .135f;
    rig.faceSize = eyeR;
    float eyeY = headC.y + headR * .05f, eyeX = headR * .40f;
    const Vec3 dark(.07f, .05f, .06f), mouthCol(.30f, .10f, .13f), white(1, 1, 1);
    const float lift = eyeR * .10f + rig.height * .009f;  // float above the fabric and most of the fur

    MeshPart eyes; eyes.name = "face_gloss"; eyes.surface = Surface::Glossy;
    MeshPart flat; flat.name = "face_matte"; flat.surface = Surface::Matte;

    for (int side = 0; side < 2; ++side) {
        float sx = side ? -1.f : 1.f;
        int eye = side ? EYE_R : EYE_L, brow = side ? BROW_R : BROW_L;
        Hit h = castFront(ch, headC.x + sx * eyeX, eyeY);
        if (!h.ok) { h.pos = headC + Vec3(sx * eyeX, eyeY - headC.y, headR * .9f); h.nrm = {0, 0, 1}; }
        Vec3 n = normalize(h.nrm + Vec3(0, 0, .6f));  // soften the tilt so the eyes still face the viewer
        rig.rest[eye] = h.pos + n * lift;
        addEllipsoid(eyes, rig.rest[eye], n, eyeR, eyeR * 1.12f, eyeR * .42f, dark, eye);
        addEllipsoid(eyes, rig.rest[eye] + Vec3(-eyeR * .30f, eyeR * .40f, 0) + n * eyeR * .36f, n, eyeR * .26f, eyeR * .26f, eyeR * .10f, white, eye);
        Hit hb = castFront(ch, headC.x + sx * eyeX * 1.02f, eyeY + eyeR * 2.35f);
        if (!hb.ok) { hb.pos = h.pos + Vec3(0, eyeR * 2.35f, 0); hb.nrm = h.nrm; }
        Vec3 nb = normalize(hb.nrm + Vec3(0, 0, .6f));
        rig.rest[brow] = hb.pos + nb * lift;
        addEllipsoid(flat, rig.rest[brow], nb, eyeR * .95f, eyeR * .20f, eyeR * .16f, dark * 2.2f, brow);
    }

    // nose: a small glossy bean on the tip of the muzzle
    float noseY = eyeY - eyeR * 1.55f;
    Hit nose = castFront(ch, headC.x, noseY);
    if (nose.ok) addEllipsoid(eyes, nose.pos + Vec3(0, 0, eyeR * .08f), {0, 0, 1}, eyeR * .62f, eyeR * .44f, eyeR * .30f, dark, HEAD);

    // mouth: a ribbon whose top edge stays on the head, whose corners follow mouth_L / mouth_R
    // and whose bottom edge follows mouth_low. At rest it is a thin line.
    float mouthY = noseY - eyeR * 1.75f, halfW = eyeR * 1.55f;
    const int cols = 14;
    std::vector<Hit> hits(cols + 1);
    for (int i = 0; i <= cols; ++i) {
        float u = -1 + 2.f * i / cols;
        hits[i] = castFront(ch, headC.x + u * halfW, mouthY + eyeR * .22f * u * u);
        if (!hits[i].ok) { hits[i].pos = {headC.x + u * halfW, mouthY, headC.z + headR}; hits[i].nrm = {0, 0, 1}; }
    }
    rig.rest[MOUTH_L] = hits[cols].pos; rig.rest[MOUTH_R] = hits[0].pos; rig.rest[MOUTH_LOW] = hits[cols / 2].pos;
    uint32_t base = (uint32_t)flat.verts.size();
    for (int i = 0; i <= cols; ++i) {
        float u = -1 + 2.f * i / cols;
        float thick = eyeR * .13f * (1 - .55f * u * u);
        float corner = std::pow(std::fabs(u), 1.6f);
        for (int row = 0; row < 2; ++row) {
            Vertex v;
            v.pos = hits[i].pos + Vec3(0, row ? -thick : thick, lift * 1.3f);
            v.nrm = {0, 0, 1};
            v.r = mouthCol.x; v.g = mouthCol.y; v.b = mouthCol.z;
            v.joints[0] = (uint8_t)(u > 0 ? MOUTH_L : MOUTH_R); v.weights[0] = corner;
            v.joints[1] = (uint8_t)(row ? MOUTH_LOW : HEAD); v.weights[1] = 1 - corner;
            flat.verts.push_back(v);
        }
    }
    for (int i = 0; i < cols; ++i) {
        uint32_t a = base + i * 2;
        uint32_t q[6] = {a, a + 1, a + 2, a + 2, a + 1, a + 3};
        flat.indices.insert(flat.indices.end(), q, q + 6);
    }
    ch.parts.push_back(std::move(eyes));
    ch.parts.push_back(std::move(flat));
}

}  // namespace px
