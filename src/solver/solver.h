// 求解器核心：覆盖计数 + 能量函数 + 增量更新。
//
// 这是整个项目最关键的一个类。核心观察是：
//
//   某个像素的明暗，只取决于"有多少体素挡在它前面"，即覆盖计数 C[p]。
//   翻转一个体素，只会改动它在各视图中覆盖的那几个像素的 C 值，
//   因而能量变化是 O(足迹大小) 的，而不是 O(网格体积)。
//
// 定义（与方案设计 §2 一致）：
//   shadow_k(p) = (C_k[p] > 0)
//   target_k(p) ∈ {0,1}，1 表示该处应当出现影子
//   E = Σ_k Σ_p [ shadow_k(p) != target_k(p) ]
//
// 全部状态（C 数组、能量、占据数、每视图误差）在每次翻转时同步维护，
// 因此 energy() 是 O(1) 查询；同时提供 recompute_energy() 从占据状态
// 完全重算，用于对拍验证增量更新没有引入漂移。
#pragma once

#include "core/image.h"
#include "core/voxel.h"
#include "solver/projector.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shadow {

class Solver {
public:
    Solver() = default;

    // axes 与 targets 的视图数必须一致；图像尺寸取自 targets。
    // 当前仅支持单通道（二值/灰度）目标图，彩色模式留给后续步骤。
    bool setup(int nx, int ny, int nz, const std::vector<Axis>& axes, const TargetSet& targets,
               std::string* error = nullptr);

    bool valid() const { return valid_; }

    int nx() const { return projector_.nx(); }
    int ny() const { return projector_.ny(); }
    int nz() const { return projector_.nz(); }
    size_t voxel_count() const { return projector_.voxel_count(); }
    size_t view_count() const { return projector_.view_count(); }
    int image_width() const { return image_width_; }
    int image_height() const { return image_height_; }

    const Projector& projector() const { return projector_; }

    // 把占据状态重置为全 0 或全 1，并完整重算内部状态
    void reset(uint8_t fill = 0);

    // ---- 查询 --------------------------------------------------------------
    // 注意：所有公开访问器都做边界检查。这不是防御性编程的洁癖——
    // 未 setup 的 Solver 是合法对象，任何越界索引都必须安全返回而不是崩溃。
    int64_t energy() const { return energy_; }
    size_t occupied_count() const { return occupied_; }
    size_t view_error(size_t k) const { return k < view_error_.size() ? view_error_[k] : 0; }
    bool occupied(size_t v) const { return v < occ_.size() && occ_[v] != 0; }
    int32_t coverage(size_t k, size_t p) const {
        if (k >= cov_.size() || p >= cov_[k].size()) return 0;
        return cov_[k][p];
    }
    bool shadow(size_t k, size_t p) const { return coverage(k, p) > 0; }
    bool target(size_t k, size_t p) const {
        if (k >= targets_.size() || p >= targets_[k].size()) return false;
        return targets_[k][p] != 0;
    }

    // ---- 增量更新 ----------------------------------------------------------
    // 只计算"若把体素 v 设为 value，能量会变化多少"，不改变任何状态
    int64_t delta_set(size_t v, uint8_t value) const;

    // 若翻转体素 v，能量会变化多少
    int64_t delta_flip(size_t v) const { return delta_set(v, occupied(v) ? 0 : 1); }

    // 应用修改（value 会被规整为 0/1；与当前值相同时为空操作）
    void set(size_t v, uint8_t value);
    void flip(size_t v) {
        if (v >= occ_.size()) return;
        set(v, occ_[v] ? 0 : 1);
    }

    // ---- 对拍 / 调试 -------------------------------------------------------
    // 从占据状态完全重算覆盖计数、每视图误差与总能量，返回重算后的能量。
    // 用于验证增量更新没有漂移；也可在加载外部状态后重建内部缓存。
    int64_t recompute_energy();

    // 导出为体素网格（单通道，0 或 255）
    void to_voxel_grid(VoxelGrid& out) const;

    // 导出某视图的"实际影子"为图像（0 或 255），供预览与对拍
    void shadow_to_image(size_t k, Image& out) const;

    // 占据状态的快照与恢复（优化器做"保留最优解 + 扰动重启"时要用）。
    // set_occupancy 会校验尺寸并完整重算内部状态，因此不会引入漂移。
    std::vector<uint8_t> occupancy() const { return occ_; }
    bool set_occupancy(const std::vector<uint8_t>& values);

private:
    Projector projector_;
    std::vector<ViewSpec> views_;  // 冗余保存一份，省去频繁访问 projector_
    std::vector<std::vector<uint8_t>> targets_;  // [k][p]，0 或 1
    std::vector<std::vector<int32_t>> cov_;      // [k][p]，覆盖计数
    std::vector<uint8_t> occ_;                   // [v]，0 或 1
    std::vector<size_t> view_error_;             // [k]，错配像素数

    int image_width_ = 0;
    int image_height_ = 0;
    int64_t energy_ = 0;
    size_t occupied_ = 0;
    bool valid_ = false;
};

}  // namespace shadow
