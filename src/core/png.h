// PNG 读写（基于 stb_image_write / stb_image）。
//
// 只做一件事：在 Image 与磁盘之间搬运像素，不做颜色空间转换、不缩放。
#pragma once

#include "core/image.h"

#include <string>

namespace shadow {

// 保存为 PNG。支持 1 通道（灰度）与 3 通道（RGB）。
// 目录不存在或写入失败时返回 false。
bool save_png(const std::string& path, const Image& img);

// 读取 PNG，并转换到指定通道数（1 或 3）。
// 文件不存在、格式不支持时返回 false，且不改变 out。
bool load_png(const std::string& path, Image& out, int want_channels = 1);

}  // namespace shadow
