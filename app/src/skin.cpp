// Automatic skin weights.
//
// The mesh is turned into a solid voxel grid. For every bone we measure how far each voxel is
// from that bone *travelling only through the inside of the body*. A vertex on the tummy is
// then far from the arm even when the arm rests against it, which plain straight-line distance
// gets wrong. Weights fall off with that distance and are smoothed over the surface.
#include <cmath>
#include <cstdint>
#include <queue>
#include <thread>
#include <unordered_map>
#include <vector>
#include "character.h"
#include "voxel.h"

namespace px {

namespace {

}  // namespace

Grid voxelize(const std::vector<const MeshPart*>& parts, int resolution) {
    Vec3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    for (auto* p : parts)
        for (auto& v : p->verts) { lo = vmin(lo, v.pos); hi = vmax(hi, v.pos); }
    Grid g;
    Vec3 size = hi - lo;
    g.h = std::max(size.x, std::max(size.y, size.z)) / (float)resolution;
    g.lo = lo - Vec3(g.h, g.h, g.h) * 2;
    g.nx = (int)(size.x / g.h) + 5; g.ny = (int)(size.y / g.h) + 5; g.nz = (int)(size.z / g.h) + 5;
    std::vector<uint8_t> shell((size_t)g.nx * g.ny * g.nz, 0);
    // mark every voxel a triangle touches, by sampling the triangle finely
    for (auto* p : parts)
        for (size_t t = 0; t + 2 < p->indices.size(); t += 3) {
            Vec3 a = p->verts[p->indices[t]].pos, b = p->verts[p->indices[t + 1]].pos, c = p->verts[p->indices[t + 2]].pos;
            float longest = std::max(length(b - a), std::max(length(c - a), length(c - b)));
            int n = std::max(1, (int)std::ceil(longest / (g.h * .45f)));
            for (int u = 0; u <= n; ++u)
                for (int v = 0; v <= n - u; ++v) {
                    Vec3 q = a + (b - a) * ((float)u / n) + (c - a) * ((float)v / n);
                    int i, j, k; g.cell(q, i, j, k);
                    shell[g.at(i, j, k)] = 1;
                }
        }
    // flood the outside from a corner; whatever the flood cannot reach is inside
    std::vector<uint8_t> outside(shell.size(), 0);
    std::vector<int> stack = {0};
    outside[0] = 1;
    while (!stack.empty()) {
        int idx = stack.back(); stack.pop_back();
        int i = idx % g.nx, j = (idx / g.nx) % g.ny, k = idx / (g.nx * g.ny);
        static const int d[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (auto& o : d) {
            int a = i + o[0], b = j + o[1], c = k + o[2];
            if (!g.inside(a, b, c)) continue;
            size_t n = g.at(a, b, c);
            if (outside[n] || shell[n]) continue;
            outside[n] = 1; stack.push_back((int)n);
        }
    }
    g.solid.resize(shell.size());
    for (size_t i = 0; i < shell.size(); ++i) g.solid[i] = !outside[i];
    return g;
}

namespace {

// How deep inside the body every solid voxel is (distance to the nearest empty voxel).
std::vector<float> depthField(const Grid& g) {
    std::vector<float> depth(g.solid.size(), 1e9f);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
    for (size_t n = 0; n < g.solid.size(); ++n)
        if (!g.solid[n]) { depth[n] = 0; }
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                if (g.solid[g.at(i, j, k)]) continue;
                bool edge = false;
                for (int a = -1; a <= 1 && !edge; ++a)
                    for (int b = -1; b <= 1 && !edge; ++b)
                        for (int c = -1; c <= 1 && !edge; ++c)
                            if (g.inside(i + a, j + b, k + c) && g.solid[g.at(i + a, j + b, k + c)]) edge = true;
                if (edge) queue.push({0.f, (int)g.at(i, j, k)});
            }
    while (!queue.empty()) {
        auto [d, idx] = queue.top(); queue.pop();
        if (d > depth[idx]) continue;
        int i = idx % g.nx, j = (idx / g.nx) % g.ny, k = idx / (g.nx * g.ny);
        for (int dk = -1; dk <= 1; ++dk)
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    int x = i + di, y = j + dj, z = k + dk;
                    if ((!di && !dj && !dk) || !g.inside(x, y, z)) continue;
                    size_t n = g.at(x, y, z);
                    if (!g.solid[n]) continue;
                    float nd = d + g.h * std::sqrt((float)(di * di + dj * dj + dk * dk));
                    if (nd < depth[n]) { depth[n] = nd; queue.push({nd, (int)n}); }
                }
    }
    return depth;
}

// Distance from one bone to every solid voxel, walking through solid voxels only.
// The bone is first fattened to most of the volume it sits in (a head bone becomes most of
// the head), so a big round part is not out-voted by a thin limb that starts next to it.
std::vector<float> boneDistance(const Grid& g, const std::vector<float>& depth, Vec3 a, Vec3 b, float fatten) {
    std::vector<float> dist(g.solid.size(), 1e9f);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
    int steps = std::max(2, (int)(length(b - a) / (g.h * .5f)) + 1);
    for (int s = 0; s <= steps; ++s) {
        Vec3 p = lerp(a, b, (float)s / steps);
        int i, j, k; g.cell(p, i, j, k);
        // a joint can sit just outside the surface: take the nearest solid voxel around it
        bool found = false;
        for (int r = 0; r <= 6 && !found; ++r)
            for (int dk = -r; dk <= r; ++dk)
                for (int dj = -r; dj <= r; ++dj)
                    for (int di = -r; di <= r; ++di) {
                        if (std::max(std::abs(di), std::max(std::abs(dj), std::abs(dk))) != r) continue;
                        int x = i + di, y = j + dj, z = k + dk;
                        if (!g.inside(x, y, z) || !g.solid[g.at(x, y, z)]) continue;
                        float d0 = g.h * std::sqrt((float)(di * di + dj * dj + dk * dk));
                        size_t n = g.at(x, y, z);
                        if (d0 < dist[n]) { dist[n] = d0; queue.push({d0, (int)n}); }
                        found = true;
                    }
        // fatten: every voxel within 70% of the local thickness belongs to the bone
        float fat = depth[g.at(i, j, k)] < 1e8f ? depth[g.at(i, j, k)] * fatten : 0;
        int reach = (int)(fat / g.h);
        for (int dk = -reach; dk <= reach; ++dk)
            for (int dj = -reach; dj <= reach; ++dj)
                for (int di = -reach; di <= reach; ++di) {
                    int x = i + di, y = j + dj, z = k + dk;
                    if (!g.inside(x, y, z) || di * di + dj * dj + dk * dk > reach * reach) continue;
                    size_t n = g.at(x, y, z);
                    if (g.solid[n] && dist[n] > 0) { dist[n] = 0; queue.push({0.f, (int)n}); }
                }
    }
    while (!queue.empty()) {
        auto [d, idx] = queue.top(); queue.pop();
        if (d > dist[idx]) continue;
        int i = idx % g.nx, j = (idx / g.nx) % g.ny, k = idx / (g.nx * g.ny);
        for (int dk = -1; dk <= 1; ++dk)
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    if (!di && !dj && !dk) continue;
                    int x = i + di, y = j + dj, z = k + dk;
                    if (!g.inside(x, y, z)) continue;
                    size_t n = g.at(x, y, z);
                    if (!g.solid[n]) continue;
                    float nd = d + g.h * std::sqrt((float)(di * di + dj * dj + dk * dk));
                    if (nd < dist[n]) { dist[n] = nd; queue.push({nd, (int)n}); }
                }
    }
    return dist;
}

