#include "solver/solver.h"

#include <algorithm>
#include <utility>

namespace shadow {
namespace {

// 把任意 uint8 规整为 0/1
inline uint8_t normalize(uint8_t v) { return v != 0 ? 1u : 0u; }

}  // namespace

bool Solver::setup(int nx, int ny, int nz, const std::vector<Axis>& axes, const TargetSet& targets,
                   std::string* error) {
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        valid_ = false;
        return false;
    };
    valid_ = false;

    if (nx <= 0 || ny <= 0 || nz <= 0) return fail("网格尺寸必须为正");
    if (axes.empty()) return fail("至少需要一个投影轴");
    if (targets.count() != axes.size()) {
        return fail("投影轴数量（" + std::to_string(axes.size()) + "）与目标图数量（" +
                    std::to_string(targets.count()) + "）不一致");
    }
    if (!targets.valid()) return fail("目标图组无效（为空或各视图尺寸不一致）");
    if (targets.channels() != 1) {
        return fail("求解器当前只支持单通道目标图，收到 " + std::to_string(targets.channels()) +
                    " 通道（彩色模式将在后续步骤实装）");
    }

    std::vector<ViewSpec> views;
    views.reserve(axes.size());
    for (size_t k = 0; k < axes.size(); ++k) {
        views.push_back(ViewSpec{axes[k], targets.width(), targets.height()});
    }

    std::string perr;
    if (!projector_.build(nx, ny, nz, views, &perr)) return fail("投影表构建失败: " + perr);

    views_ = std::move(views);
    image_width_ = targets.width();
    image_height_ = targets.height();

    const size_t pixels = static_cast<size_t>(image_width_) * static_cast<size_t>(image_height_);
    targets_.assign(axes.size(), {});
    cov_.assign(axes.size(), {});
    for (size_t k = 0; k < axes.size(); ++k) {
        targets_[k].resize(pixels, 0);
        const Image& img = targets.view(k);
        for (size_t i = 0; i < pixels; ++i) {
            targets_[k][i] = normalize(img.bytes()[i]);
        }
        cov_[k].assign(pixels, 0);
    }

    occ_.assign(projector_.voxel_count(), 0);
    view_error_.assign(axes.size(), 0);
    data_energy_ = 0;
    surface_ = 0;
    degree_penalty_ = 0;
    occupied_ = 0;
    valid_ = true;

    // 以全空状态初始化
    reset(0);
    return true;
}

void Solver::initialize_intersection() {
    if (!valid_) return;

    for (size_t v = 0; v < occ_.size(); ++v) {
        bool allowed = true;
        for (size_t k = 0; k < views_.size() && allowed; ++k) {
            const uint32_t* px = projector_.pixels();
            for (size_t i = projector_.begin(k, v); i < projector_.end(k, v); ++i) {
                if (!targets_[k][px[i]]) {
                    allowed = false;
                    break;
                }
            }
        }
        occ_[v] = allowed ? 1 : 0;
    }
    recompute_energy();
}

void Solver::reset(uint8_t fill) {
    if (!valid_) return;
    // 只有这一条路径：先设占据状态，再完整重算。
    // 故意不为"全 0 / 全 1"各写一套优化逻辑——那样一旦两套实现分叉，
    // 会变成极难定位的错误，而这点性能代价可以忽略。
    std::fill(occ_.begin(), occ_.end(), normalize(fill));
    recompute_energy();
}

int Solver::occupied_neighbors6(size_t v) const {
    const int nx = projector_.nx();
    const int ny = projector_.ny();
    const int nz = projector_.nz();
    const int x = static_cast<int>(v % static_cast<size_t>(nx));
    const int y = static_cast<int>((v / static_cast<size_t>(nx)) % static_cast<size_t>(ny));
    const int z = static_cast<int>(v / (static_cast<size_t>(nx) * static_cast<size_t>(ny)));

    int n = 0;
    if (x > 0 && occ_[v - 1]) ++n;
    if (x + 1 < nx && occ_[v + 1]) ++n;
    if (y > 0 && occ_[v - static_cast<size_t>(nx)]) ++n;
    if (y + 1 < ny && occ_[v + static_cast<size_t>(nx)]) ++n;
    if (z > 0 && occ_[v - static_cast<size_t>(nx) * static_cast<size_t>(ny)]) ++n;
    if (z + 1 < nz && occ_[v + static_cast<size_t>(nx) * static_cast<size_t>(ny)]) ++n;
    return n;
}

// 加入 v：v 自身新增 (6 - n6) 个面，同时使每个占据邻居少一个暴露面，共减 n6。
//   ΔS = (6 - n6) - n6 = 6 - 2*n6
// 移除则完全相反。
int64_t Solver::delta_surface(size_t v, uint8_t new_value) const {
    const int64_t n6 = occupied_neighbors6(v);
    const int64_t delta = 6 - 2 * n6;
    return normalize(new_value) ? delta : -delta;
}

