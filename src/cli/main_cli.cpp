// 命令行工具：目前包含目标图生成与（后续的）体素逆求解。
// 无 OpenGL 依赖，可在纯终端环境运行（批量实验靠它）。
#include "core/io.h"
#include "core/png.h"
#include "core/target_gen.h"
#include "core/version.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

namespace fs = std::filesystem;

void print_usage() {
    shadow::print_banner("shadow_solver", "体素逆求解器（命令行，无图形依赖）");
    std::printf("用法:\n");
    std::printf("  shadow_solver <子命令> [选项]\n\n");
    std::printf("子命令:\n");
    std::printf("  gen-targets   生成目标图（.tgt）与预览 PNG\n\n");
    std::printf("gen-targets 选项:\n");
    std::printf("  --preset <名>   预设组合（默认 demo）\n");
    std::printf("                  可用: %s\n", shadow::gen::preset_names());
    std::printf("  --size <像素>   图像边长（默认 128）\n");
    std::printf("  --seed <整数>   随机种子（默认 0），同种子结果必然一致\n");
    std::printf("  --out <目录>    输出目录（默认 assets/targets）\n");
    std::printf("  --font <路径>   指定字体；省略则在常见系统字体里自动查找\n\n");
    std::printf("通用选项:\n");
    std::printf("  -h, --help      显示本帮助\n");
    std::printf("  -v, --version   显示版本信息\n\n");
    std::printf("说明: .tgt 与预览 PNG 中，白色（255）= 期望出现影子的区域。\n");
    std::printf("      体素逆求解功能将在 S1.7 实装。\n");
}

// 解析一个需要取值的选项；失败返回 false
bool take_value(int argc, char** argv, int& i, const char* name, std::string& out) {
    if (i + 1 >= argc) {
        std::fprintf(stderr, "错误: %s 缺少取值\n", name);
        return false;
    }
    out = argv[++i];
    return true;
}

bool parse_int(const std::string& text, int& out) {
    try {
        size_t used = 0;
        const int v = std::stoi(text, &used);
        if (used != text.size()) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_ulong(const std::string& text, unsigned long& out) {
    try {
        size_t used = 0;
        const unsigned long v = std::stoul(text, &used);
        if (used != text.size()) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

int cmd_gen_targets(int argc, char** argv) {
    std::string preset = "demo";
    std::string out_dir = "assets/targets";
    std::string font;
    int size = 128;
    unsigned long seed = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "--preset") {
            if (!take_value(argc, argv, i, "--preset", preset)) return 2;
        } else if (arg == "--out") {
            if (!take_value(argc, argv, i, "--out", out_dir)) return 2;
        } else if (arg == "--font") {
            if (!take_value(argc, argv, i, "--font", font)) return 2;
        } else if (arg == "--size") {
            std::string v;
            if (!take_value(argc, argv, i, "--size", v)) return 2;
            if (!parse_int(v, size) || size <= 0 || size > shadow::io::kMaxDim) {
                std::fprintf(stderr, "错误: --size 取值非法（1..%d）: %s\n", shadow::io::kMaxDim,
                             v.c_str());
                return 2;
            }
        } else if (arg == "--seed") {
            std::string v;
            if (!take_value(argc, argv, i, "--seed", v)) return 2;
            if (!parse_ulong(v, seed)) {
                std::fprintf(stderr, "错误: --seed 取值非法: %s\n", v.c_str());
                return 2;
            }
        } else {
            std::fprintf(stderr, "错误: 未知参数 %s（试试 --help）\n", arg.c_str());
            return 2;
        }
    }

    std::printf("生成目标图: 预设=%s  尺寸=%dx%d  seed=%lu\n", preset.c_str(), size, size, seed);

    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec && !fs::exists(out_dir)) {
        std::fprintf(stderr, "错误: 无法创建输出目录 %s (%s)\n", out_dir.c_str(),
                     ec.message().c_str());
        return 1;
    }

    shadow::TargetSet set;
    std::string error;
    if (!shadow::gen::build_preset(preset, size, static_cast<uint32_t>(seed), font, set, &error)) {
        std::fprintf(stderr, "生成失败: %s\n", error.c_str());
        return 1;
    }

    const std::string tgt_path = (fs::path(out_dir) / (preset + ".tgt")).string();
    const shadow::io::Result saved = shadow::io::save_tgt(tgt_path, set);
    if (!saved.ok()) {
        std::fprintf(stderr, "保存 .tgt 失败: %s\n", saved.message.c_str());
        return 1;
    }

    const shadow::Image sheet = shadow::gen::make_contact_sheet(set);
    const std::string png_path = (fs::path(out_dir) / (preset + "_preview.png")).string();
    if (!shadow::save_png(png_path, sheet)) {
        std::fprintf(stderr, "保存预览 PNG 失败: %s\n", png_path.c_str());
        return 1;
    }

    // 统计每张图的"影子覆盖率"，便于判断生成是否合理
    for (size_t k = 0; k < set.count(); ++k) {
        const shadow::Image& view = set.view(k);
        size_t lit = 0;
        for (uint8_t b : view.bytes()) {
            if (b != 0) ++lit;
        }
        const double pct = 100.0 * static_cast<double>(lit) /
                           static_cast<double>(view.pixel_count());
        std::printf("  视图 %zu: %dx%d，影子覆盖 %.1f%%\n", k, view.width(), view.height(), pct);
    }

    std::printf("已写出:\n  %s\n  %s\n", tgt_path.c_str(), png_path.c_str());
    std::printf("（预览图中白色 = 期望出现影子的区域）\n");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2) {
        const std::string cmd = argv[1];
        if (cmd == "gen-targets") return cmd_gen_targets(argc - 1, argv + 1);
        if (cmd == "-h" || cmd == "--help") {
            print_usage();
            return 0;
        }
        if (cmd == "-v" || cmd == "--version") {
            std::printf("shadow_solver %s (%s)\n", shadow::version(), shadow::build_info().c_str());
            return 0;
        }
        std::fprintf(stderr, "错误: 未知子命令 %s（试试 --help）\n", cmd.c_str());
        return 2;
    }

    print_usage();
    return 0;
}
