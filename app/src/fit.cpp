// Automatic rigging: takes any plain mesh of a two-legged plush (from an AI 3D service or a
// file) and fits the standard skeleton into it.
//
// It works on a voxel picture of the mesh and looks for the things every such toy has:
// two legs that meet at a crotch, a torso, a neck where the body narrows, a head, two arms
// that stick out sideways, and ears above or beside the head. Where something cannot be found
// it falls back to typical proportions and says so in the report.
#include <algorithm>
#include <cmath>
#include <vector>
#include "fit.h"
#include "voxel.h"

namespace px {

namespace {

template <class F>
void forEachVertex(Character& ch, F fn) {
    for (auto& p : ch.parts)
        for (auto& v : p.verts) fn(v);
}

void bounds(Character& ch, Vec3& lo, Vec3& hi) {
    lo = Vec3(1e9f, 1e9f, 1e9f); hi = Vec3(-1e9f, -1e9f, -1e9f);
    forEachVertex(ch, [&](Vertex& v) { lo = vmin(lo, v.pos); hi = vmax(hi, v.pos); });
}

void turnQuarter(Character& ch) {  // +Z becomes +X
    forEachVertex(ch, [](Vertex& v) { v.pos = {v.pos.z, v.pos.y, -v.pos.x}; v.nrm = {v.nrm.z, v.nrm.y, -v.nrm.x}; });
}
void turnHalf(Character& ch) {
    forEachVertex(ch, [](Vertex& v) { v.pos = {-v.pos.x, v.pos.y, -v.pos.z}; v.nrm = {-v.nrm.x, v.nrm.y, -v.nrm.z}; });
}

// Puts the feet on the floor, the middle on the origin and makes the bounding box 1 tall.
void normalize(Character& ch) {
    Vec3 lo, hi;
    bounds(ch, lo, hi);
    float s = 1.f / std::max(hi.y - lo.y, 1e-6f);
    Vec3 mid((lo.x + hi.x) * .5f, lo.y, (lo.z + hi.z) * .5f);
    forEachVertex(ch, [&](Vertex& v) { v.pos = (v.pos - mid) * s; });
}

struct Voxels {
    Grid g;
    float x(int i) const { return g.lo.x + (i + .5f) * g.h; }
    float y(int j) const { return g.lo.y + (j + .5f) * g.h; }
    float z(int k) const { return g.lo.z + (k + .5f) * g.h; }
    int row(float yy) const { return std::max(0, std::min(g.ny - 1, (int)((yy - g.lo.y) / g.h))); }
    int col(float xx) const { return std::max(0, std::min(g.nx - 1, (int)((xx - g.lo.x) / g.h))); }
    bool solid(int i, int j, int k) const { return g.inside(i, j, k) && g.solid[g.at(i, j, k)]; }
};

struct Blob {
    int count = 0;
    Vec3 sum;
    float minA = 1e9f, maxA = -1e9f, minB = 1e9f, maxB = -1e9f;
    Vec3 centre() const { return count ? sum / (float)count : Vec3(); }
};

// Connected blobs of solid voxels in the horizontal slice j.
std::vector<Blob> sliceBlobs(const Voxels& v, int j) {
    const Grid& g = v.g;
    std::vector<uint8_t> seen((size_t)g.nx * g.nz, 0);
    std::vector<Blob> out;
    std::vector<int> stack;
    for (int k = 0; k < g.nz; ++k)
        for (int i = 0; i < g.nx; ++i) {
            if (seen[k * g.nx + i] || !v.solid(i, j, k)) continue;
            Blob b;
            stack = {k * g.nx + i};
            seen[k * g.nx + i] = 1;
            while (!stack.empty()) {
                int c = stack.back(); stack.pop_back();
                int ci = c % g.nx, ck = c / g.nx;
                b.count++; b.sum += Vec3(v.x(ci), v.y(j), v.z(ck));
                b.minA = std::min(b.minA, v.x(ci)); b.maxA = std::max(b.maxA, v.x(ci));
                b.minB = std::min(b.minB, v.z(ck)); b.maxB = std::max(b.maxB, v.z(ck));
                static const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (auto& o : d) {
                    int ni = ci + o[0], nk = ck + o[1];
                    if (ni < 0 || nk < 0 || ni >= g.nx || nk >= g.nz || seen[nk * g.nx + ni] || !v.solid(ni, j, nk)) continue;
                    seen[nk * g.nx + ni] = 1; stack.push_back(nk * g.nx + ni);
                }
            }
            out.push_back(b);
        }
    return out;
}

// The blob in the vertical slice at column i (a cut across an arm) that contains (j0, k0).
Blob armSlice(const Voxels& v, int i, int j0, int k0, int jMax) {
    const Grid& g = v.g;
    Blob b;
    // start from the nearest solid voxel to the wanted point
    int bj = -1, bk = -1, best = 1 << 30;
    for (int dj = -4; dj <= 4; ++dj)
        for (int dk = -4; dk <= 4; ++dk) {
            int j = j0 + dj, k = k0 + dk;
            if (j > jMax || !v.solid(i, j, k)) continue;
            int d = dj * dj + dk * dk;
            if (d < best) { best = d; bj = j; bk = k; }
        }
    if (bj < 0) return b;
    std::vector<uint8_t> seen((size_t)g.ny * g.nz, 0);
    std::vector<int> stack = {bk * g.ny + bj};
    seen[bk * g.ny + bj] = 1;
    while (!stack.empty()) {
        int c = stack.back(); stack.pop_back();
        int cj = c % g.ny, ck = c / g.ny;
        b.count++; b.sum += Vec3(v.x(i), v.y(cj), v.z(ck));
        static const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto& o : d) {
            int nj = cj + o[0], nk = ck + o[1];
            if (nj < 0 || nk < 0 || nj >= g.ny || nj > jMax || nk >= g.nz || seen[nk * g.ny + nj] || !v.solid(i, nj, nk)) continue;
            seen[nk * g.ny + nj] = 1; stack.push_back(nk * g.ny + nj);
        }
    }
    return b;
}

Voxels makeVoxels(Character& ch) {
    std::vector<const MeshPart*> parts;
    for (auto& p : ch.parts) parts.push_back(&p);
    Voxels v;
    v.g = voxelize(parts, 96);
    return v;
}

// How well the shape mirrors onto itself across the middle of the X axis (xAxis) or the Z axis.
// A character is the same on its left and right, never on its front and back.
float mirrorScore(const Voxels& v, bool xAxis) {
    const Grid& g = v.g;
    int lo = 1 << 30, hi = -1;
    long total = 0, matched = 0;
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i)
                if (v.solid(i, j, k)) { int a = xAxis ? i : k; lo = std::min(lo, a); hi = std::max(hi, a); }
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                if (!v.solid(i, j, k)) continue;
                ++total;
                matched += xAxis ? v.solid(lo + hi - i, j, k) : v.solid(i, j, lo + hi - k);
            }
    return total ? (float)matched / (float)total : 0;
}