void Solver::set_surface_weight(int64_t weight) {
    // 权重改变不改变占据与数据项，只影响 energy() 的取值
    surface_weight_ = weight < 0 ? 0 : weight;
}

void Solver::set_degree_weight(int64_t weight, int threshold) {
    degree_weight_ = weight < 0 ? 0 : weight;
    degree_threshold_ = threshold < 1 ? 1 : threshold;
    // 阈值变了，已累计的度数惩罚需要按新阈值重算
    if (!valid_) return;
    degree_penalty_ = 0;
    for (size_t v = 0; v < occ_.size(); ++v) {
        if (occ_[v] == 0) continue;
        const int64_t n6 = occupied_neighbors6(v);
        if (n6 < degree_threshold_) degree_penalty_ += degree_threshold_ - n6;
    }
}

// 度数惩罚的增量。
//
// 加入 v：
//   v 自身贡献 max(0, T - n6(v))；
//   每个占据邻居 u 的 n6 会 +1，其惩罚减少 1（若 n6(u) < T）。
// 移除 v：
//   v 自身贡献取反；
//   每个占据邻居 u 的 n6 会 -1，其惩罚增加 1（若 n6(u) - 1 < T，即 n6(u) <= T）。
//
// 注意 n6(u) 的取值时机：加入时 v 尚未占据，n6(u) 不含 v；移除时 v 仍占据，
// n6(u) 含 v。这与 occupied_neighbors6 直接读 occ_ 的行为一致。
int64_t Solver::delta_degree(size_t v, uint8_t new_value) const {
    if (!valid_ || v >= occ_.size()) return 0;

    const int threshold = degree_threshold_;
    const int n6v = occupied_neighbors6(v);
    const int64_t self_term = std::max(0, threshold - n6v);

    const int nx = projector_.nx();
    const int ny = projector_.ny();
    const int nz = projector_.nz();
    const int x = static_cast<int>(v % static_cast<size_t>(nx));
    const int y = static_cast<int>((v / static_cast<size_t>(nx)) % static_cast<size_t>(ny));
    const int z = static_cast<int>(v / (static_cast<size_t>(nx) * static_cast<size_t>(ny)));

    const size_t stride_y = static_cast<size_t>(nx);
    const size_t stride_z = static_cast<size_t>(nx) * static_cast<size_t>(ny);

    int64_t delta = 0;
    if (normalize(new_value)) {
        delta += self_term;
        const size_t nb[6] = {
            x > 0 ? v - 1 : v,          x + 1 < nx ? v + 1 : v,
            y > 0 ? v - stride_y : v,   y + 1 < ny ? v + stride_y : v,
            z > 0 ? v - stride_z : v,   z + 1 < nz ? v + stride_z : v,
        };
        const bool ok[6] = {x > 0, x + 1 < nx, y > 0, y + 1 < ny, z > 0, z + 1 < nz};
        for (int i = 0; i < 6; ++i) {
            if (!ok[i]) continue;
            const size_t u = nb[i];
            if (occ_[u] == 0) continue;
            const int n6u = occupied_neighbors6(u);  // 不含 v（v 此时为 0）
            if (n6u < threshold) delta -= 1;
        }
    } else {
        delta -= self_term;
        const size_t nb[6] = {
            x > 0 ? v - 1 : v,          x + 1 < nx ? v + 1 : v,
            y > 0 ? v - stride_y : v,   y + 1 < ny ? v + stride_y : v,
            z > 0 ? v - stride_z : v,   z + 1 < nz ? v + stride_z : v,
        };
        const bool ok[6] = {x > 0, x + 1 < nx, y > 0, y + 1 < ny, z > 0, z + 1 < nz};
        for (int i = 0; i < 6; ++i) {
            if (!ok[i]) continue;
            const size_t u = nb[i];
            if (occ_[u] == 0) continue;
            const int n6u = occupied_neighbors6(u);  // 含 v（v 此时为 1）
            if (n6u - 1 < threshold) delta += 1;
        }
    }
    return delta;
}

int64_t Solver::delta_set(size_t v, uint8_t value) const {
    if (!valid_ || v >= occ_.size()) return 0;
    const uint8_t target_value = normalize(value);
    if (occ_[v] == target_value) return 0;

    const int32_t step = target_value ? 1 : -1;
    int64_t delta = 0;
    for (size_t k = 0; k < views_.size(); ++k) {
        const uint32_t* px = projector_.pixels();
        const size_t b = projector_.begin(k, v);
        const size_t e = projector_.end(k, v);
        for (size_t i = b; i < e; ++i) {
            const uint32_t p = px[i];
            const int32_t c = cov_[k][p];
            const bool was_shadow = c > 0;
            const bool now_shadow = (c + step) > 0;
            if (was_shadow == now_shadow) continue;
            const bool tgt = targets_[k][p] != 0;
            delta += (now_shadow == tgt) ? -1 : 1;
        }
    }

    if (surface_weight_ != 0) {
        delta += surface_weight_ * delta_surface(v, target_value);
    }
    if (degree_weight_ != 0) {
        delta += degree_weight_ * delta_degree(v, target_value);
    }
    return delta;
}

