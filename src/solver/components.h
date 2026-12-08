// 3D 连通分量标记与剪枝。
//
// 表面积项能压制"毛刺"，但它管不到"漂浮在远处的一小撮体素"——那些小簇
// 往往对影子贡献很小，却是视觉上的噪点。这一步用一次全局标记把它们找出来。
//
// 连通性用 26 邻域（面/棱/角相邻都算连通）。选 26 而不是 6，是因为体素雕塑
// 在斜对角相接时在视觉上仍然是一个整体。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shadow {

struct ComponentSet {
    std::vector<int32_t> label;  // 每个体素的分量编号；未占据为 -1
    std::vector<size_t> sizes;   // 每个分量的体素数
    size_t count = 0;            // 分量个数
};

// 26 邻域连通分量标记。occ 长度必须为 nx*ny*nz。
ComponentSet label_components(const std::vector<uint8_t>& occ, int nx, int ny, int nz);

// 保留最大的 max_components 个分量，同时丢弃体素数小于 min_size 的分量。
//   max_components <= 0 表示不限制个数
//   min_size == 0 表示不限制大小
// removed_components / removed_voxels 若非空，则回写被删除的数量。
std::vector<uint8_t> prune_components(const std::vector<uint8_t>& occ, int nx, int ny, int nz,
                                      int max_components, size_t min_size,
                                      size_t* removed_components = nullptr,
                                      size_t* removed_voxels = nullptr);

}  // namespace shadow
