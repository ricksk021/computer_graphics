#include "core/io.h"

#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace shadow::io {
namespace {

// ---- 小端序读写（与主机字节序无关）----------------------------------------

void put_u32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xffu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xffu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xffu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xffu);
}

uint32_t get_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

void put_u16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xffu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xffu);
}

// ---- 整文件读写 ------------------------------------------------------------

Result read_all(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return Result::failure(Status::NotFound, "无法打开文件: " + path);

    const std::streamoff size = f.tellg();
    if (size < 0) return Result::failure(Status::IoError, "无法获取文件大小: " + path);

    out.resize(static_cast<size_t>(size));
    f.seekg(0, std::ios::beg);
    if (size > 0 && !f.read(reinterpret_cast<char*>(out.data()), size)) {
        return Result::failure(Status::IoError, "读取失败: " + path);
    }
    return Result::success();
}

Result write_all(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return Result::failure(Status::IoError, "无法写入文件: " + path);

    if (!bytes.empty()) {
        f.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
    }
    f.flush();
    if (!f) return Result::failure(Status::IoError, "写入失败: " + path);
    return Result::success();
}

bool magic_is(const std::vector<uint8_t>& bytes, const char* magic4) {
    return bytes.size() >= 4 && std::memcmp(bytes.data(), magic4, 4) == 0;
}

}  // namespace

const char* to_string(Status status) {
    switch (status) {
        case Status::Ok: return "成功";
        case Status::NotFound: return "文件不存在";
        case Status::IoError: return "读写错误";
        case Status::BadMagic: return "魔数不匹配";
        case Status::UnsupportedVersion: return "不支持的版本";
        case Status::InvalidHeader: return "头部字段非法";
        case Status::UnsupportedFrames: return "不支持多帧";
        case Status::SizeMismatch: return "字节数与头部声明不符";
    }
    return "未知状态";
}

// ---------------------------------------------------------------- .vox 写入

Result save_vox(const std::string& path, const VoxelGrid& grid) {
    if (!grid.valid()) {
        return Result::failure(Status::InvalidHeader, "体素网格无效（维度或通道数不合法）");
    }

    std::vector<uint8_t> out(kVoxHeaderSize + grid.byte_size(), 0);

    out[0] = 'S';
    out[1] = 'V';
    out[2] = 'O';
    out[3] = 'X';
    out[4] = kVoxVersion;
    out[5] = static_cast<uint8_t>(grid.channels());
    put_u16(&out[6], 0);  // reserved
    put_u32(&out[8], static_cast<uint32_t>(grid.nx()));
    put_u32(&out[12], static_cast<uint32_t>(grid.ny()));
    put_u32(&out[16], static_cast<uint32_t>(grid.nz()));
    put_u32(&out[20], 1);  // frames

    if (grid.byte_size() > 0) {
        std::memcpy(out.data() + kVoxHeaderSize, grid.data(), grid.byte_size());
    }
    return write_all(path, out);
}

// ---------------------------------------------------------------- .vox 读取

Result load_vox(const std::string& path, VoxelGrid& out) {
    std::vector<uint8_t> bytes;
    if (Result r = read_all(path, bytes); !r.ok()) return r;

    if (bytes.size() < kVoxHeaderSize) {
        return Result::failure(Status::InvalidHeader,
                               "文件过短，不足 " + std::to_string(kVoxHeaderSize) + " 字节");
    }
    if (!magic_is(bytes, "SVOX")) {
        return Result::failure(Status::BadMagic, "不是 .vox 文件（魔数不是 SVOX）");
    }
    if (bytes[4] != kVoxVersion) {
        return Result::failure(Status::UnsupportedVersion,
                               "版本号 " + std::to_string(bytes[4]) + " 不被支持（期望 " +
                                   std::to_string(kVoxVersion) + "）");
    }

    const int channels = bytes[5];
    if (channels != 1 && channels != 3) {
        return Result::failure(Status::InvalidHeader,
                               "通道数非法: " + std::to_string(channels) + "（只允许 1 或 3）");
    }

    const uint32_t nx = get_u32(&bytes[8]);
    const uint32_t ny = get_u32(&bytes[12]);
    const uint32_t nz = get_u32(&bytes[16]);
    const uint32_t frames = get_u32(&bytes[20]);

    if (nx == 0 || ny == 0 || nz == 0 || nx > static_cast<uint32_t>(kMaxDim) ||
        ny > static_cast<uint32_t>(kMaxDim) || nz > static_cast<uint32_t>(kMaxDim)) {
        return Result::failure(Status::InvalidHeader,
                               "网格尺寸非法: " + std::to_string(nx) + "x" + std::to_string(ny) +
                                   "x" + std::to_string(nz) + "（允许范围 1.." +
                                   std::to_string(kMaxDim) + "）");
    }
    if (frames != 1) {
        return Result::failure(Status::UnsupportedFrames,
                               "暂不支持多帧（frames=" + std::to_string(frames) + "）");
    }

    const uint64_t expected = static_cast<uint64_t>(nx) * ny * nz * channels;
    const uint64_t actual = static_cast<uint64_t>(bytes.size() - kVoxHeaderSize);
    if (expected != actual) {
        return Result::failure(Status::SizeMismatch,
                               "字节数不符：头部声明 " + std::to_string(expected) + "，实际 " +
                                   std::to_string(actual));
    }
    if (expected > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        return Result::failure(Status::InvalidHeader, "数据量超出本机可表示范围");
    }

    std::vector<uint8_t> data(bytes.begin() + static_cast<std::ptrdiff_t>(kVoxHeaderSize),
                              bytes.end());
    if (!out.assign(static_cast<int>(nx), static_cast<int>(ny), static_cast<int>(nz), channels,
                    std::move(data))) {
        return Result::failure(Status::InvalidHeader, "构造体素网格失败");
    }
    return Result::success();
}

