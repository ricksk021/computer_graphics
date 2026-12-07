// .vox / .tgt 二进制文件读写。
//
// 格式定义见 方案设计.md §5.3，这里再写一遍以便对照代码：
//
//   .vox
//     0   char[4]  "SVOX"
//     4   u8       version = 1
//     5   u8       channels     1=二值/灰度, 3=彩色透射
//     6   u16      reserved
//     8   u32      nx, ny, nz
//     20  u32      frames       （当前仅支持 1）
//     24  u8[]     data[frames][nz][ny][nx][channels]
//
//   .tgt
//     0   char[4]  "STGT"
//     4   u8       version = 1
//     5   u8       channels
//     6   u16      reserved
//     8   u32      w, h
//     16  u32      count
//     20  u8[]     data[count][h][w][channels]
//
// 全部小端序。读写都用显式字节操作，不依赖主机字节序。
#pragma once

#include "core/image.h"
#include "core/voxel.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace shadow::io {

enum class Status {
    Ok = 0,
    NotFound,           // 文件不存在
    IoError,            // 打开/读写失败
    BadMagic,           // 魔数不匹配（不是本格式）
    UnsupportedVersion, // 版本号不认识
    InvalidHeader,      // 通道数/尺寸等字段非法
    UnsupportedFrames,  // 多帧暂不支持
    SizeMismatch,       // 实际字节数与头部声明不符
};

const char* to_string(Status status);

struct Result {
    Status status = Status::Ok;
    std::string message;

    bool ok() const { return status == Status::Ok; }
    explicit operator bool() const { return ok(); }

    static Result success() { return {}; }
    static Result failure(Status s, std::string msg) { return Result{s, std::move(msg)}; }
};

// 头部固定长度，供测试与文档引用
inline constexpr size_t kVoxHeaderSize = 24;
inline constexpr size_t kTgtHeaderSize = 20;
inline constexpr uint8_t kVoxVersion = 1;
inline constexpr uint8_t kTgtVersion = 1;

// 解析阶段的硬性上限，防止损坏文件触发超大分配
inline constexpr int kMaxDim = 4096;
inline constexpr uint32_t kMaxViews = 16;

Result save_vox(const std::string& path, const VoxelGrid& grid);
Result load_vox(const std::string& path, VoxelGrid& out);

Result save_tgt(const std::string& path, const TargetSet& set);
Result load_tgt(const std::string& path, TargetSet& out);

}  // namespace shadow::io