struct Key3 {
    int x, y, z;
    bool operator==(const Key3& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct Key3Hash {
    size_t operator()(const Key3& k) const { return (size_t)k.x * 73856093u ^ (size_t)k.y * 19349663u ^ (size_t)k.z * 83492791u; }
};

}  // namespace

void computeSkinWeights(Character& ch, const std::function<void(float)>& progress) {
    const Rig& rig = ch.rig;
    std::vector<const MeshPart*> bodies;
    for (auto& p : ch.parts)
        if (p.surface == Surface::Plush) bodies.push_back(&p);
    if (bodies.empty()) return;
    Grid grid = voxelize(bodies, 84);

    // bones that carry the body. Face bones are rigid and handled in addFace().
    const int skinBones[] = {HIPS, SPINE, CHEST, NECK, HEAD, EAR_L, EAR_L2, EAR_R, EAR_R2, ARM_L, FOREARM_L, HAND_L,
                             ARM_R, FOREARM_R, HAND_R, LEG_L, SHIN_L, FOOT_L, LEG_R, SHIN_R, FOOT_R, TAIL};
    const int count = (int)(sizeof(skinBones) / sizeof(int));
    std::vector<std::vector<float>> dist(count);
    std::vector<float> depth = depthField(grid);
    {
        std::vector<std::thread> pool;
        unsigned workers = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
        for (unsigned w = 0; w < workers; ++w)
            pool.emplace_back([&, w] {
                for (int n = (int)w; n < count; n += (int)workers) {
                    int b = skinBones[n];
                    Vec3 a = rig.rest[b], e = rig.boneEnd(b);
                    // The head is one stiff ball, so its bone claims nearly all of it. The neck is
                    // only the seam under it and must not eat into the head.
                    float fatten = .7f;
                    if (b == HEAD) { a = lerp(a, e, .3f); e = lerp(a, e, .6f); fatten = .9f; }
                    if (b == NECK) fatten = .15f;
                    dist[n] = boneDistance(grid, depth, a, e, fatten);
                }
            });
        for (auto& t : pool) t.join();
    }
    if (progress) progress(.7f);

    for (auto& part : ch.parts) {
        if (part.surface != Surface::Plush) continue;
        const size_t nv = part.verts.size();
        std::vector<float> w(nv * count, 0.f);
        for (size_t v = 0; v < nv; ++v) {
            const Vertex& vert = part.verts[v];
            int i, j, k;
            grid.cell(vert.pos - vert.nrm * (grid.h * .6f), i, j, k);
            if (!grid.solid[grid.at(i, j, k)]) grid.cell(vert.pos, i, j, k);
            size_t cell = grid.at(i, j, k);
            float best = 1e9f;
            for (int n = 0; n < count; ++n) best = std::min(best, dist[n][cell]);
            if (best > 1e8f) {  // voxel missed by the fill (thin flap): fall back to straight-line distance
                for (int n = 0; n < count; ++n) {
                    Vec3 a = rig.rest[skinBones[n]], e = rig.boneEnd(skinBones[n]), ab = e - a;
                    float t = dot(ab, ab) > 1e-12f ? clampf(dot(vert.pos - a, ab) / dot(ab, ab), 0, 1) : 0;
                    w[v * count + n] = 1.f / std::pow(length(vert.pos - a - ab * t) + grid.h, 4.f);
                }
                continue;
            }
            for (int n = 0; n < count; ++n) {
                // only bones nearly as close as the closest one get a say
                float rel = (dist[n][cell] - best) / (grid.h * 2.2f);
                w[v * count + n] = std::exp(-rel * rel);
            }
        }
        // smooth over the surface. Vertices at the same place are welded so seams cannot open.
        std::unordered_map<Key3, int, Key3Hash> weld;
        std::vector<int> group(nv);
        int groups = 0;
        for (size_t v = 0; v < nv; ++v) {
            Key3 key{(int)std::lround(part.verts[v].pos.x * 20000), (int)std::lround(part.verts[v].pos.y * 20000), (int)std::lround(part.verts[v].pos.z * 20000)};
            auto it = weld.find(key);
            if (it == weld.end()) it = weld.emplace(key, groups++).first;
            group[v] = it->second;
        }
        std::vector<float> gw((size_t)groups * count, 0.f), next;
        std::vector<int> members(groups, 0);
        for (size_t v = 0; v < nv; ++v) {
            for (int n = 0; n < count; ++n) gw[(size_t)group[v] * count + n] += w[v * count + n];
            members[group[v]]++;
        }
        for (int g2 = 0; g2 < groups; ++g2)
            for (int n = 0; n < count; ++n) gw[(size_t)g2 * count + n] /= (float)members[g2];
        std::vector<std::vector<int>> neighbours(groups);
        for (size_t t = 0; t + 2 < part.indices.size(); t += 3)
            for (int e = 0; e < 3; ++e) {
                int a = group[part.indices[t + e]], b = group[part.indices[t + (e + 1) % 3]];
                if (a != b) { neighbours[a].push_back(b); neighbours[b].push_back(a); }
            }
        for (int pass = 0; pass < 6; ++pass) {
            next = gw;
            for (int g2 = 0; g2 < groups; ++g2) {
                if (neighbours[g2].empty()) continue;
                for (int n = 0; n < count; ++n) {
                    float sum = 0;
                    for (int nb : neighbours[g2]) sum += gw[(size_t)nb * count + n];
                    next[(size_t)g2 * count + n] = lerpf(gw[(size_t)g2 * count + n], sum / (float)neighbours[g2].size(), .6f);
                }
            }
            gw.swap(next);
        }
        // keep the four strongest bones per vertex
        for (size_t v = 0; v < nv; ++v) {
            const float* row = &gw[(size_t)group[v] * count];
            int pick[4] = {0, 0, 0, 0}; float val[4] = {0, 0, 0, 0};
            for (int n = 0; n < count; ++n) {
                float x = row[n];
                for (int s = 0; s < 4; ++s)
                    if (x > val[s]) {
                        for (int m = 3; m > s; --m) { val[m] = val[m - 1]; pick[m] = pick[m - 1]; }
                        val[s] = x; pick[s] = n; break;
                    }
            }
            float total = val[0] + val[1] + val[2] + val[3];
            Vertex& vert = part.verts[v];
            for (int s = 0; s < 4; ++s) {
                vert.joints[s] = (uint8_t)skinBones[pick[s]];
                vert.weights[s] = total > 0 ? val[s] / total : (s == 0 ? 1.f : 0.f);
            }
            if (total <= 0) vert.joints[0] = HIPS;
        }
    }
    if (progress) progress(1.f);
}

}  // namespace px
