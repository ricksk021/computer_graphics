#include "solver/trace.h"

#include <cstdio>
#include <cstring>

namespace shadow {
namespace {

constexpr char kMagic[4] = {'S', 'F', 'T', 'V'};
constexpr uint32_t kVersion = 2;  // v2 起带 base 状态

}  // namespace

bool FlipTrace::set_base(int nx, int ny, int nz, const std::vector<uint8_t>& base) {
    if (nx <= 0 || ny <= 0 || nz <= 0) return false;
    const size_t total = static_cast<size_t>(nx) * ny * nz;
    if (base.size() != total) return false;

    nx_ = nx;
    ny_ = ny;
    nz_ = nz;
    base_.assign(base.begin(), base.end());
    for (uint8_t& b : base_) b = b != 0 ? 1 : 0;  // 归一化成 0/1
    entries_.clear();
    return true;
}

void FlipTrace::clear() {
    entries_.clear();
    base_.clear();
    nx_ = ny_ = nz_ = 0;
}

void FlipTrace::apply_to(std::vector<uint8_t>& occ, size_t count) const {
    // 自己分配：调用方不必预先知道尺寸
    occ.assign(base_.begin(), base_.end());
    const size_t limit = count < entries_.size() ? count : entries_.size();
    for (size_t i = 0; i < limit; ++i) {
        const Entry& e = entries_[i];
        if (e.voxel < occ.size()) occ[e.voxel] = e.value;
    }
}

bool FlipTrace::save(const std::string& path) const {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) return false;

    const uint32_t n = static_cast<uint32_t>(entries_.size());
    const uint32_t total = static_cast<uint32_t>(base_.size());
    bool ok = true;
    ok = ok && std::fwrite(kMagic, 1, 4, f) == 4;
    ok = ok && std::fwrite(&kVersion, sizeof(kVersion), 1, f) == 1;
    const uint32_t dims[3] = {static_cast<uint32_t>(nx_), static_cast<uint32_t>(ny_),
                              static_cast<uint32_t>(nz_)};
    ok = ok && std::fwrite(dims, sizeof(uint32_t), 3, f) == 3;
    ok = ok && std::fwrite(&total, sizeof(total), 1, f) == 1;
    if (ok && total > 0) ok = std::fwrite(base_.data(), 1, total, f) == total;
    ok = ok && std::fwrite(&n, sizeof(n), 1, f) == 1;

    for (const Entry& e : entries_) {
        ok = ok && std::fwrite(&e.voxel, sizeof(e.voxel), 1, f) == 1;
        ok = ok && std::fwrite(&e.value, sizeof(e.value), 1, f) == 1;
        if (!ok) break;
    }
    std::fclose(f);
    return ok;
}

bool FlipTrace::load(const std::string& path, std::string* error) {
    auto fail = [&](const char* msg) {
        if (error) *error = msg;
        return false;
    };

    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return fail("无法打开翻转日志");

    char magic[4] = {0, 0, 0, 0};
    uint32_t version = 0;
    uint32_t dims[3] = {0, 0, 0};
    uint32_t total = 0;
    uint32_t n = 0;

    if (std::fread(magic, 1, 4, f) != 4 || std::memcmp(magic, kMagic, 4) != 0) {
        std::fclose(f);
        return fail("不是翻转日志文件（magic 不匹配）");
    }
    if (std::fread(&version, sizeof(version), 1, f) != 1 || version != kVersion) {
        std::fclose(f);
        return fail("翻转日志版本不支持（请用当前版本重新生成）");
    }
    if (std::fread(dims, sizeof(uint32_t), 3, f) != 3 ||
        std::fread(&total, sizeof(total), 1, f) != 1) {
        std::fclose(f);
        return fail("翻转日志头部损坏");
    }

    nx_ = static_cast<int>(dims[0]);
    ny_ = static_cast<int>(dims[1]);
    nz_ = static_cast<int>(dims[2]);
    if (static_cast<size_t>(nx_) * ny_ * nz_ != total) {
        std::fclose(f);
        return fail("翻转日志的网格尺寸与基准状态长度不一致");
    }

    base_.assign(total, 0);
    if (total > 0 && std::fread(base_.data(), 1, total, f) != total) {
        std::fclose(f);
        return fail("翻转日志的基准状态不完整");
    }

    if (std::fread(&n, sizeof(n), 1, f) != 1) {
        std::fclose(f);
        return fail("翻转日志缺少记录数");
    }

    entries_.clear();
    entries_.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        Entry e;
        if (std::fread(&e.voxel, sizeof(e.voxel), 1, f) != 1 ||
            std::fread(&e.value, sizeof(e.value), 1, f) != 1) {
            std::fclose(f);
            entries_.clear();
            return fail("翻转日志数据不完整");
        }
        entries_.push_back(e);
    }
    std::fclose(f);
    return true;
}

}  // namespace shadow
