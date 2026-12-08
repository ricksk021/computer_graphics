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
    energy_ = 0;
    occupied_ = 0;
    valid_ = true;

    // 以全空状态初始化
    reset(0);
    return true;
}

void Solver::reset(uint8_t fill) {
    if (!valid_) return;
    // 只有这一条路径：先设占据状态，再完整重算。
    // 故意不为"全 0 / 全 1"各写一套优化逻辑——那样一旦两套实现分叉，
    // 会变成极难定位的错误，而这点性能代价可以忽略。
    std::fill(occ_.begin(), occ_.end(), normalize(fill));
    recompute_energy();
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
            energy_ += d;
        }
    }

    occ_[v] = target_value;
    if (target_value) {
        ++occupied_;
    } else {
        --occupied_;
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

    energy_ = 0;
    for (size_t k = 0; k < views_.size(); ++k) {
        view_error_[k] = 0;
        for (size_t p = 0; p < targets_[k].size(); ++p) {
            const bool s = cov_[k][p] > 0;
            const bool t = targets_[k][p] != 0;
            if (s != t) {
                ++view_error_[k];
                ++energy_;
            }
        }
    }
    return energy_;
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