// Positive when the toy faces +Z: toes and muzzle stick out forward, a tail sticks out behind.
float frontScore(const Voxels& v) {
    const Grid& g = v.g;
    Vec3 foot, leg, head; int nf = 0, nl = 0, nh = 0;
    float headMin = 1e9f, headMax = -1e9f;
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                if (!v.solid(i, j, k)) continue;
                float y = v.y(j), z = v.z(k);
                if (y < .06f) { foot.z += z; ++nf; }
                else if (y > .10f && y < .22f) { leg.z += z; ++nl; }
                if (y > .5f && y < .85f && std::fabs(v.x(i)) < .08f) { head.z += z; ++nh; headMin = std::min(headMin, z); headMax = std::max(headMax, z); }
            }
    float toes = nf && nl ? foot.z / nf - leg.z / nl : 0;
    float muzzle = nh ? (headMax - head.z / nh) - (head.z / nh - headMin) : 0;
    // tail: between the knees and the chest, how much further the shape reaches back than forward
    float bodyZ = 0, lowMin = 1e9f, lowMax = -1e9f; int nb = 0;
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                if (!v.solid(i, j, k)) continue;
                float y = v.y(j), z = v.z(k);
                if (y < .14f || y > .5f) continue;
                lowMin = std::min(lowMin, z); lowMax = std::max(lowMax, z);
                if (std::fabs(v.x(i)) < .05f) { bodyZ += z; ++nb; }
            }
    float tail = nb ? ((bodyZ / nb - lowMin) - (lowMax - bodyZ / nb)) : 0;
    return toes * 2 + muzzle + tail * .8f;
}

}  // namespace

