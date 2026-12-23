// A solid voxel picture of a mesh. Used for skin weights and for finding body parts.
#pragma once
#include <cstdint>
#include <vector>
#include "character.h"

namespace px {

struct Grid {
    Vec3 lo;
    float h = 0;
    int nx = 0, ny = 0, nz = 0;
    std::vector<uint8_t> solid;
    size_t at(int i, int j, int k) const { return (size_t)((k * ny + j) * nx + i); }
    bool inside(int i, int j, int k) const { return i >= 0 && j >= 0 && k >= 0 && i < nx && j < ny && k < nz; }
    void cell(Vec3 p, int& i, int& j, int& k) const {
        i = (int)std::floor((p.x - lo.x) / h); j = (int)std::floor((p.y - lo.y) / h); k = (int)std::floor((p.z - lo.z) / h);
        i = std::max(0, std::min(nx - 1, i)); j = std::max(0, std::min(ny - 1, j)); k = std::max(0, std::min(nz - 1, k));
    }
};

// Marks every voxel the surface touches, then fills the inside.
Grid voxelize(const std::vector<const MeshPart*>& parts, int resolution);

}  // namespace px
