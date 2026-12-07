#include "solver/projector.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace shadow {
namespace {

constexpr int kMaxImageDim = 4096;
// 足迹总量上限，防止分辨率配错时一次分配掉几 GB
constexpr size_t kMaxTotalFootprints = 512ull * 1000ull * 1000ull;

// 求"像素中心落在 [lo, hi) 内"的整数像素区间。
//
// 用像素中心而不是"任意重叠"，是为了和渲染端的做法严格一致：
// 渲染时每个像素只沿光线取一个样本，等价于在像素中心判断遮挡。
std::pair<int, int> pixel_range(double lo, double hi, int n) {
    int a = static_cast<int>(std::ceil(lo - 0.5));
    int b = static_cast<int>(std::ceil(hi - 0.5)) - 1;
    if (a < 0) a = 0;
    if (b > n - 1) b = n - 1;
    return {a, b};
}

}  // namespace

bool Projector::build(int nx, int ny, int nz, const std::vector<ViewSpec>& views,
                      std::string* error) {
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };

    if (nx <= 0 || ny <= 0 || nz <= 0) return fail("网格尺寸必须为正");
    if (views.empty()) return fail("至少需要一个视图");
    for (size_t k = 0; k < views.size(); ++k) {
        const ViewSpec& spec = views[k];
        if (spec.width <= 0 || spec.height <= 0 || spec.width > kMaxImageDim ||
            spec.height > kMaxImageDim) {
            return fail("视图 " + std::to_string(k) + " 的图像尺寸非法（1.." +
                        std::to_string(kMaxImageDim) + "）");
        }
    }

    nx_ = nx;
    ny_ = ny;
    nz_ = nz;
    voxel_count_ = static_cast<size_t>(nx) * static_cast<size_t>(ny) * static_cast<size_t>(nz);
    views_ = views;

    offsets_.assign(views.size() * (voxel_count_ + 1), 0);
    pixels_.clear();
    empty_counts_.assign(views.size(), 0);

    // 先估容量：用原点体素的足迹乘以体素数
    size_t estimate = 0;
    for (size_t k = 0; k < views.size(); ++k) {
        int u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        project_rect(k, 0, 0, 0, u0, v0, u1, v1);
        const size_t w = static_cast<size_t>(std::max(0, u1 - u0 + 1));
        const size_t h = static_cast<size_t>(std::max(0, v1 - v0 + 1));
        estimate += w * h;
    }
    estimate *= voxel_count_;
    if (estimate > kMaxTotalFootprints) {
        return fail("足迹总量过大（约 " + std::to_string(estimate / 1000000ull) +
                    " 百万条），请降低网格或图像分辨率");
    }
    pixels_.reserve(std::min(estimate, kMaxTotalFootprints));

    size_t global_start = 0;
    for (size_t k = 0; k < views.size(); ++k) {
        uint32_t* base = &offsets_[k * (voxel_count_ + 1)];
        base[0] = static_cast<uint32_t>(global_start);

        for (int z = 0; z < nz_; ++z) {
            for (int y = 0; y < ny_; ++y) {
                for (int x = 0; x < nx_; ++x) {
                    const size_t before = pixels_.size();
                    int u0 = 0, v0 = 0, u1 = 0, v1 = 0;
                    project_rect(k, x, y, z, u0, v0, u1, v1);
                    for (int v = v0; v <= v1; ++v) {
                        for (int u = u0; u <= u1; ++u) {
                            pixels_.push_back(static_cast<uint32_t>(v * views_[k].width + u));
                        }
                    }
                    if (pixels_.size() == before) ++empty_counts_[k];
                    const size_t idx = voxel_index(x, y, z);
                    base[idx + 1] = static_cast<uint32_t>(pixels_.size());
                }
            }
        }
        global_start = pixels_.size();
    }

    return true;
}

void Projector::project_rect(size_t k, int x, int y, int z, int& u0, int& v0, int& u1,
                             int& v1) const {
    const ViewSpec& spec = views_[k];

    int along_u = 0;
    int along_v = 0;
    int nu = 1;
    int nv = 1;
    switch (spec.axis) {
        case Axis::X:  // 图像 u ← y，v ← z
            along_u = y;
            along_v = z;
            nu = ny_;
            nv = nz_;
            break;
        case Axis::Y:  // 图像 u ← x，v ← z
            along_u = x;
            along_v = z;
            nu = nx_;
            nv = nz_;
            break;
        case Axis::Z:  // 图像 u ← x，v ← y
        default:
            along_u = x;
            along_v = y;
            nu = nx_;
            nv = ny_;
            break;
    }

    const double su = static_cast<double>(spec.width) / static_cast<double>(nu);
    const double sv = static_cast<double>(spec.height) / static_cast<double>(nv);

    const auto ru = pixel_range(along_u * su, (along_u + 1) * su, spec.width);
    const auto rv = pixel_range(along_v * sv, (along_v + 1) * sv, spec.height);

    u0 = ru.first;
    v0 = rv.first;
    u1 = ru.second;
    v1 = rv.second;
}

size_t Projector::footprint_total(size_t k) const {
    const size_t base = k * (voxel_count_ + 1);
    return static_cast<size_t>(offsets_[base + voxel_count_]) - static_cast<size_t>(offsets_[base]);
}

double Projector::mean_footprint(size_t k) const {
    if (voxel_count_ == 0) return 0.0;
    return static_cast<double>(footprint_total(k)) / static_cast<double>(voxel_count_);
}

size_t Projector::empty_footprint_count(size_t k) const {
    return k < empty_counts_.size() ? empty_counts_[k] : 0;
}

bool Projector::validate(std::string* error) const {
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };

    if (!valid()) return fail("投影表尚未构建");

    size_t expected_start = 0;
    for (size_t k = 0; k < views_.size(); ++k) {
        const uint32_t* base = &offsets_[k * (voxel_count_ + 1)];
        if (static_cast<size_t>(base[0]) != expected_start) {
            return fail("视图 " + std::to_string(k) + " 的起始偏移不连续");
        }

        const size_t pixel_limit =
            static_cast<size_t>(views_[k].width) * static_cast<size_t>(views_[k].height);

        for (size_t v = 0; v < voxel_count_; ++v) {
            const uint32_t b = base[v];
            const uint32_t e = base[v + 1];
            if (b > e) return fail("视图 " + std::to_string(k) + " 偏移表非单调");
            if (static_cast<size_t>(e) > pixels_.size()) {
                return fail("视图 " + std::to_string(k) + " 偏移越界");
            }
            for (uint32_t i = b; i < e; ++i) {
                if (static_cast<size_t>(pixels_[i]) >= pixel_limit) {
                    return fail("视图 " + std::to_string(k) + " 存在越界像素索引");
                }
            }
            for (uint32_t i = b; i < e; ++i) {
                for (uint32_t j = i + 1; j < e; ++j) {
                    if (pixels_[i] == pixels_[j]) {
                        return fail("视图 " + std::to_string(k) + " 足迹内出现重复像素");
                    }
                }
            }
        }
        expected_start = static_cast<size_t>(base[voxel_count_]);
    }

    if (expected_start != pixels_.size()) return fail("像素数组尾部存在孤立数据");
    return true;
}

}  // namespace shadow