bool autoFit(Character& ch, const FitOptions& opt, FitReport& report, const std::function<void(float, const std::string&)>& progress) {
    auto say = [&](float f, const char* s) { if (progress) progress(f, s); };
    for (size_t i = ch.parts.size(); i-- > 0;)
        if (ch.parts[i].surface != Surface::Plush || ch.parts[i].verts.empty()) ch.parts.erase(ch.parts.begin() + i);
    if (ch.parts.empty()) { report.error = "the model has no geometry"; return false; }
    for (auto& p : ch.parts)
        for (auto& v : p.verts) { v.joints[0] = v.joints[1] = v.joints[2] = v.joints[3] = 0; v.weights[0] = 1; v.weights[1] = v.weights[2] = v.weights[3] = 0; }

    // ---- 1. which way is it facing?
    say(.05f, "finding which way it faces");
    normalize(ch);
    {
        Voxels first = makeVoxels(ch);
        float sx = mirrorScore(first, true), sz = mirrorScore(first, false);
        if (sz > sx + .015f) { turnQuarter(ch); report.notes.push_back("the model was side-on: turned it by 90 degrees"); }
        report.metrics["mirror_x"] = sx; report.metrics["mirror_z"] = sz;
    }
    for (int q = 0; q < (opt.quarterTurns & 3); ++q) turnQuarter(ch);
    normalize(ch);
    Voxels vox = makeVoxels(ch);
    bool flip = frontScore(vox) < 0;
    if (opt.flipFront) flip = !flip;
    if (flip) { turnHalf(ch); normalize(ch); vox = makeVoxels(ch); report.notes.push_back("turned it round to face the front"); }
    const Grid& g = vox.g;
    const float h = g.h;

    // ---- 2. the body's middle column: how deep (front to back) is it at every height?
    say(.2f, "measuring the body");
    std::vector<float> depth(g.ny, 0), midZ(g.ny, 0), width(g.ny, 0);
    std::vector<uint8_t> midSolid(g.ny, 0);
    for (int j = 0; j < g.ny; ++j) {
        float zmin = 1e9f, zmax = -1e9f;
        for (int k = 0; k < g.nz; ++k)
            for (int i = vox.col(-.045f); i <= vox.col(.045f); ++i)
                if (vox.solid(i, j, k)) { zmin = std::min(zmin, vox.z(k)); zmax = std::max(zmax, vox.z(k)); if (std::fabs(vox.x(i)) < h) midSolid[j] = 1; }
        if (zmax > zmin) { depth[j] = zmax - zmin + h; midZ[j] = (zmax + zmin) * .5f; }
    }
    float top = 0;
    for (int j = 0; j < g.ny; ++j)
        for (int k = 0; k < g.nz && top < vox.y(j); ++k)
            for (int i = 0; i < g.nx; ++i)
                if (vox.solid(i, j, k)) { top = vox.y(j); break; }

    // crotch: the lowest height where the middle of the body is solid
    float crotch = -1;
    for (int j = vox.row(.02f); j < g.ny; ++j)
        if (midSolid[j] && midSolid[std::min(j + 1, g.ny - 1)]) { crotch = vox.y(j); break; }
    bool legsFound = crotch > .045f && crotch < .5f;
    if (!legsFound) { crotch = .14f; report.notes.push_back("the legs are not clearly apart: used typical leg proportions, the legs may move stiffly"); }

    // neck: the deepest valley between the torso bulge and the head bulge
    float neck = -1, bestValley = 0;
    for (int j = vox.row(crotch + .12f); j <= vox.row(.88f); ++j) {
        float below = 0, above = 0;
        for (int a = vox.row(crotch); a < j; ++a) below = std::max(below, depth[a]);
        for (int a = j + 1; a < g.ny; ++a) above = std::max(above, depth[a]);
        float valley = std::min(below, above) - depth[j];
        if (valley > bestValley) { bestValley = valley; neck = vox.y(j); }
    }
    if (bestValley < .02f) { neck = crotch + (top - crotch) * .42f; report.notes.push_back("no clear neck: placed it at a typical height"); }

    // head: from the neck up to where the middle column thins out (above that are the ears)
    float headDepth = 0; int headRow = vox.row(neck);
    for (int j = vox.row(neck); j < g.ny; ++j)
        if (depth[j] > headDepth) { headDepth = depth[j]; headRow = j; }
    float headTop = top;
    for (int j = headRow; j < g.ny; ++j)
        if (depth[j] < headDepth * .38f || !midSolid[j]) { headTop = vox.y(j); break; }
    if (headTop - neck < .12f) headTop = std::min(top, neck + .3f);
    float headR = (headTop - neck) * .5f;
    Vec3 headC(0, neck + headR, midZ[vox.row(neck + headR)]);
    // head half-width at its middle height
    float headHalfW = headR;
    {
        auto blobs = sliceBlobs(vox, vox.row(headC.y));
        for (auto& b : blobs)
            if (b.minA < 0 && b.maxA > 0) headHalfW = std::max(headR * .7f, (b.maxA - b.minA) * .5f);
    }
    float headHalfD = std::max(headR * .7f, headDepth * .5f);

    // ---- 3. the skeleton
    say(.35f, "placing the skeleton");
    Rig& rig = ch.rig;
    for (auto& p : rig.rest) p = {};
    for (auto& p : rig.tip) p = {};
    auto zAt = [&](float y) { float z = midZ[vox.row(y)]; return depth[vox.row(y)] > 0 ? z : headC.z; };
    float hipY = crotch + (neck - crotch) * .12f;
    rig.rest[ROOT] = {0, 0, 0};
    rig.rest[HIPS] = {0, hipY, zAt(hipY)};
    rig.rest[SPINE] = {0, lerpf(hipY, neck, .36f), zAt(lerpf(hipY, neck, .36f))};
    rig.rest[CHEST] = {0, lerpf(hipY, neck, .68f), zAt(lerpf(hipY, neck, .68f))};
    rig.rest[NECK] = {0, neck - (neck - crotch) * .04f, zAt(neck)};
    rig.rest[HEAD] = {0, neck + headR * .08f, lerpf(zAt(neck), headC.z, .5f)};
    rig.tip[HEAD] = {0, headTop, headC.z};
    rig.rest[HEAD].y = 2 * headC.y - headTop;  // so that the head ball sits exactly between joint and tip
    rig.rest[HEAD].z = headC.z;

    // legs
    for (int side = 0; side < 2; ++side) {
        float sx = side ? -1.f : 1.f;
        int leg = side ? LEG_R : LEG_L, shin = side ? SHIN_R : SHIN_L, foot = side ? FOOT_R : FOOT_L;
        Vec3 upper(sx * .10f, crotch, 0), lower(sx * .10f, crotch * .35f, 0);
        float toe = .08f;
        if (legsFound) {
            auto pick = [&](float y, Vec3& out, float* front) {
                Blob bestB;
                for (auto& b : sliceBlobs(vox, vox.row(y)))
                    if (b.centre().x * sx > .01f && b.count > bestB.count) bestB = b;
                if (bestB.count > 2) { out = bestB.centre(); if (front) *front = bestB.maxB; return true; }
                return false;
            };
            pick(crotch * .85f, upper, nullptr);
            float front = 0;
            if (pick(crotch * .30f, lower, &front)) toe = std::max(.03f, front - lower.z);
        }
        float ankleY = std::min(.07f, crotch * .38f);
        rig.rest[leg] = {upper.x, crotch + (hipY - crotch) * .5f, upper.z};
        rig.rest[foot] = {lower.x, ankleY, lower.z};
        rig.rest[shin] = lerp(rig.rest[leg], rig.rest[foot], .5f) + Vec3(0, 0, .012f);
        rig.tip[foot] = {lower.x, ankleY * .6f, lower.z + toe};
    }

    // ears: solid voxels well outside the head ball, at or above the head's middle
    for (int side = 0; side < 2; ++side) {
        float sx = side ? -1.f : 1.f;
        int ear = side ? EAR_R : EAR_L, ear2 = side ? EAR_R2 : EAR_L2;
        Vec3 sum, tip; int n = 0; float far = 0;
        for (int k = 0; k < g.nz; ++k)
            for (int j = vox.row(headC.y - headR * .25f); j < g.ny; ++j)
                for (int i = 0; i < g.nx; ++i) {
                    if (!vox.solid(i, j, k)) continue;
                    Vec3 p(vox.x(i), vox.y(j), vox.z(k));
                    if (p.x * sx <= 0) continue;
                    Vec3 d = p - headC;
                    float e = std::sqrt((d.x / headHalfW) * (d.x / headHalfW) + (d.y / headR) * (d.y / headR) + (d.z / headHalfD) * (d.z / headHalfD));
                    if (e < 1.22f) continue;
                    sum += p; ++n;
                    if (e > far) { far = e; tip = p; }
                }
        if (n >= 8) {
            Vec3 mid = sum / (float)n;
            Vec3 dir = normalize(mid - headC);
            Vec3 base = headC + Vec3(dir.x * headHalfW, dir.y * headR, dir.z * headHalfD) * .92f;
            rig.rest[ear] = base;
            rig.rest[ear2] = lerp(base, tip, .5f) + (mid - lerp(base, tip, .5f)) * .5f;
            rig.tip[ear2] = tip;
        } else {
            Vec3 base = headC + Vec3(sx * headHalfW * .7f, headR * .65f, 0);
            rig.rest[ear] = base; rig.rest[ear2] = base + Vec3(sx * .02f, .02f, 0); rig.tip[ear2] = base + Vec3(sx * .04f, .04f, 0);
            if (side == 0) report.notes.push_back("no ears found that stick out: ear motion will be small");
        }
    }

    // arms: start at the hand (the point furthest out sideways below the head) and walk inward
    // until the cut across the arm suddenly grows: that is where it joins the body.
    bool armsFound = true;
    const int armTopRow = vox.row(neck + headR * .9f);
    for (int side = 0; side < 2; ++side) {
        float sx = side ? -1.f : 1.f;
        int arm = side ? ARM_R : ARM_L, fore = side ? FOREARM_R : FOREARM_L, hand = side ? HAND_R : HAND_L;
        int tipI = -1;
        for (int i = side ? 0 : g.nx - 1; side ? i < g.nx : i >= 0; i += side ? 1 : -1) {
            bool any = false;
            for (int k = 0; k < g.nz && !any; ++k)
                for (int j = vox.row(crotch); j <= armTopRow && !any; ++j)
                    if (vox.solid(i, j, k)) {
                        // ears may hang this low: ignore voxels that belong to the head ball's surroundings
                        Vec3 d = Vec3(vox.x(i), vox.y(j), vox.z(k)) - headC;
                        float e = std::sqrt((d.x / headHalfW) * (d.x / headHalfW) + (d.y / headR) * (d.y / headR) + (d.z / headHalfD) * (d.z / headHalfD));
                        if (vox.y(j) > neck && e < 1.6f) continue;
                        any = true;
                    }
            if (any) { tipI = i; break; }
        }
        std::vector<Blob> cuts;
        if (tipI >= 0) {
            // centre of the hand tip
            Blob tipBlob;
            for (int k = 0; k < g.nz; ++k)
                for (int j = vox.row(crotch); j <= armTopRow; ++j)
                    if (vox.solid(tipI, j, k) && !(vox.y(j) > neck + headR * .2f)) { tipBlob.count++; tipBlob.sum += Vec3(vox.x(tipI), vox.y(j), vox.z(k)); }
            if (!tipBlob.count)
                for (int k = 0; k < g.nz; ++k)
                    for (int j = vox.row(crotch); j <= armTopRow; ++j)
                        if (vox.solid(tipI, j, k)) { tipBlob.count++; tipBlob.sum += Vec3(vox.x(tipI), vox.y(j), vox.z(k)); }
            Vec3 at = tipBlob.centre();
            std::vector<int> areas;
            for (int i = tipI; side ? vox.x(i) < -.03f : vox.x(i) > .03f; i += side ? 1 : -1) {
                Blob b = armSlice(vox, i, vox.row(at.y), (int)((at.z - g.lo.z) / h), armTopRow);
                if (!b.count) break;
                if (areas.size() >= 4) {
                    std::vector<int> sorted = areas;
                    std::sort(sorted.begin(), sorted.end());
                    int typical = sorted[sorted.size() * 2 / 3];
                    if (b.count > typical * 2.3f + 6) break;  // reached the body
                }
                areas.push_back(b.count);
                cuts.push_back(b);
                at = b.centre();
            }
        }
        if (cuts.size() >= 5) {
            Vec3 tip = cuts.front().centre(), shoulder = cuts.back().centre();
            shoulder = shoulder + normalize(shoulder - tip) * h * 1.5f;  // a little way into the body
            Vec3 elbow = cuts[cuts.size() / 2].centre();
            rig.rest[arm] = shoulder;
            rig.rest[fore] = lerp(elbow, lerp(shoulder, tip, .5f), .5f);
            rig.rest[hand] = lerp(shoulder, tip, .78f) + (cuts[cuts.size() / 4].centre() - lerp(shoulder, tip, .75f)) * .5f;
            rig.tip[hand] = tip + normalize(tip - shoulder) * h * .5f;
        } else {
            armsFound = false;
            Vec3 shoulder(sx * headHalfW * .62f, neck - (neck - crotch) * .16f, zAt(neck));
            Vec3 dir = normalize(Vec3(sx * .6f, -.8f, 0));
            rig.rest[arm] = shoulder; rig.rest[fore] = shoulder + dir * .09f; rig.rest[hand] = shoulder + dir * .17f; rig.tip[hand] = shoulder + dir * .22f;
        }
    }
    if (!armsFound) report.notes.push_back("the arms do not stand clear of the body: placed them by guess, arm motion may stretch the body");

    // tail: a stub at the back of the hips
    {
        int j = vox.row(hipY);
        float back = rig.rest[HIPS].z - depth[j] * .5f;
        rig.rest[TAIL] = {0, hipY, back + .02f};
        rig.tip[TAIL] = {0, hipY + .01f, back - .03f};
    }
    for (int b = EYE_L; b <= MOUTH_LOW; ++b) rig.rest[b] = headC;

    // ---- 4. make the head top exactly 1 high, so every character has the same scale
    float s = 1.f / std::max(headTop, .3f);
    forEachVertex(ch, [&](Vertex& v) { v.pos = v.pos * s; });
    for (auto& p : rig.rest) p = p * s;
    for (auto& p : rig.tip) p = p * s;
    rig.height = 1;

    report.metrics["crotch"] = crotch * s; report.metrics["neck"] = neck * s; report.metrics["head_radius"] = headR * s;
    report.metrics["legs_found"] = legsFound; report.metrics["arms_found"] = armsFound;
    say(.45f, "binding the body to the skeleton");
    computeSkinWeights(ch, [&](float f) { if (progress) progress(.45f + f * .45f, "binding the body to the skeleton"); });
    if (opt.addFace) { say(.93f, "adding the face"); addFace(ch); }
    report.ok = true;
    return true;
}

}  // namespace px
