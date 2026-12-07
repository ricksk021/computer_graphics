// 命令行求解器：无 OpenGL 依赖，可在纯终端环境运行（批量实验靠它）。
#include "core/version.h"

#include <cstdio>
#include <cstring>

namespace {

void print_usage() {
    shadow::print_banner("shadow_solver", "体素逆求解器（命令行，无图形依赖）");
    std::printf("用法:\n");
    std::printf("  shadow_solver [选项]\n\n");
    std::printf("选项:\n");
    std::printf("  -h, --help     显示本帮助\n");
    std::printf("  -v, --version  显示版本信息\n\n");
    std::printf("当前为脚手架版本（S0.3），求解功能将在 S1.7 实装。\n");
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
            print_usage();
            return 0;
        }
        if (std::strcmp(argv[i], "-v") == 0 || std::strcmp(argv[i], "--version") == 0) {
            std::printf("shadow_solver %s (%s)\n", shadow::version(), shadow::build_info().c_str());
            return 0;
        }
        std::fprintf(stderr, "未知参数: %s（试试 --help）\n", argv[i]);
        return 2;
    }

    shadow::print_banner("shadow_solver", "体素逆求解器（命令行，无图形依赖）");
    std::printf("当前为脚手架版本（S0.3）。\n");
    std::printf("求解功能将在 S1.7 实装，届时用法为：\n");
    std::printf("  shadow_solver --target a.tgt b.tgt c.tgt --res 64 --out out.vox\n");
    return 0;
}
