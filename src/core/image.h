// 二维图像与"目标图组"。
// 存储顺序为 [y][x][channel]，与 .tgt 文件的字节顺序一致。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shadow {

class Image {
public:
    Image() = default;
    Image(int width, int height, int channels = 1, uint8_t fill = 0);

    int width() const { return width_; }
    int height() const { return height_; }
    int channels() const { return channels_; }

    bool valid() const;
    bool empty() const { return data_.empty(); }
    size_t pixel_count() const;
    size_t byte_size() const;

    bool in_range(int x, int y) const;

    uint8_t get(int x, int y, int c = 0) const;
    void set(int x, int y, uint8_t value, int c = 0);

    void fill(uint8_t value);

    uint8_t* data() { return data_.data(); }
    const uint8_t* data() const { return data_.data(); }

    std::vector<uint8_t>& bytes() { return data_; }
    const std::vector<uint8_t>& bytes() const { return data_; }

    bool assign(int width, int height, int channels, std::vector<uint8_t> bytes);

private:
    size_t index(int x, int y, int c) const;

    int width_ = 0;
    int height_ = 0;
    int channels_ = 1;
    std::vector<uint8_t> data_;
};

// 一组投影目标图：每个视图一张，要求尺寸与通道数完全一致。
// 求解器的约束就来自这里 —— 第 k 个视图对应第 k 盏灯的影子目标。
class TargetSet {
public:
    TargetSet() = default;
    explicit TargetSet(int width, int height, int channels = 1);

    bool valid() const;
    size_t count() const { return views_.size(); }
    bool empty() const { return views_.empty(); }

    int width() const;
    int height() const;
    int channels() const;

    // 尺寸/通道与已有视图不一致时返回 false，不改变原有内容。
    bool add(Image image);

    const Image& view(size_t i) const { return views_[i]; }
    Image& view(size_t i) { return views_[i]; }
    const std::vector<Image>& views() const { return views_; }

    void clear() { views_.clear(); }

private:
    int width_ = 0;
    int height_ = 0;
    int channels_ = 1;
    std::vector<Image> views_;
};

}  // namespace shadow