void Solver::set(size_t v, uint8_t value) {
    if (!valid_ || v >= occ_.size()) return;
    const uint8_t target_value = normalize(value);
    if (occ_[v] == target_value) return;

    const int32_t step = target_value ? 1 : -1;
    for (size_t k = 0; k < views_.size(); ++k) {
        const uint32_t* px = projector_.pixels();
        const size_t b = projector_.begin(k, v);
        const size_t e = projector_.end(k, v);
        for (size_t i = b; i < e; ++i) {
            const uint32_t p = px[i];
            int32_t& c = cov_[k][p];
            const bool was_shadow = c > 0;
            c += step;
            const bool now_shadow = c > 0;
            if (was_shadow == now_shadow) continue;

            const bool tgt = targets_[k][p] != 0;
            const int32_t d = (now_shadow == tgt) ? -1 : 1;
            if (d > 0) {
                ++view_error_[k];
            } else {
                --view_error_[k];
            }
            data_energy_ += d;
        }
    }

    // 必须在改动 occ_[v] 之前算，因为邻域计数不包含 v 自身，此处无所谓，
    // 但保持"先算后用"的顺序更不容易出错。
    surface_ += delta_surface(v, target_value);
    if (degree_weight_ != 0) {
        degree_penalty_ += delta_degree(v, target_value);
    }

    occ_[v] = target_value;
    if (target_value) {
        ++occupied_;
    } else {
        --occupied_;
    }

    // 翻转日志：到这里状态已经真的变了，记一条供 S4.2 回放
    if (trace_ != nullptr) {
        trace_->record(static_cast<uint32_t>(v), target_value);
    }
}

int64_t Solver::recompute_energy() {
    if (!valid_) return 0;

    for (auto& c : cov_) std::fill(c.begin(), c.end(), 0);
    occupied_ = 0;

    for (size_t v = 0; v < occ_.size(); ++v) {
        if (occ_[v] == 0) continue;
        ++occupied_;
        for (size_t k = 0; k < views_.size(); ++k) {
            const uint32_t* px = projector_.pixels();
            for (size_t i = projector_.begin(k, v); i < projector_.end(k, v); ++i) {
                ++cov_[k][px[i]];
            }
        }
    }

    data_energy_ = 0;
    for (size_t k = 0; k < views_.size(); ++k) {
        view_error_[k] = 0;
        for (size_t p = 0; p < targets_[k].size(); ++p) {
            const bool s = cov_[k][p] > 0;
            const bool t = targets_[k][p] != 0;
            if (s != t) {
                ++view_error_[k];
                ++data_energy_;
            }
        }
    }

    // 表面积与度数惩罚也一并重算，保证增量维护的值不会漂移
    surface_ = 0;
    degree_penalty_ = 0;
    for (size_t v = 0; v < occ_.size(); ++v) {
        if (occ_[v] == 0) continue;
        const int n6 = occupied_neighbors6(v);
        surface_ += 6 - n6;
        if (n6 < degree_threshold_) degree_penalty_ += degree_threshold_ - n6;
    }

    return energy();
}

void Solver::to_voxel_grid(VoxelGrid& out) const {
    if (!valid_) {
        out = VoxelGrid();
        return;
    }
    VoxelGrid grid(nx(), ny(), nz(), 1, 0);
    for (size_t v = 0; v < occ_.size(); ++v) {
        grid.bytes()[v] = occ_[v] ? 255 : 0;
    }
    out = std::move(grid);
}

bool Solver::set_occupancy(const std::vector<uint8_t>& values) {
    if (!valid_ || values.size() != occ_.size()) return false;

    // 挂了翻转日志时走 set() 逐个体素改，这样上采样、剪枝这些批量操作
    // 也会被完整记录——否则"回放到最后一帧"就对不上最终结果。
    if (trace_ != nullptr) {
        for (size_t i = 0; i < values.size(); ++i) {
            const uint8_t want = normalize(values[i]);
            if (occ_[i] != want) set(i, want);
        }
        return true;
    }

    for (size_t i = 0; i < values.size(); ++i) {
        occ_[i] = normalize(values[i]);
    }
    recompute_energy();
    return true;
}

void Solver::shadow_to_image(size_t k, Image& out) const {
    if (!valid_ || k >= views_.size()) {
        out = Image();
        return;
    }
    Image img(image_width_, image_height_, 1, 0);
    for (size_t p = 0; p < cov_[k].size(); ++p) {
        img.bytes()[p] = (cov_[k][p] > 0) ? 255 : 0;
    }
    out = std::move(img);
}

}  // namespace shadow
