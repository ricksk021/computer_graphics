// 投影足迹预计算。
//
// 为什么需要它：求解器的核心操作是"翻转一个体素，然后更新能量"。
// 一次翻转只影响它在每个视图里覆盖的那几个像素，如果每次翻转都重算整张
// 投影，复杂度会高好几个数量级。所以先把「体素 → 像素集合」的映射离线算
// 出来，存成 CSR 结构，之后翻转体素就是一次连续内存遍历。
//
// 投影限制为轴向（三视图：沿 X / Y / Z 的正交平行光）。理由：
//   1. 轴对齐平面对轴对齐体素，投影恰好是轴对齐矩形，足迹可以精确求解，
//      不存在"半覆盖"的歧义；
//   2. 与渲染端逐像素光线投射的采样方式严格一致（都等价于像素中心取样），
//      这样 S2.4 才能把 GPU 画出的影子和这里算出的三视图逐像素对拍。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shadow {

enum class Axis { X = 0, Y = 1, Z = 2 };

// 一个投影视图：沿 axis 方向做正交投影，输出 width×height 的像素图。
//
// 像素轴与网格轴的对应关系（"三视图"约定）：
//   axis == X 时：图像 u ← 网格 y，图像 v ← 网格 z
//   axis == Y 时：图像 u ← 网格 x，图像 v ← 网格 z
//   axis == Z 时：图像 u ← 网格 x，图像 v ← 网格 y
struct ViewSpec {
    Axis axis = Axis::Z;
    int width = 0;
    int height = 0;
};

class Projector {
public:
    Projector() = default;

    // 构建全部视图的足迹表。失败时返回 false 并写入 error。
    bool build(int nx, int ny, int nz, const std::vector<ViewSpec>& views,
               std::string* error = nullptr);

    bool valid() const { return !views_.empty() && voxel_count_ > 0; }

    int nx() const { return nx_; }
    int ny() const { return ny_; }
    int nz() const { return nz_; }
    size_t voxel_count() const { return voxel_count_; }
    size_t view_count() const { return views_.size(); }
    const ViewSpec& view(size_t k) const { return views_[k]; }

    // 与 VoxelGrid 的行主序一致：[z][y][x]
    size_t voxel_index(int x, int y, int z) const {
        return (static_cast<size_t>(z) * static_cast<size_t>(ny_) + static_cast<size_t>(y)) *
                   static_cast<size_t>(nx_) +
               static_cast<size_t>(x);
    }

    // 视图 k 下体素 v 的足迹在 pixels() 中的区间 [begin, end)
    size_t begin(size_t k, size_t v) const { return offsets_[k * (voxel_count_ + 1) + v]; }
    size_t end(size_t k, size_t v) const { return offsets_[k * (voxel_count_ + 1) + v + 1]; }

    // 全部足迹像素（像素索引 = v * width + u，与 Image 的行主序一致）
    const uint32_t* pixels() const { return pixels_.data(); }

    // 直接计算矩形范围（不查表）。供单元测试对拍，也供以后需要按需计算的地方用。
    void project_rect(size_t k, int x, int y, int z, int& u0, int& v0, int& u1, int& v1) const;

    // 统计信息
    size_t footprint_total(size_t k) const;
    double mean_footprint(size_t k) const;

    // 视图 k 中"足迹为空"的体素数量。
    //
    // 当图像分辨率低于网格分辨率（例如 128³ 网格配 64² 目标图）时，一个体素的
    // 横截面可能窄于一个像素，其投影区域内不含任何像素中心，于是它在视图 k 中
    // 完全不可见。这是"按像素中心采样"的必然结果，不是缺陷，但需要让调用方知道：
    // 这类体素对视图 k 的能量没有任何贡献，求解时应该给出警告。
    size_t empty_footprint_count(size_t k) const;

    // 校验：偏移表单调、像素索引在范围内、单个体素内无重复像素
    bool validate(std::string* error = nullptr) const;

private:
    int nx_ = 0;
    int ny_ = 0;
    int nz_ = 0;
    size_t voxel_count_ = 0;
    std::vector<ViewSpec> views_;

    // CSR：视图 k 的偏移表位于 offsets_[k*(V+1) ...]，pixels_ 为所有视图共享的大数组
    std::vector<uint32_t> offsets_;
    std::vector<uint32_t> pixels_;
    std::vector<size_t> empty_counts_;  // 每个视图中足迹为空的体素数
};

}  // namespace shadow
