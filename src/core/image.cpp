#include "core/image.h"

#include <algorithm>
#include <utility>

namespace shadow {
namespace {

bool valid_channels(int c) { return c == 1 || c == 3; }
bool valid_dim(int v) { return v > 0; }

}  // namespace

// ---------------------------------------------------------------- Image

Image::Image(int width, int height, int channels, uint8_t fill) {
    if (!valid_dim(width) || !valid_dim(height) || !valid_channels(channels)) return;
    width_ = width;
    height_ = height;
    channels_ = channels;
    data_.assign(pixel_count() * static_cast<size_t>(channels_), fill);
}

bool Image::valid() const {
    if (width_ <= 0 || height_ <= 0) return false;
    if (!valid_channels(channels_)) return false;
    return data_.size() == byte_size();
}

size_t Image::pixel_count() const {
    if (width_ <= 0 || height_ <= 0) return 0;
    return static_cast<size_t>(width_) * static_cast<size_t>(height_);
}

size_t Image::byte_size() const { return pixel_count() * static_cast<size_t>(channels_); }

bool Image::in_range(int x, int y) const {
    return x >= 0 && y >= 0 && x < width_ && y < height_;
}

size_t Image::index(int x, int y, int c) const {
    return (static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)) *
               static_cast<size_t>(channels_) +
           static_cast<size_t>(c);
}

uint8_t Image::get(int x, int y, int c) const {
    if (!in_range(x, y) || c < 0 || c >= channels_) return 0;
    const size_t i = index(x, y, c);
    return i < data_.size() ? data_[i] : 0;
}

void Image::set(int x, int y, uint8_t value, int c) {
    if (!in_range(x, y) || c < 0 || c >= channels_) return;
    const size_t i = index(x, y, c);
    if (i < data_.size()) data_[i] = value;
}

void Image::fill(uint8_t value) { std::fill(data_.begin(), data_.end(), value); }

bool Image::assign(int width, int height, int channels, std::vector<uint8_t> bytes) {
    if (!valid_dim(width) || !valid_dim(height) || !valid_channels(channels)) return false;
    const size_t expect = static_cast<size_t>(width) * static_cast<size_t>(height) *
                          static_cast<size_t>(channels);
    if (bytes.size() != expect) return false;

    width_ = width;
    height_ = height;
    channels_ = channels;
    data_ = std::move(bytes);
    return true;
}

// ---------------------------------------------------------------- TargetSet

TargetSet::TargetSet(int width, int height, int channels) {
    if (!valid_dim(width) || !valid_dim(height) || !valid_channels(channels)) return;
    width_ = width;
    height_ = height;
    channels_ = channels;
}

bool TargetSet::valid() const {
    if (views_.empty()) return false;
    if (width_ <= 0 || height_ <= 0 || !valid_channels(channels_)) return false;
    for (const Image& img : views_) {
        if (img.width() != width_ || img.height() != height_ || img.channels() != channels_) {
            return false;
        }
        if (!img.valid()) return false;
    }
    return true;
}

int TargetSet::width() const { return width_; }
int TargetSet::height() const { return height_; }
int TargetSet::channels() const { return channels_; }

bool TargetSet::add(Image image) {
    if (!image.valid()) return false;
    if (views_.empty()) {
        width_ = image.width();
        height_ = image.height();
        channels_ = image.channels();
    } else if (image.width() != width_ || image.height() != height_ ||
               image.channels() != channels_) {
        return false;
    }
    views_.push_back(std::move(image));
    return true;
}

}  // namespace shadow
