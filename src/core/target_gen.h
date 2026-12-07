// 目标图生成：程序化地造出"希望影子长成什么样"的二维图像。
//
// 生成的图一律是二值图（0 或 255）、单通道，尺寸与网格尺寸无关
// （投影时会按比例映射到墙面像素）。
#pragma once

#include "core/image.h"

#include <cstdint>
#include <string>

namespace shadow::gen {

// ---- 基本图形（居中，尺寸按短边比例给出）----------------------------------
Image circle(int w, int h, double radius_ratio = 0.34);
Image square(int w, int h, double half_ratio = 0.30);
Image triangle(int w, int h, double half_ratio = 0.38);
Image ring(int w, int h, double outer_ratio = 0.40, double inner_ratio = 0.22);

// 随机散点。同一个 seed 必然得到同一张图。
Image noise(int w, int h, uint32_t seed, double density = 0.30);

// 文字（UTF-8）。font_path 为空时自动在常见系统字体里找一个。
// 只渲染一行，等比缩放到能放进图像内并居中。
bool text(const std::string& utf8, int w, int h, const std::string& font_path, Image& out,
          std::string* error = nullptr);

// ---- 预设组合 --------------------------------------------------------------
// demo   : 圆 / 方 / 环     —— 简单、几乎必然可解，用来做第一次端到端验证
// glyph  : A / B / C        —— 文字类目标
// mixed  : 圆 / 字母 / 方    —— 混合复杂度
// noise  : 三张随机图        —— 压力测试，大概率不可解（留给冲突分析用）
bool build_preset(const std::string& preset, int size, uint32_t seed, const std::string& font_path,
                  TargetSet& out, std::string* error = nullptr);

// 供 CLI 列出可用预设
const char* preset_names();

// 把多张视图拼成一张预览图（视图之间留深灰间隔），便于肉眼检查
Image make_contact_sheet(const TargetSet& set, int gap = 6);

}  // namespace shadow::gen
