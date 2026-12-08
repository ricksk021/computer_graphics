#include "render/dda_reference.h"

#include <algorithm>
#include <cmath>
#include <deque>

namespace shadow {
namespace {

// 世界坐标 -> 体素坐标（[0,1]³ 映射到 [0,N)³）
inline void world_to_cell(const float p[3], int n, float out[3]) {
    out[0] = (p[0] + 1.0f) * 0.5f * static_cast<float>(n);
    out[1] = (p[1] + 1.0f) * 0.5f * static_cast<float>(n);
    out[2] = (p[2] + 1.0f) * 0.5f * static_cast<float>(n);
}

inline bool occupied_at_world(const VoxelGrid& grid, const float p[3]) {
    float c[3];
    world_to_cell(p, grid.nx(), c);
    const int x = static_cast<int>(std::floor(c[0]));
    const int y = static_cast<int>(std::floor(c[1]));
    const int z = static_cast<int>(std::floor(c[2]));
    if (x < 0 || y < 0 || z < 0 || x >= grid.nx() || y >= grid.ny() || z >= grid.nz()) {
        return false;
    }
    return grid.get(x, y, z) != 0;
}

// 射线与 [-1,1]³ 求交
inline bool ray_box(const float origin[3], const float dir[3], float& t_enter, float& t_exit) {
    float t0 = -1e30f;
    float t1 = 1e30f;
    for (int i = 0; i < 3; ++i) {
        const float o = origin[i];
        const float d = dir[i];
        if (std::fabs(d) < 1e-12f) {
            if (o < -1.0f || o > 1.0f) return false;
            continue;
        }
        float a = (-1.0f - o) / d;
        float b = (1.0f - o) / d;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
    }
    if (t1 < std::max(t0, 0.0f)) return false;
    t_enter = std::max(t0, 0.0f);
    t_exit = t1;
    return true;
}

}  // namespace

CompareResult compare_with_reference(const VoxelGrid& grid, const CameraParams& camera,
                                     int width, int height, const std::vector<uint8_t>& gpu_rgb,
                                     int samples_per_ray, int search_radius) {
    CompareResult result;
    result.total = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (!grid.valid() || width <= 0 || height <= 0 || gpu_rgb.size() != result.total * 3) {
        return result;
    }

    std::vector<uint8_t> gpu_hit(result.total, 0);
    std::vector<uint8_t> cpu_hit(result.total, 0);

    // ---- 逐像素：GPU 判定 + CPU 参考判定 ----
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const size_t index = static_cast<size_t>(py) * width + px;

            // GPU：以亮度阈值判定是否命中。
            // 着色器把背景压得很暗（最大约 0.08），物体是暖亮色（约 0.95/0.72/0.45），
            // 两者亮度差一个数量级，阈值 12000（约 47% 满亮度）可以干净分开。
            const int luminance = static_cast<int>(gpu_rgb[index * 3 + 0]) * 30 +
                                  static_cast<int>(gpu_rgb[index * 3 + 1]) * 59 +
                                  static_cast<int>(gpu_rgb[index * 3 + 2]) * 11;
            const bool gpu = luminance > 12000;

            // CPU：与 shader 相同的像素中心与射线构造
            const float ndc_x = (static_cast<float>(px) + 0.5f) / static_cast<float>(width) *
                                    2.0f -
                                1.0f;
            const float ndc_y = (static_cast<float>(py) + 0.5f) / static_cast<float>(height) *
                                    2.0f -
                                1.0f;
            const float sx = ndc_x * camera.aspect * camera.tan_half_fov;
            // 图像行自上而下，NDC 的 y 向上，故取负
            const float sy = -ndc_y * camera.tan_half_fov;

            float dir[3];
            for (int i = 0; i < 3; ++i) {
                dir[i] = camera.forward[i] + sx * camera.right[i] + sy * camera.up[i];
            }
            const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            for (float& v : dir) v /= length;

            bool cpu = false;
            float t_enter = 0.0f;
            float t_exit = 0.0f;
            if (ray_box(camera.position, dir, t_enter, t_exit)) {
                // 稠密采样：与 DDA 完全不同的算法，用于交叉验证
                const float span = t_exit - t_enter;
                const int steps = std::max(1, samples_per_ray);
                const float dt = span / static_cast<float>(steps);
                for (int s = 0; s < steps; ++s) {
                    const float t = t_enter + (static_cast<float>(s) + 0.5f) * dt;
                    const float p[3] = {
                        camera.position[0] + dir[0] * t,
                        camera.position[1] + dir[1] * t,
                        camera.position[2] + dir[2] * t,
                    };
                    if (occupied_at_world(grid, p)) {
                        cpu = true;
                        break;
                    }
                }
            }

            gpu_hit[index] = gpu ? 1 : 0;
            cpu_hit[index] = cpu ? 1 : 0;
            if (gpu) ++result.gpu_hits;
            if (cpu) ++result.cpu_hits;
            if (gpu != cpu) ++result.mismatched;
        }
    }

    // ---- 空洞检测：从边界 flood fill 背景，未被填到的背景像素即"洞" ----
    std::vector<uint8_t> reached(result.total, 0);
    std::deque<size_t> queue;

    auto push_if_background = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        const size_t i = static_cast<size_t>(y) * width + x;
        if (gpu_hit[i] != 0 || reached[i] != 0) return;
        reached[i] = 1;
        queue.push_back(i);
    };

    for (int x = 0; x < width; ++x) {
        push_if_background(x, 0);
        push_if_background(x, height - 1);
    }
    for (int y = 0; y < height; ++y) {
        push_if_background(0, y);
        push_if_background(width - 1, y);
    }
    while (!queue.empty()) {
        const size_t i = queue.front();
        queue.pop_front();
        const int x = static_cast<int>(i % static_cast<size_t>(width));
        const int y = static_cast<int>(i / static_cast<size_t>(width));
        push_if_background(x - 1, y);
        push_if_background(x + 1, y);
        push_if_background(x, y - 1);
        push_if_background(x, y + 1);
    }

    for (size_t i = 0; i < result.total; ++i) {
        if (gpu_hit[i] == 0 && reached[i] == 0) ++result.holes;
    }

    // ---- 不一致像素离轮廓有多远 ----
    // 轮廓像素定义为"3x3 邻域内 GPU 明暗发生变化"的像素。
    std::vector<uint8_t> silhouette(result.total, 0);
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const uint8_t center = gpu_hit[static_cast<size_t>(py) * width + px];
            bool edge = false;
            for (int dy = -1; dy <= 1 && !edge; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx2 = px + dx;
                    const int ny2 = py + dy;
                    if (nx2 < 0 || ny2 < 0 || nx2 >= width || ny2 >= height) {
                        // 图像边缘视为背景，与前景相邻时也算轮廓
                        if (center != 0) edge = true;
                        continue;
                    }
                    if (gpu_hit[static_cast<size_t>(ny2) * width + nx2] != center) {
                        edge = true;
                        break;
                    }
                }
            }
            if (edge) silhouette[static_cast<size_t>(py) * width + px] = 1;
        }
    }

    // 对每个不一致像素，由近及远搜索轮廓像素，记录所需距离
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            const size_t index = static_cast<size_t>(py) * width + px;
            if (gpu_hit[index] == cpu_hit[index]) continue;

            size_t best = static_cast<size_t>(search_radius) + 1;
            for (int r = 1; r <= search_radius && r < static_cast<int>(best); ++r) {
                bool found = false;
                for (int dy = -r; dy <= r && !found; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;  // 只看这一圈
                        const int nx2 = px + dx;
                        const int ny2 = py + dy;
                        if (nx2 < 0 || ny2 < 0 || nx2 >= width || ny2 >= height) continue;
                        if (silhouette[static_cast<size_t>(ny2) * width + nx2] != 0) {
                            found = true;
                            break;
                        }
                    }
                }
                if (found) {
                    best = static_cast<size_t>(r);
                    break;
                }
            }

            if (best > static_cast<size_t>(search_radius)) {
                ++result.isolated;
            } else if (best > result.max_boundary_distance) {
                result.max_boundary_distance = best;
            }
        }
    }

    // 轮廓等效半径（假设圆对称），用于与解析投影半径对照
    if (result.gpu_hits > 0) {
        result.measured_radius = std::sqrt(static_cast<double>(result.gpu_hits) / 3.14159265358979);
    }

    return result;
}

}  // namespace shadow
