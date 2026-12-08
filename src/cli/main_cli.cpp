// 命令行工具：目标图生成与体素逆求解。
// 无 OpenGL 依赖，可在纯终端环境运行（批量实验靠它）。
#include "core/io.h"
#include "core/png.h"
#include "core/target_gen.h"
#include "core/version.h"
#include "solver/components.h"
#include "solver/multires.h"
#include "solver/optimizer.h"
#include "solver/solver.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

void print_usage() {
    shadow::print_banner("shadow_solver", "体素逆求解器（命令行，无图形依赖）");
    std::printf("用法:\n");
    std::printf("  shadow_solver <子命令> [选项]\n\n");
    std::printf("子命令:\n");
    std::printf("  gen-targets   生成目标图（.tgt）与预览 PNG\n");
    std::printf("  gen-solid     由已知三维形体投影出目标图（按定义可解）\n");
    std::printf("  solve         由目标图求解体素模型\n\n");
    std::printf("gen-targets 选项:\n");
    std::printf("  --preset <名>   预设组合（默认 demo）\n");
    std::printf("                  可用: %s\n", shadow::gen::preset_names());
    std::printf("  --size <像素>   图像边长（默认 128）\n");
    std::printf("  --seed <整数>   随机种子（默认 0），同种子结果必然一致\n");
    std::printf("  --out <目录>    输出目录（默认 assets/targets）\n");
    std::printf("  --font <路径>   指定字体；省略则在常见系统字体里自动查找\n\n");
    std::printf("solve 选项:\n");
    std::printf("  --target <文件>   目标图（.tgt），必填\n");
    std::printf("  --res <整数>      网格边长（默认 64）\n");
    std::printf("  --sweeps <整数>   每次重启最多扫描多少遍（默认 64）\n");
    std::printf("  --restarts <整数> 最多重启几次（默认 8）\n");
    std::printf("  --multires <整数> 启用多分辨率：从该分辨率逐级翻倍到 --res\n");
    std::printf("                    （例如 --multires 8 --res 64 表示 8→16→32→64）\n");
    std::printf("  --replicate       上采样时按比例复制（默认随机分裂，复制会导致细层卡死）\n");
    std::printf("  --surface <整数>  表面积正则权重：每个暴露面的代价（默认 0 = 关闭）\n");
    std::printf("  --degree <整数>   度数正则权重：孤立体素/悬空端的代价（默认 0 = 关闭）\n");
    std::printf("  --degree-threshold <整数>  度数惩罚的阈值（默认 2）\n");
    std::printf("  --prune <整数>    最终层只保留最大的 N 个连通分量（默认 0 = 不限制）\n");
    std::printf("  --min-component <整数>  丢弃小于该体素数的连通分量（默认 0 = 不限制）\n");
    std::printf("  --post <整数>     剪枝后再跑多少遍 sweep 把影子补回来（默认 0）\n");
    std::printf("  --trace <文件>    记录最后一层的翻转序列（供 GUI 回放）\n");
    std::printf("  --seed <整数>     随机种子（默认 0）\n");
    std::printf("  --out <文件>      输出的 .vox 文件（默认 out.vox）\n");
    std::printf("  --csv <文件>      输出收敛曲线 CSV（可选）\n");
    std::printf("  --preview <文件>  输出对比图 PNG：每行 [目标 | 实际影子]（可选）\n");
    std::printf("  --dump-shadows <目录>  每个视图的实际影子单独存为 shadow_k.png（可选）\n");
    std::printf("  --repeat <整数>   跑 N 个种子取总能量最低者（默认 1）\n");
    std::printf("  --auto            同时尝试「单层」与「多分辨率」两种策略，取更优者\n");
    std::printf("  --init <模式>     最粗层初始状态：empty（默认）或 intersect（交叠初始化）\n\n");
    std::printf("gen-solid 选项:\n");
    std::printf("  --shape <名>      形体：sphere / torus / cross（默认 sphere）\n");
    std::printf("  --res <整数>      真值体素网格边长（默认 64）\n");
    std::printf("  --size <像素>     输出目标图边长（默认 128）\n");
    std::printf("  --out <目录>      输出目录（默认 assets/targets）\n\n");
    std::printf("通用选项:\n");
    std::printf("  -h, --help      显示本帮助\n");
    std::printf("  -v, --version   显示版本信息\n\n");
    std::printf("说明: .tgt 与预览图中，白色（255）= 期望出现影子的区域。\n");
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

// 对比图：K 行 × 2 列，每行是 [目标图 | 实际影子]
shadow::Image make_comparison_sheet(const shadow::TargetSet& targets,
                                    const std::vector<shadow::Image>& shadows, int gap = 6) {
    const int n = static_cast<int>(targets.count());
    const int w = targets.width();
    const int h = targets.height();
    shadow::Image sheet(2 * w + gap, n * h + (n - 1) * gap, 1, 32);

    for (int k = 0; k < n; ++k) {
        const int oy = k * (h + gap);
        // 左：目标
        const shadow::Image& t = targets.view(static_cast<size_t>(k));
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) sheet.set(x, oy + y, t.get(x, y));
        }
        // 右：实际影子
        if (static_cast<size_t>(k) < shadows.size()) {
            const shadow::Image& s = shadows[static_cast<size_t>(k)];
            for (int y = 0; y < h && y < s.height(); ++y) {
                for (int x = 0; x < w && x < s.width(); ++x) {
                    sheet.set(w + gap + x, oy + y, s.get(x, y));
                }
            }
        }
    }
    return sheet;
}

