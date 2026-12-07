#include "core/version.h"

#include <cstdio>
#include <cstring>

namespace shadow {
namespace {

constexpr const char* kProjectTitle = "光影雕塑 / Shadow Sculpture";

std::string compiler_name() {
#if defined(__clang__)
    return std::string("Clang ") + std::to_string(__clang_major__) + "." +
           std::to_string(__clang_minor__) + "." + std::to_string(__clang_patchlevel__);
#elif defined(__GNUC__)
    return std::string("GCC ") + std::to_string(__GNUC__) + "." +
           std::to_string(__GNUC_MINOR__) + "." + std::to_string(__GNUC_PATCHLEVEL__);
#elif defined(_MSC_VER)
    return std::string("MSVC ") + std::to_string(_MSC_VER);
#else
    return "未知编译器";
#endif
}

}  // namespace

const char* version() { return SHADOW_VERSION; }

std::string build_info() {
    std::string info;
#ifdef NDEBUG
    info += "Release";
#else
    info += "Debug";
#endif
    info += " | " + compiler_name();
    info += " | C++17";
    return info;
}

void print_banner(const char* program, const char* description) {
    const char* line = "==================================================";
    std::printf("%s\n", line);
    std::printf("  %s  v%s\n", kProjectTitle, version());
    std::printf("  %s\n", description);
    std::printf("  构建: %s\n", build_info().c_str());
    std::printf("%s\n", line);
    std::printf("  程序: %s\n\n", program);
}

}  // namespace shadow
