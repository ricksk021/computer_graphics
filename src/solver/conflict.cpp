#include "solver/conflict.h"

#include "core/target_gen.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace shadow {
namespace {

// 与 Projector::project_rect 完全相同的像素范围规则：
// 用像素中心判断覆盖，而不是"任意重叠"。
std::pair<int, int> pixel_range(double lo, double hi, int n) {
    int a = static_cast<int>(std::ceil(lo - 0.5));
    int b = static_cast<int>(std::ceil(hi - 0.5)) - 1;
    if (a < 0) a = 0;
    if (b > n - 1) b = n - 1;
    return {a, b};
}

}  // namespace

std::vector<uint8_t> build_conflict_atlas(const VoxelGrid& grid, const TargetSet& targets,
                                          ConflictStats* stats) {
    const int W = targets.width();
    const int H = targets.height();
    const int nx = grid.nx();
    const int ny = grid.ny();
    const int nz = grid.nz();
    if (W <= 0 || H <= 0 || nx <= 0 || ny <= 0 || nz <= 0) return {};

    std::vector<uint8_t> atlas(static_cast<size_t>(W) * 3 * H, 0);

    for (int axis = 0; axis < 3; ++axis) {
        // 该视图的 (u, v) 对应的网格轴
        int nu = 0;
        int nv = 0;
        if (axis == 0) {
            nu = ny;
            nv = nz;
        } else if (axis == 1) {
            nu = nx;
            nv = nz;
        } else {
            nu = nx;
            nv = ny;
        }

        const double su = static_cast<double>(W) / static_cast<double>(nu);
        const double sv = static_cast<double>(H) / static_cast<double>(nv);

        // 先把"实际投出的影子"累出来（OR 投影：有任一占据体素就挡光）
        std::vector<uint8_t> shadow(static_cast<size_t>(W) * H, 0);
        for (int z = 0; z < nz; ++z) {
            for (int y = 0; y < ny; ++y) {
                for (int x = 0; x < nx; ++x) {
                    if (grid.get(x, y, z) == 0) continue;
                    int u = 0;
                    int v = 0;
                    if (axis == 0) {
                        u = y;
                        v = z;
                    } else if (axis == 1) {
                        u = x;
                        v = z;
                    } else {
                        u = x;
                        v = y;
                    }
                    const auto ru = pixel_range(u * su, (u + 1) * su, W);
                    const auto rv = pixel_range(v * sv, (v + 1) * sv, H);
                    for (int pv = rv.first; pv <= rv.second; ++pv) {
                        for (int pu = ru.first; pu <= ru.second; ++pu) {
                            shadow[static_cast<size_t>(pv) * W + pu] = 1;
                        }
                    }
                }
            }
        }

        // 再逐像素和该视图的目标比较
        const Image& target = targets.view(static_cast<size_t>(axis));
        if (static_cast<int>(target.width()) != W || static_cast<int>(target.height()) != H) {
            continue;
        }
        for (int pv = 0; pv < H; ++pv) {
            for (int pu = 0; pu < W; ++pu) {
                const size_t p = static_cast<size_t>(pv) * W + pu;
                const bool want = target.bytes()[p] != 0;
                const bool got = shadow[p] != 0;

                uint8_t code = 0;
                if (want && !got) {
                    code = 2;  // 该亮却暗：缺影子
                    if (stats != nullptr) ++stats->missing[axis];
                } else if (!want && got) {
                    code = 1;  // 该暗却亮：多影子
                    if (stats != nullptr) ++stats->extra[axis];
                } else {
                    if (stats != nullptr) ++stats->correct[axis];
                }
                atlas[static_cast<size_t>(pv) * (W * 3) + static_cast<size_t>(axis) * W + pu] =
                    code;
            }
        }
    }

    return atlas;
}

}  // namespace shadow