int cmd_solve(int argc, char** argv) {
    std::string target_path;
    std::string out_path = "out.vox";
    std::string csv_path;
    std::string preview_path;
    int res = 64;
    int sweeps = 64;
    int restarts = 8;
    int multires = 0;
    bool replicate = false;
    bool sweeps_given = false;
    bool restarts_given = false;
    unsigned long surface = 0;
    unsigned long degree = 0;
    int degree_threshold = 2;
    int prune = 0;
    unsigned long min_component = 0;
    int post = 0;
    int repeat = 1;
    std::string trace_path;
    bool auto_strategy = false;
    bool init_intersection = false;
    std::string shadows_dir;
    unsigned long seed = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        std::string value;
        if (arg == "--target") {
            if (!take_value(argc, argv, i, "--target", target_path)) return 2;
        } else if (arg == "--out") {
            if (!take_value(argc, argv, i, "--out", out_path)) return 2;
        } else if (arg == "--csv") {
            if (!take_value(argc, argv, i, "--csv", csv_path)) return 2;
        } else if (arg == "--preview") {
            if (!take_value(argc, argv, i, "--preview", preview_path)) return 2;
        } else if (arg == "--res") {
            if (!take_value(argc, argv, i, "--res", value)) return 2;
            if (!parse_int(value, res) || res <= 0 || res > 512) {
                std::fprintf(stderr, "错误: --res 取值非法（1..512）: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--sweeps" || arg == "--iters") {
            if (!take_value(argc, argv, i, arg.c_str(), value)) return 2;
            if (!parse_int(value, sweeps) || sweeps <= 0) {
                std::fprintf(stderr, "错误: %s 取值非法: %s\n", arg.c_str(), value.c_str());
                return 2;
            }
            sweeps_given = true;
        } else if (arg == "--restarts") {
            if (!take_value(argc, argv, i, "--restarts", value)) return 2;
            if (!parse_int(value, restarts) || restarts <= 0) {
                std::fprintf(stderr, "错误: --restarts 取值非法: %s\n", value.c_str());
                return 2;
            }
            restarts_given = true;
        } else if (arg == "--multires") {
            if (!take_value(argc, argv, i, "--multires", value)) return 2;
            if (!parse_int(value, multires) || multires <= 0 || multires > 512) {
                std::fprintf(stderr, "错误: --multires 取值非法（1..512）: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--replicate") {
            replicate = true;
        } else if (arg == "--surface") {
            if (!take_value(argc, argv, i, "--surface", value)) return 2;
            if (!parse_ulong(value, surface)) {
                std::fprintf(stderr, "错误: --surface 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--degree") {
            if (!take_value(argc, argv, i, "--degree", value)) return 2;
            if (!parse_ulong(value, degree)) {
                std::fprintf(stderr, "错误: --degree 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--degree-threshold") {
            if (!take_value(argc, argv, i, "--degree-threshold", value)) return 2;
            if (!parse_int(value, degree_threshold) || degree_threshold < 1) {
                std::fprintf(stderr, "错误: --degree-threshold 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--prune") {
            if (!take_value(argc, argv, i, "--prune", value)) return 2;
            if (!parse_int(value, prune) || prune < 0) {
                std::fprintf(stderr, "错误: --prune 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--min-component") {
            if (!take_value(argc, argv, i, "--min-component", value)) return 2;
            if (!parse_ulong(value, min_component)) {
                std::fprintf(stderr, "错误: --min-component 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--post") {
            if (!take_value(argc, argv, i, "--post", value)) return 2;
            if (!parse_int(value, post) || post < 0) {
                std::fprintf(stderr, "错误: --post 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--repeat") {
            if (!take_value(argc, argv, i, "--repeat", value)) return 2;
            if (!parse_int(value, repeat) || repeat <= 0 || repeat > 256) {
                std::fprintf(stderr, "错误: --repeat 取值非法（1..256）: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--trace") {
            if (!take_value(argc, argv, i, "--trace", trace_path)) return 2;
        } else if (arg == "--dump-shadows") {
            if (!take_value(argc, argv, i, "--dump-shadows", shadows_dir)) return 2;
        } else if (arg == "--auto") {
            auto_strategy = true;
        } else if (arg == "--init") {
            std::string mode;
            if (!take_value(argc, argv, i, "--init", mode)) return 2;
            if (mode == "empty") {
                init_intersection = false;
            } else if (mode == "intersect") {
                init_intersection = true;
            } else {
                std::fprintf(stderr, "错误: --init 只接受 empty 或 intersect，收到 %s\n",
                             mode.c_str());
                return 2;
            }
        } else if (arg == "--seed") {
            if (!take_value(argc, argv, i, "--seed", value)) return 2;
            if (!parse_ulong(value, seed)) {
                std::fprintf(stderr, "错误: --seed 取值非法: %s\n", value.c_str());
                return 2;
            }
        } else {
            std::fprintf(stderr, "错误: 未知参数 %s（试试 --help）\n", arg.c_str());
            return 2;
        }
    }

    if (target_path.empty()) {
        std::fprintf(stderr, "错误: 必须用 --target 指定目标图（.tgt）\n");
        return 2;
    }

    shadow::TargetSet targets;
    const shadow::io::Result loaded = shadow::io::load_tgt(target_path, targets);
    if (!loaded.ok()) {
        std::fprintf(stderr, "读取目标图失败: %s\n", loaded.message.c_str());
        return 1;
    }
    if (targets.count() == 0 || targets.count() > 3) {
        std::fprintf(stderr, "错误: 目标图视图数必须为 1..3，实际 %zu\n", targets.count());
        return 1;
    }

    // 视图 k 依次对应 X / Y / Z 三面墙
    std::vector<shadow::Axis> axes;
    const shadow::Axis all_axes[3] = {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z};
    for (size_t k = 0; k < targets.count(); ++k) axes.push_back(all_axes[k]);

    shadow::Solver solver;
    std::string error;

    if (multires > 0 && (multires > res || res % multires != 0)) {
        std::fprintf(stderr, "错误: --multires 必须能整除 --res 且不大于它（%d vs %d）\n", multires,
                     res);
        return 2;
    }

    // 多分辨率下这两个值是"最粗一层"的预算，会逐层右移；单层时就是全部预算。
    // 若用户没有显式指定，则给金字塔一套更合适的默认值（实测 8/64 时细层预算
    // 衰减到 1 次重启，质量明显不足）。
    if (multires > 0) {
        if (!restarts_given) restarts = 32;
        if (!sweeps_given) sweeps = 64;
    }

    shadow::MultiresOptions mopt;
    mopt.start_res = multires > 0 ? multires : res;
    mopt.final_res = res;
    mopt.random_split = !replicate;
    mopt.seed = static_cast<uint32_t>(seed);
    mopt.base_restarts = restarts;
    mopt.base_sweeps = sweeps;
    mopt.surface_weight = static_cast<int64_t>(surface);
    mopt.degree_weight = static_cast<int64_t>(degree);
    mopt.degree_threshold = degree_threshold;
    mopt.prune_max_components = prune;
    mopt.prune_min_size = static_cast<size_t>(min_component);
    mopt.post_sweeps = post;
    mopt.init_intersection = init_intersection;

    // 翻转日志（可选）：只记最后一层，供 GUI 回放
    shadow::FlipTrace trace;
    if (!trace_path.empty()) {
        if (repeat > 1) {
            std::fprintf(stderr, "错误: --trace 不能与 --repeat 同用（多策略/多种子会互相覆盖日志）\n");
            return 2;
        }
        mopt.trace = &trace;
    }

    std::printf("求解: %s\n", target_path.c_str());
    std::printf("  网格 %d³，视图 %zu，目标图 %dx%d\n", res, targets.count(), targets.width(),
                targets.height());
    if (multires > 0) {
        std::printf("  多分辨率: %d → %d，%s，最粗层预算 %d 次重启 × %d 遍\n", multires, res,
                    replicate ? "复制上采样" : "随机分裂上采样", restarts, sweeps);
    }
    if (surface > 0 || degree > 0 || prune > 0 || min_component > 0) {
        std::printf("  正则化:");
        if (surface > 0) std::printf(" 表面积权重 %lu", surface);
        if (degree > 0) std::printf(" 度数权重 %lu（阈值 %d）", degree, degree_threshold);
        if (prune > 0) std::printf(" 保留前 %d 个分量", prune);
        if (min_component > 0) std::printf(" 丢弃小于 %lu 的分量", min_component);
        if (post > 0) std::printf(" 剪枝后精修 %d 遍", post);
        std::printf("\n");
    }

    shadow::MultiresOutcome outcome;
    {
        // 策略列表：--auto 时同时尝试"单层"与"多分辨率"，取总能量更低者。
        // 实测两者互有胜负——自洽目标上单层常常找到精确解（cross 0.00% vs 2.16%），
        // 不自洽目标上多分辨率更好（demo 4.94% vs 5.37%），没有全局更优的一方。
        std::vector<std::pair<std::string, shadow::MultiresOptions>> strategies;
        if (auto_strategy) {
            shadow::MultiresOptions single = mopt;
            single.start_res = res;  // 单层：直接在最终分辨率上贪心
            strategies.emplace_back("单层", single);

            shadow::MultiresOptions multi = mopt;
            if (multi.start_res >= multi.final_res) multi.start_res = 8;
            strategies.emplace_back("多分辨率", multi);
        } else {
            strategies.emplace_back("默认", mopt);
        }

        int64_t best_energy = 0;
        bool have_best = false;
        std::string best_label;

        for (const auto& entry : strategies) {
            for (int r = 0; r < repeat; ++r) {
                shadow::MultiresOptions trial_options = entry.second;
                trial_options.seed =
                    entry.second.seed + static_cast<uint32_t>(r) * 100003u;

                shadow::MultiresOutcome trial =
                    shadow::solve_multires(axes, targets, trial_options);
                if (!trial.ok) {
                    std::fprintf(stderr, "  [%s 第 %d 次] 失败: %s\n", entry.first.c_str(), r + 1,
                                 trial.error.c_str());
                    continue;
                }
                const int64_t energy = trial.levels.back().energy_after;
                if (strategies.size() > 1 || repeat > 1) {
                    std::printf("  [%s 第 %d/%d 次 seed=%u] 总能量 %lld\n", entry.first.c_str(),
                                r + 1, repeat, trial_options.seed, (long long)energy);
                }
                if (!have_best || energy < best_energy) {
                    have_best = true;
                    best_energy = energy;
                    best_label = entry.first;
                    outcome = std::move(trial);
                }
            }
        }

        if (!have_best) {
            std::fprintf(stderr, "错误: 所有运行都失败了\n");
            return 1;
        }
        if (strategies.size() > 1 || repeat > 1) {
            std::printf("  采用「%s」的结果（总能量 %lld）\n", best_label.c_str(),
                        (long long)best_energy);
        }
    }

    if (!outcome.ok) {
        std::fprintf(stderr, "求解失败: %s\n", outcome.error.c_str());
        return 1;
    }
    const shadow::Solver& final_solver = outcome.solver;

    for (size_t k = 0; k < final_solver.view_count(); ++k) {
        const size_t empty = final_solver.projector().empty_footprint_count(k);
        if (empty > 0) {
            std::fprintf(stderr,
                         "警告: 视图 %zu 有 %zu 个体素足迹为空（目标图分辨率低于网格），"
                         "这些体素在该视图中不可见\n",
                         k, empty);
        }
    }

    const double pixels = static_cast<double>(targets.count()) * targets.width() * targets.height();

    for (const auto& level : outcome.levels) {
        std::printf("  %2d³: 数据项 %lld（误差 %.2f%%），总能量 %lld，扫描 %d 遍，%.2f 秒",
                    level.res, (long long)level.data_energy_after,
                    pixels > 0 ? 100.0 * static_cast<double>(level.data_energy_after) / pixels : 0.0,
                    (long long)level.energy_after, level.optimize.sweeps, level.seconds);
        if (level.pruned_voxels > 0) {
            std::printf("，剪除 %zu 分量 / %zu 体素", level.pruned_components, level.pruned_voxels);
        }
        std::printf("\n");
    }

    const shadow::MultiresLevel& last = outcome.levels.back();
    const int64_t initial_energy = outcome.levels.front().energy_before;
    const int64_t best_data = last.data_energy_after;

    std::printf("  初始能量 %lld（误差 %.2f%%）\n", (long long)initial_energy,
                pixels > 0 ? 100.0 * static_cast<double>(initial_energy) / pixels : 0.0);
    std::printf("  最终数据项 %lld（误差 %.2f%%），总能量 %lld（含正则项）\n",
                (long long)best_data,
                pixels > 0 ? 100.0 * static_cast<double>(best_data) / pixels : 0.0,
                (long long)last.energy_after);
    std::printf("  总耗时 %.2f 秒，占据体素 %zu / %zu，暴露面 %lld\n", outcome.seconds,
                final_solver.occupied_count(), final_solver.voxel_count(),
                (long long)final_solver.surface_energy());

    {
        const shadow::ComponentSet cs = shadow::label_components(
            final_solver.occupancy(), final_solver.nx(), final_solver.ny(), final_solver.nz());
        std::printf("  连通分量 %zu 个", cs.count);
        if (cs.count > 0 && cs.count <= 8) {
            std::printf("（体素数:");
            for (size_t i = 0; i < cs.sizes.size(); ++i) std::printf(" %zu", cs.sizes[i]);
            std::printf("）");
        }
        std::printf("\n");
    }

    for (size_t k = 0; k < final_solver.view_count(); ++k) {
        // 覆盖率对比是判断"结果是否合理"的第一手数据：
        // 若两者差距很大，说明影子形状本身就错了，而不是边缘细节问题。
        size_t target_on = 0;
        for (size_t p = 0; p < static_cast<size_t>(targets.width()) * targets.height(); ++p) {
            if (final_solver.target(k, p)) ++target_on;
        }
        size_t shadow_on = 0;
        for (size_t p = 0;
             p < static_cast<size_t>(final_solver.image_width()) * final_solver.image_height();
             ++p) {
            if (final_solver.shadow(k, p)) ++shadow_on;
        }
        const double total = static_cast<double>(targets.width()) * targets.height();
        std::printf("  视图 %zu: 目标覆盖 %.1f%%，影子覆盖 %.1f%%，错配 %zu / %zu\n", k,
                    100.0 * static_cast<double>(target_on) / total,
                    100.0 * static_cast<double>(shadow_on) / total, final_solver.view_error(k),
                    static_cast<size_t>(targets.width()) * targets.height());
    }

    shadow::VoxelGrid grid;
    final_solver.to_voxel_grid(grid);
    const shadow::io::Result saved = shadow::io::save_vox(out_path, grid);
    if (!saved.ok()) {
        std::fprintf(stderr, "保存体素文件失败: %s\n", saved.message.c_str());
        return 1;
    }
    std::printf("已写出体素文件: %s\n", out_path.c_str());

    if (!trace_path.empty()) {
        if (!trace.save(trace_path)) {
            std::fprintf(stderr, "保存翻转日志失败: %s\n", trace_path.c_str());
            return 1;
        }
        std::printf("已写出翻转日志: %s（%zu 条翻转，基准网格 %d³）\n", trace_path.c_str(),
                    trace.size(), trace.nx());
    }

    if (!csv_path.empty()) {
        std::FILE* f = std::fopen(csv_path.c_str(), "w");
        if (!f) {
            std::fprintf(stderr, "无法写入 CSV: %s\n", csv_path.c_str());
            return 1;
        }
        std::fprintf(f, "# views=%zu image=%dx%d seed=%lu multires=%d res=%d sweeps=%d restarts=%d\n",
                     targets.count(), targets.width(), targets.height(), seed, multires, res, sweeps,
                     restarts);
        std::fprintf(f, "res,sweep,restart,energy,error_ratio\n");
        for (const auto& level : outcome.levels) {
            for (const auto& sample : level.optimize.curve) {
                std::fprintf(f, "%d,%d,%d,%lld,%.6f\n", level.res, sample.sweep, sample.restart,
                             (long long)sample.energy,
                             pixels > 0 ? static_cast<double>(sample.energy) / pixels : 0.0);
            }
        }
        std::fclose(f);
        std::printf("已写出收敛曲线: %s\n", csv_path.c_str());
    }

    if (!preview_path.empty()) {
        std::vector<shadow::Image> shadows;
        for (size_t k = 0; k < final_solver.view_count(); ++k) {
            shadow::Image img;
            final_solver.shadow_to_image(k, img);
            shadows.push_back(std::move(img));
        }
        const shadow::Image sheet = make_comparison_sheet(targets, shadows);
        if (!shadow::save_png(preview_path, sheet)) {
            std::fprintf(stderr, "保存对比图失败: %s\n", preview_path.c_str());
            return 1;
        }
        std::printf("已写出对比图: %s（左列=目标，右列=实际影子）\n", preview_path.c_str());
    }

    if (!shadows_dir.empty()) {
        std::error_code ec;
        fs::create_directories(shadows_dir, ec);
        bool all_ok = true;
        for (size_t k = 0; k < final_solver.view_count(); ++k) {
            shadow::Image img;
            final_solver.shadow_to_image(k, img);
            const std::string p =
                (fs::path(shadows_dir) / ("shadow_" + std::to_string(k) + ".png")).string();
            if (!shadow::save_png(p, img)) {
                std::fprintf(stderr, "保存三视图失败: %s\n", p.c_str());
                all_ok = false;
            }
        }
        if (all_ok) {
            std::printf("已写出三视图: %s/shadow_0..%zu.png\n", shadows_dir.c_str(),
                        final_solver.view_count() - 1);
        }
    }

    return 0;
}

// 由已知三维形体投影出三视图，得到一组**按定义可解**的目标图。
//
// 用途有两个：
//   1. 验证求解器在自洽目标上的表现（这类目标存在精确解，误差应接近 0）；
//   2. 演示时想要"影子几乎完美"的效果，就该用这种目标，而不是三张互不相容的图。
int cmd_gen_solid(int argc, char** argv) {
    std::string shape = "sphere";
    std::string out_dir = "assets/targets";
    int res = 64;
    int size = 128;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        std::string value;
        if (arg == "--shape") {
            if (!take_value(argc, argv, i, "--shape", value)) return 2;
            shape = value;
        } else if (arg == "--out") {
            if (!take_value(argc, argv, i, "--out", out_dir)) return 2;
        } else if (arg == "--res") {
            if (!take_value(argc, argv, i, "--res", value)) return 2;
            if (!parse_int(value, res) || res <= 0 || res > 512) {
                std::fprintf(stderr, "错误: --res 取值非法（1..512）: %s\n", value.c_str());
                return 2;
            }
        } else if (arg == "--size") {
            if (!take_value(argc, argv, i, "--size", value)) return 2;
            if (!parse_int(value, size) || size <= 0 || size > shadow::io::kMaxDim) {
                std::fprintf(stderr, "错误: --size 取值非法（1..%d）: %s\n", shadow::io::kMaxDim,
                             value.c_str());
                return 2;
            }
        } else {
            std::fprintf(stderr, "错误: 未知参数 %s（试试 --help）\n", arg.c_str());
            return 2;
        }
    }

    if (shape != "sphere" && shape != "torus" && shape != "cross") {
        std::fprintf(stderr, "错误: 未知形体 %s（可用: sphere, torus, cross）\n", shape.c_str());
        return 2;
    }

    // ---- 生成占据状态（归一化坐标 [-1,1]）----
    const size_t total = static_cast<size_t>(res) * res * res;
    std::vector<uint8_t> occ(total, 0);
    const double c = (res - 1) * 0.5;
    for (int z = 0; z < res; ++z) {
        const double pz = (z - c) / c;
        for (int y = 0; y < res; ++y) {
            const double py = (y - c) / c;
            for (int x = 0; x < res; ++x) {
                const double px = (x - c) / c;
                bool inside = false;
                if (shape == "sphere") {
                    inside = px * px + py * py + pz * pz <= 0.62 * 0.62;
                } else if (shape == "torus") {
                    const double radial = std::sqrt(px * px + py * py) - 0.52;
                    inside = radial * radial + pz * pz <= 0.26 * 0.26;
                } else {  // cross
                    const double bar = 0.22;
                    const double reach = 0.72;
                    const int hits = (std::abs(px) <= bar && std::abs(py) <= reach &&
                                      std::abs(pz) <= reach) +
                                     (std::abs(py) <= bar && std::abs(px) <= reach &&
                                      std::abs(pz) <= reach) +
                                     (std::abs(pz) <= bar && std::abs(px) <= reach &&
                                      std::abs(py) <= reach);
                    inside = hits > 0;
                }
                if (inside) occ[(static_cast<size_t>(z) * res + y) * res + x] = 1;
            }
        }
    }

    // ---- 投影出三视图 ----
    const std::vector<shadow::ViewSpec> views = {{shadow::Axis::X, size, size},
                                                 {shadow::Axis::Y, size, size},
                                                 {shadow::Axis::Z, size, size}};
    shadow::Projector projector;
    std::string perr;
    if (!projector.build(res, res, res, views, &perr)) {
        std::fprintf(stderr, "投影表构建失败: %s\n", perr.c_str());
        return 1;
    }

    shadow::TargetSet targets(size, size, 1);
    for (size_t k = 0; k < 3; ++k) {
        shadow::Image view(size, size, 1, 0);
        for (size_t v = 0; v < total; ++v) {
            if (!occ[v]) continue;
            for (size_t i = projector.begin(k, v); i < projector.end(k, v); ++i) {
                view.bytes()[projector.pixels()[i]] = 255;
            }
        }
        targets.add(std::move(view));
    }

    // ---- 落盘 ----
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec && !fs::exists(out_dir)) {
        std::fprintf(stderr, "错误: 无法创建输出目录 %s\n", out_dir.c_str());
        return 1;
    }

    const std::string tgt_path = (fs::path(out_dir) / (shape + ".tgt")).string();
    const shadow::io::Result saved = shadow::io::save_tgt(tgt_path, targets);
    if (!saved.ok()) {
        std::fprintf(stderr, "保存目标图失败: %s\n", saved.message.c_str());
        return 1;
    }

    // 同时保存"真值"体素，便于后续与求解结果对照
    shadow::VoxelGrid grid(res, res, res, 1, 0);
    for (size_t v = 0; v < total; ++v) grid.bytes()[v] = occ[v] ? 255 : 0;
    const std::string truth_path = (fs::path(out_dir) / (shape + "_truth.vox")).string();
    const shadow::io::Result truth_saved = shadow::io::save_vox(truth_path, grid);
    if (!truth_saved.ok()) {
        std::fprintf(stderr, "保存真值体素失败: %s\n", truth_saved.message.c_str());
        return 1;
    }

    const std::string preview_path = (fs::path(out_dir) / (shape + "_preview.png")).string();
    const shadow::Image sheet = shadow::gen::make_contact_sheet(targets);
    if (!shadow::save_png(preview_path, sheet)) {
        std::fprintf(stderr, "保存预览失败: %s\n", preview_path.c_str());
        return 1;
    }

    size_t ones = 0;
    for (uint8_t v : occ) {
        if (v) ++ones;
    }
    std::printf("形体 %s：%d³，占据体素 %zu / %zu\n", shape.c_str(), res, ones, total);
    std::printf("已写出:\n  %s\n  %s\n  %s\n", tgt_path.c_str(), truth_path.c_str(),
                preview_path.c_str());
    std::printf("（这组目标由图投影而来，按定义可解，求解误差应接近 0）\n");
    return 0;
}

// 故意构造一组**不可满足**的目标图，用于 S4.4 冲突分析的自检。
//
// 为什么不可满足：
//   X 面要求"每个像素都有影子"，即雕塑必须覆盖全部 (y,z) —— 至少存在一个体素；
//   Y 面（地面）要求"每个像素都没有影子"，即对所有 (x,z) 都不能有体素。
//   任一 voxel 的位置必然同时落在某个 (y,z) 和某个 (x,z) 上，
//   所以"有一个体素" 与 "任何 (x,z) 都不能有体素" 直接矛盾。
int cmd_gen_unsat(int argc, char** argv) {
    int res = 32;
    int size = 64;
    std::string out_dir = "runs/unsat";
    std::string value;

    // 注意从 i = 1 开始：argv[0] 是子命令名 "gen-unsat" 本身
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!take_value(argc, argv, i, arg.c_str(), value)) return 2;
        if (arg == "--res") {
            if (!parse_int(value, res) || res < 8 || res > 256) {
                std::fprintf(stderr, "错误: --res 取值非法\n");
                return 2;
            }
        } else if (arg == "--size") {
            if (!parse_int(value, size) || size < 16 || size > 512) {
                std::fprintf(stderr, "错误: --size 取值非法\n");
                return 2;
            }
        } else if (arg == "--out") {
            out_dir = value;
        } else {
            std::fprintf(stderr, "错误: 未知参数 %s\n", arg.c_str());
            return 2;
        }
    }

    shadow::TargetSet targets;
    // X 面全白（处处要影子）；Y / Z 面全黑（处处不要影子）
    if (!targets.add(shadow::Image(size, size, 1, 255)) ||
        !targets.add(shadow::Image(size, size, 1, 0)) ||
        !targets.add(shadow::Image(size, size, 1, 0))) {
        std::fprintf(stderr, "错误: 构造目标图失败\n");
        return 1;
    }

    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec && !fs::exists(out_dir)) {
        std::fprintf(stderr, "错误: 无法创建输出目录 %s\n", out_dir.c_str());
        return 1;
    }

    const std::string tgt_path = (fs::path(out_dir) / "unsat.tgt").string();
    const shadow::io::Result saved = shadow::io::save_tgt(tgt_path, targets);
    if (!saved.ok()) {
        std::fprintf(stderr, "保存目标图失败: %s\n", saved.message.c_str());
        return 1;
    }

    std::printf("已写出不可满足的目标图: %s（%d³，%dx%d）\n", tgt_path.c_str(), res, size, size);
    std::printf("  X 面：全白（处处要影子）\n");
    std::printf("  Y 面 / Z 面：全黑（处处不要影子）\n");
    std::printf("这两条要求互相矛盾，所以冲突必然存在——正好用来验冲突分析。\n");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {    if (argc >= 2) {
        const std::string cmd = argv[1];
        if (cmd == "gen-targets") return cmd_gen_targets(argc - 1, argv + 1);
        if (cmd == "gen-solid") return cmd_gen_solid(argc - 1, argv + 1);
        if (cmd == "gen-unsat") return cmd_gen_unsat(argc - 1, argv + 1);
        if (cmd == "solve") return cmd_solve(argc - 1, argv + 1);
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
