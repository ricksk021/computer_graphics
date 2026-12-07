#include "core/voxel.h"

#include <algorithm>
#include <utility>

namespace shadow {
namespace {

bool valid_channels(int c) { return c == 1 || c == 3; }

bool valid_dim(int v) { return v > 0; }

}  // namespace

VoxelGrid::VoxelGrid(int nx, int ny, int nz, int channels, uint8_t fill) {
    if (!valid_dim(nx) || !valid_dim(ny) || !valid_dim(nz) || !valid_channels(channels)) {
        return;  // 保持无效状态（nx_=0），valid() 返回 false
    }
    nx_ = nx;
    ny_ = ny;
    nz_ = nz;
    channels_ = channels;
    data_.assign(voxel_count() * static_cast<size_t>(channels_), fill);
}

bool VoxelGrid::valid() const {
    if (nx_ <= 0 || ny_ <= 0 || nz_ <= 0) return false;
    if (!valid_channels(channels_)) return false;
    return data_.size() == byte_size();
}

size_t VoxelGrid::voxel_count() const {
    if (nx_ <= 0 || ny_ <= 0 || nz_ <= 0) return 0;
    return static_cast<size_t>(nx_) * static_cast<size_t>(ny_) * static_cast<size_t>(nz_);
}

size_t VoxelGrid::byte_size() const { return voxel_count() * static_cast<size_t>(channels_); }

bool VoxelGrid::in_range(int x, int y, int z) const {
    return x >= 0 && y >= 0 && z >= 0 && x < nx_ && y < ny_ && z < nz_;
}

size_t VoxelGrid::index(int x, int y, int z, int c) const {
    return ((static_cast<size_t>(z) * static_cast<size_t>(ny_) + static_cast<size_t>(y)) *
                static_cast<size_t>(nx_) +
            static_cast<size_t>(x)) *
               static_cast<size_t>(channels_) +
           static_cast<size_t>(c);
}

uint8_t VoxelGrid::get(int x, int y, int z, int c) const {
    if (!in_range(x, y, z) || c < 0 || c >= channels_) return 0;
    const size_t i = index(x, y, z, c);
    return i < data_.size() ? data_[i] : 0;
}

void VoxelGrid::set(int x, int y, int z, uint8_t value, int c) {
    if (!in_range(x, y, z) || c < 0 || c >= channels_) return;
    const size_t i = index(x, y, z, c);
    if (i < data_.size()) data_[i] = value;
}

void VoxelGrid::fill(uint8_t value) { std::fill(data_.begin(), data_.end(), value); }

size_t VoxelGrid::count_nonzero() const {
    size_t n = 0;
    for (uint8_t v : data_) {
        if (v != 0) ++n;
    }
    return n;
}

bool VoxelGrid::assign(int nx, int ny, int nz, int channels, std::vector<uint8_t> bytes) {
    if (!valid_dim(nx) || !valid_dim(ny) || !valid_dim(nz) || !valid_channels(channels)) {
        return false;
    }
    const size_t expect = static_cast<size_t>(nx) * static_cast<size_t>(ny) *
                          static_cast<size_t>(nz) * static_cast<size_t>(channels);
    if (bytes.size() != expect) return false;

    nx_ = nx;
    ny_ = ny;
    nz_ = nz;
    channels_ = channels;
    data_ = std::move(bytes);
    return true;
}

}  // namespace shadow
