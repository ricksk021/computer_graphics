// CPU 侧的参考实现与对拍工具。
//
// 用途：验证 GLSL 里的 DDA 体素遍历是否正确。
// 这里刻意用**完全不同的算法**——沿光线做稠密采样（而不是网格步进）——
// 来求首个被占据的体素。如果两者在每个像素上的命中判定一致，说明 DDA
// 没有漏格或越界。
//
// 另外提供"空洞检测"：从图像边界对背景做 flood fill，若有背景像素没被
// 填到，说明它被前景包围——对实心球体而言这必然意味着遍历漏了一格。
#pragma once

#include "core/voxel.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shadow {

// 与 GLSL 端一致的相机参数（基向量已归一化）
struct CameraParams {
    float position[3] = {0.0f, 0.0f, 3.0f};
    float forward[3] = {0.0f, 0.0f, -1.0f};
    float right[3] = {1.0f, 0.0f, 0.0f};
    float up[3] = {0.0f, 1.0f, 0.0f};
    float tan_half_fov = 0.4142f;  // tan(fov/2)，30° 半角 ≈ 0.2679
    float aspect = 1.0f;
};

struct CompareResult {
    size_t total = 0;
    size_t mismatched = 0;  // GPU 与 CPU 命中判定不一致的像素数
    size_t holes = 0;       // 被前景包围的背景像素数（应恒为 0）
    size_t gpu_hits = 0;
    size_t cpu_hits = 0;

    // 不一致像素到最近轮廓像素的距离（像素）。轮廓附近 1~2 像素的差异属于
    // 两种采样方式的亚像素分歧；若出现远离轮廓的孤立不一致，说明遍历逻辑有错。
    // 这里统计"最远的那个不一致像素离轮廓有多远"。
    size_t max_boundary_distance = 0;
    size_t isolated = 0;  // 距离超过 search_radius 的不一致像素数（可视为真错误）

    // 实测轮廓等效半径（像素），用于与解析球体投影半径对照
    double measured_radius = 0.0;
};

// gpu_rgb: 自上而下（第 0 行是图像顶部）的 RGB 数据，每像素 3 字节。
// 体素网格映射到世界坐标 [-1,1]³。
// search_radius: 判定"孤立不一致"的搜索半径（像素），默认 8。
CompareResult compare_with_reference(const VoxelGrid& grid, const CameraParams& camera,
                                     int width, int height, const std::vector<uint8_t>& gpu_rgb,
                                     int samples_per_ray = 8192, int search_radius = 8);

}  // namespace shadow
