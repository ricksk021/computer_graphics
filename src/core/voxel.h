// 体素网格：三维占据场，也用于彩色模式下的一体化透射率场。
//
// 存储顺序为 [z][y][x][channel]，与 .vox 文件的字节顺序完全一致：
//   * 读写可以直接整块拷贝，不需要重排；
//   * 渲染器上传 GL_TEXTURE_3D 时也不用量子重排。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shadow {

class VoxelGrid {
public:
    VoxelGrid() = default;

    // 构造并填充。通道数只允许 1（二值/灰度）或 3（彩色透射）。
    VoxelGrid(int nx, int ny, int nz, int channels = 1, uint8_t fill = 0);

    int nx() const { return nx_; }
    int ny() const { return ny_; }
    int nz() const { return nz_; }
    int channels() const { return channels_; }

    // 维度与数据量是否自洽（通道数合法、data_.size() == 期望字节数）
    bool valid() const;
    bool has_data() const { return !data_.empty(); }

    size_t voxel_count() const;  // nx * ny * nz
    size_t byte_size() const;    // voxel_count * channels

    bool in_range(int x, int y, int z) const;

    // 要求 in_range；越界时返回 0（读）/ 忽略（写），不抛异常。
    uint8_t get(int x, int y, int z, int c = 0) const;
    void set(int x, int y, int z, uint8_t value, int c = 0);

    void fill(uint8_t value);
    size_t count_nonzero() const;

    uint8_t* data() { return data_.data(); }
    const uint8_t* data() const { return data_.data(); }

    std::vector<uint8_t>& bytes() { return data_; }
    const std::vector<uint8_t>& bytes() const { return data_; }

    // 直接从原始字节接管数据（读文件时用），尺寸必须匹配，否则返回 false。
    bool assign(int nx, int ny, int nz, int channels, std::vector<uint8_t> bytes);

private:
    size_t index(int x, int y, int z, int c) const;

    int nx_ = 0;
    int ny_ = 0;
    int nz_ = 0;
    int channels_ = 1;
    std::vector<uint8_t> data_;
};

}  // namespace shadow
