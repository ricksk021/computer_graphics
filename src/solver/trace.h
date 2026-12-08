// 求解过程的翻转日志（S4.2 优化过程回放）。
//
// 为什么记"翻转"而不是"快照"：128³ 一张快照就是 2 MB，录几十张就上百 MB；
// 而一次翻转只需要 (体素索引 4 字节 + 值 1 字节)。更关键的是，日志能**精确**
// 重建任意时刻的状态——回放到最后一帧必须与直接加载 .vox 完全一致。
//
// 只记录**最后一层**：多分辨率各层的体素索引空间不同（8³ 的索引在 128³ 里
// 没有意义），混在一起无法回放。所以日志 = 最后一层的起始状态（base）
// + 这一层内所有真正改变状态的翻转。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shadow {

class FlipTrace {
public:
    struct Entry {
        uint32_t voxel = 0;
        uint8_t value = 0;  // 翻转后的值（0 或 1）
    };

    bool empty() const { return entries_.empty(); }
    size_t size() const { return entries_.size(); }
    const std::vector<Entry>& entries() const { return entries_; }

    int nx() const { return nx_; }
    int ny() const { return ny_; }
    int nz() const { return nz_; }

    // 设定网格与该层的起始状态（必须在开始记录翻转之前调用）
    bool set_base(int nx, int ny, int nz, const std::vector<uint8_t>& base);
    const std::vector<uint8_t>& base() const { return base_; }

    void record(uint32_t voxel, uint8_t value) { entries_.push_back({voxel, value}); }
    void clear();

    // 从起始状态出发应用前 count 条记录，写入 occ
    void apply_to(std::vector<uint8_t>& occ, size_t count) const;

    bool save(const std::string& path) const;
    bool load(const std::string& path, std::string* error = nullptr);

private:
    int nx_ = 0;
    int ny_ = 0;
    int nz_ = 0;
    std::vector<uint8_t> base_;
    std::vector<Entry> entries_;
};

}  // namespace shadow
