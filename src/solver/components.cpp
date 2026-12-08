#include "solver/components.h"

#include <algorithm>
#include <numeric>

namespace shadow {
namespace {

inline size_t index3(int x, int y, int z, int nx, int ny) {
    return (static_cast<size_t>(z) * static_cast<size_t>(ny) + static_cast<size_t>(y)) *
               static_cast<size_t>(nx) +
           static_cast<size_t>(x);
}

}  // namespace

ComponentSet label_components(const std::vector<uint8_t>& occ, int nx, int ny, int nz) {
    ComponentSet result;
    if (nx <= 0 || ny <= 0 || nz <= 0) return result;

    const size_t total = static_cast<size_t>(nx) * static_cast<size_t>(ny) * nz;
    if (occ.size() != total) return result;

    result.label.assign(total, -1);

    std::vector<size_t> stack;
    stack.reserve(total);

    for (size_t seed = 0; seed < total; ++seed) {
        if (occ[seed] == 0 || result.label[seed] >= 0) continue;

        const int32_t id = static_cast<int32_t>(result.count);
        size_t size = 0;

        stack.clear();
        stack.push_back(seed);
        result.label[seed] = id;

        while (!stack.empty()) {
            const size_t v = stack.back();
            stack.pop_back();
            ++size;

            const int x = static_cast<int>(v % static_cast<size_t>(nx));
            const int y = static_cast<int>((v / static_cast<size_t>(nx)) % static_cast<size_t>(ny));
            const int z = static_cast<int>(v / (static_cast<size_t>(nx) * static_cast<size_t>(ny)));

            for (int dz = -1; dz <= 1; ++dz) {
                const int cz = z + dz;
                if (cz < 0 || cz >= nz) continue;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int cy = y + dy;
                    if (cy < 0 || cy >= ny) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0 && dz == 0) continue;
                        const int cx = x + dx;
                        if (cx < 0 || cx >= nx) continue;

                        const size_t n = index3(cx, cy, cz, nx, ny);
                        if (occ[n] == 0 || result.label[n] >= 0) continue;
                        result.label[n] = id;
                        stack.push_back(n);
                    }
                }
            }
        }

        result.sizes.push_back(size);
        result.count = result.sizes.size();
    }

    return result;
}

std::vector<uint8_t> prune_components(const std::vector<uint8_t>& occ, int nx, int ny, int nz,
                                      int max_components, size_t min_size,
                                      size_t* removed_components, size_t* removed_voxels) {
    if (removed_components) *removed_components = 0;
    if (removed_voxels) *removed_voxels = 0;

    const ComponentSet cs = label_components(occ, nx, ny, nz);
    if (cs.count == 0) return occ;

    // 按体素数从大到小排序分量
    std::vector<int32_t> order(cs.count);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int32_t a, int32_t b) {
        return cs.sizes[static_cast<size_t>(a)] > cs.sizes[static_cast<size_t>(b)];
    });

    std::vector<uint8_t> keep(cs.count, 0);
    size_t kept = 0;
    for (int32_t id : order) {
        const size_t sz = cs.sizes[static_cast<size_t>(id)];
        if (sz < min_size) continue;                    // 太小，丢弃
        if (max_components > 0 && kept >= static_cast<size_t>(max_components)) break;
        keep[static_cast<size_t>(id)] = 1;
        ++kept;
    }

    std::vector<uint8_t> out(occ.size(), 0);
    size_t removed = 0;
    size_t removed_vox = 0;
    for (size_t v = 0; v < occ.size(); ++v) {
        if (occ[v] == 0) continue;
        const int32_t id = cs.label[v];
        if (id >= 0 && keep[static_cast<size_t>(id)]) {
            out[v] = 1;
        } else {
            ++removed_vox;
        }
    }

    removed = cs.count - kept;
    if (removed_components) *removed_components = removed;
    if (removed_voxels) *removed_voxels = removed_vox;
    return out;
}

}  // namespace shadow
