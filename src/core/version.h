// 项目版本与构建信息 —— 供两个前端共用，避免各自硬编码。
#pragma once

#include <string>

namespace shadow {

// 版本号由 CMake 通过编译宏注入（见 CMakeLists.txt）
#ifndef SHADOW_VERSION
#define SHADOW_VERSION "0.0.0-unknown"
#endif

// 形如 "0.1.0"
const char* version();

// 形如 "Release | GCC 15.2.0 | C++17"
std::string build_info();

// 打印统一的项目横幅
void print_banner(const char* program, const char* description);

}  // namespace shadow
