// 图形界面：实时渲染与交互演示。
// S0.3 阶段只验证构建链路（能包含 GLFW 头文件并链接成功），
// 真正的窗口与渲染在 S2.1 实装。
#include "core/version.h"

#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstring>

namespace {

void print_usage() {
    shadow::print_banner("shadow_studio", "实时体素渲染与交互（图形界面）");
    std::printf("用法:\n");
    std::printf("  shadow_studio [选项] [体素文件]\n\n");
    std::printf("选项:\n");
    std::printf("  -h, --help     显示本帮助\n");
    std::printf("  -v, --version  显示版本信息\n\n");
    std::printf("当前为脚手架版本（S0.3），窗口与渲染将在 S2.1 实装。\n");
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-h") == 0 || std::strcmp(argv[i], "--help") == 0) {
            print_usage();
            return 0;
        }
        if (std::strcmp(argv[i], "-v") == 0 || std::strcmp(argv[i], "--version") == 0) {
            std::printf("shadow_studio %s (%s)\n", shadow::version(), shadow::build_info().c_str());
            return 0;
        }
    }

    shadow::print_banner("shadow_studio", "实时体素渲染与交互（图形界面）");

    // 不创建窗口、不初始化 GLFW，只读版本字符串：
    // 这既能证明头文件与链接都正常，又不会在没有显示环境的机器上失败。
    const char* glfw_ver = glfwGetVersionString();
    std::printf("GLFW 链接正常，运行时版本: %s\n", glfw_ver ? glfw_ver : "(null)");

    std::printf("\n当前为脚手架版本（S0.3）。\n");
    std::printf("窗口、相机与体素渲染将在 S2.1 实装。\n");
    return 0;
}