// ---------------------------------------------------------------- .tgt 写入

Result save_tgt(const std::string& path, const TargetSet& set) {
    if (!set.valid()) {
        return Result::failure(Status::InvalidHeader,
                               "目标图组无效（为空，或各视图尺寸/通道不一致）");
    }
    if (set.count() > static_cast<size_t>(kMaxViews)) {
        return Result::failure(Status::InvalidHeader,
                               "视图数量过多: " + std::to_string(set.count()) + "（上限 " +
                                   std::to_string(kMaxViews) + "）");
    }

    const size_t per_view = set.view(0).byte_size();
    const size_t total = per_view * set.count();

    std::vector<uint8_t> out(kTgtHeaderSize + total, 0);

    out[0] = 'S';
    out[1] = 'T';
    out[2] = 'G';
    out[3] = 'T';
    out[4] = kTgtVersion;
    out[5] = static_cast<uint8_t>(set.channels());
    put_u16(&out[6], 0);  // reserved
    put_u32(&out[8], static_cast<uint32_t>(set.width()));
    put_u32(&out[12], static_cast<uint32_t>(set.height()));
    put_u32(&out[16], static_cast<uint32_t>(set.count()));

    size_t offset = kTgtHeaderSize;
    for (size_t i = 0; i < set.count(); ++i) {
        const Image& img = set.view(i);
        if (img.byte_size() > 0) {
            std::memcpy(out.data() + offset, img.data(), img.byte_size());
        }
        offset += img.byte_size();
    }
    return write_all(path, out);
}

// ---------------------------------------------------------------- .tgt 读取

Result load_tgt(const std::string& path, TargetSet& out) {
    std::vector<uint8_t> bytes;
    if (Result r = read_all(path, bytes); !r.ok()) return r;

    if (bytes.size() < kTgtHeaderSize) {
        return Result::failure(Status::InvalidHeader,
                               "文件过短，不足 " + std::to_string(kTgtHeaderSize) + " 字节");
    }
    if (!magic_is(bytes, "STGT")) {
        return Result::failure(Status::BadMagic, "不是 .tgt 文件（魔数不是 STGT）");
    }
    if (bytes[4] != kTgtVersion) {
        return Result::failure(Status::UnsupportedVersion,
                               "版本号 " + std::to_string(bytes[4]) + " 不被支持（期望 " +
                                   std::to_string(kTgtVersion) + "）");
    }

    const int channels = bytes[5];
    if (channels != 1 && channels != 3) {
        return Result::failure(Status::InvalidHeader,
                               "通道数非法: " + std::to_string(channels) + "（只允许 1 或 3）");
    }

    const uint32_t w = get_u32(&bytes[8]);
    const uint32_t h = get_u32(&bytes[12]);
    const uint32_t count = get_u32(&bytes[16]);

    if (w == 0 || h == 0 || w > static_cast<uint32_t>(kMaxDim) ||
        h > static_cast<uint32_t>(kMaxDim)) {
        return Result::failure(Status::InvalidHeader,
                               "图像尺寸非法: " + std::to_string(w) + "x" + std::to_string(h));
    }
    if (count == 0 || count > kMaxViews) {
        return Result::failure(Status::InvalidHeader,
                               "视图数量非法: " + std::to_string(count) + "（允许 1.." +
                                   std::to_string(kMaxViews) + "）");
    }

    const uint64_t per_view = static_cast<uint64_t>(w) * h * channels;
    const uint64_t expected = per_view * count;
    const uint64_t actual = static_cast<uint64_t>(bytes.size() - kTgtHeaderSize);
    if (expected != actual) {
        return Result::failure(Status::SizeMismatch,
                               "字节数不符：头部声明 " + std::to_string(expected) + "，实际 " +
                                   std::to_string(actual));
    }

    TargetSet result(static_cast<int>(w), static_cast<int>(h), channels);
    size_t offset = kTgtHeaderSize;
    for (uint32_t i = 0; i < count; ++i) {
        std::vector<uint8_t> chunk(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                                   bytes.begin() + static_cast<std::ptrdiff_t>(offset + per_view));
        offset += static_cast<size_t>(per_view);

        Image img;
        if (!img.assign(static_cast<int>(w), static_cast<int>(h), channels, std::move(chunk))) {
            return Result::failure(Status::InvalidHeader, "构造目标图失败");
        }
        if (!result.add(std::move(img))) {
            return Result::failure(Status::InvalidHeader, "视图尺寸不一致");
        }
    }

    out = std::move(result);
    return Result::success();
}

}  // namespace shadow::io
