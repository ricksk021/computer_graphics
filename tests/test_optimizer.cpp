// 优化器测试。
//
// 关键思路：在"体素网格 × 像素目标图"这种离散化下，误差存在一个**不可消除的下界**。
// 一个体素投影成一个 bs×bs 的像素块，块内要么全亮要么全暗，所以块内目标图若
// 半明半暗，必然有一半像素要错。每个块独立取最优，其和就是该视图的理论下界；
// 多视图求和仍是联合问题的合法下界（因为每个视图各自的误差不可能低于它自己的下界）。
//
// 因此测试不是"误差是否接近 0"，而是：
//   1. 求解结果不得低于下界（否则说明记账错了）；
//   2. 单视图时必须**恰好达到**下界（单视图各块独立，可精确求解）；
//   3. 由已知体素集投影出来的目标（按定义可解）必须解回接近 0。
#include "core/image.h"
#include "core/random.h"
#include "core/target_gen.h"
#include "solver/optimizer.h"
#include "solver/projector.h"
#include "solver/solver.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (cond) {                                                          \
            ++g_pass;                                                        \
        } else {                                                             \
            ++g_fail;                                                        \
            std::printf("  [FAIL] %s:%d  %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                    \
    } while (0)

#define CHECK_EQ(a, b)                                                                       \
    do {                                                                                     \
        const long long _a = static_cast<long long>(a);                                      \
        const long long _b = static_cast<long long>(b);                                      \
        if (_a == _b) {                                                                      \
            ++g_pass;                                                                        \
        } else {                                                                             \
            ++g_fail;                                                                        \
            std::printf("  [FAIL] %s:%d  %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, #a, \
                        #b, _a, _b);                                                         \
        }                                                                                    \
    } while (0)

void header(const char* title) { std::printf("\n[测试] %s\n", title); }

std::vector<shadow::ViewSpec> views3(int img) {
    return {{shadow::Axis::X, img, img},
            {shadow::Axis::Y, img, img},
            {shadow::Axis::Z, img, img}};
}

// 单视图理论下界：逐块取 min(块内目标为1的像素数, 块内为0的像素数)
int64_t single_view_lower_bound(const shadow::Image& target, int n, int img) {
    if (img % n != 0) return 0;  // 只支持整除，调用方保证
    const int bs = img / n;
    const int cellsz = bs * bs;
    int64_t total = 0;
    for (int by = 0; by < n; ++by) {
        for (int bx = 0; bx < n; ++bx) {
            int ones = 0;
            for (int y = 0; y < bs; ++y) {
                for (int x = 0; x < bs; ++x) {
                    if (target.get(bx * bs + x, by * bs + y) != 0) ++ones;
                }
            }
            total += std::min(ones, cellsz - ones);
        }
    }
    return total;
}

int64_t joint_lower_bound(const shadow::TargetSet& targets, int n) {
    int64_t total = 0;
    for (size_t k = 0; k < targets.count(); ++k) {
        total += single_view_lower_bound(targets.view(k), n, targets.width());
    }
    return total;
}

// 随机造占据状态，投影出三张影子图，构成"按定义可解"的目标集
shadow::TargetSet make_self_consistent(int n, int img, uint32_t seed, int fill_percent) {
    shadow::Projector proj;
    proj.build(n, n, n, views3(img), nullptr);

    shadow::Rng rng(seed);
    std::vector<uint8_t> occ(proj.voxel_count(), 0);
    for (auto& o : occ) o = (rng.below(100) < static_cast<size_t>(fill_percent)) ? 1 : 0;

    shadow::TargetSet set(img, img, 1);
    for (size_t k = 0; k < 3; ++k) {
        shadow::Image view(img, img, 1, 0);
        for (size_t v = 0; v < occ.size(); ++v) {
            if (!occ[v]) continue;
            for (size_t i = proj.begin(k, v); i < proj.end(k, v); ++i) {
                view.bytes()[proj.pixels()[i]] = 255;
            }
        }
        set.add(std::move(view));
    }
    return set;
}

// ---------------------------------------------------------------- 单视图

void test_single_view_aligned_exact() {
    header("单视图 + 块对齐目标：必须做到零误差");

    // 16³ 网格配 64² 图像 -> 每块 4×4 像素；把矩形边界对齐到 4 的倍数，
    // 此时存在"完全正确"的解，误差必须严格为 0。
    shadow::TargetSet targets(64, 64, 1);
    shadow::Image img(64, 64, 1, 0);
    for (int y = 16; y < 48; ++y) {
        for (int x = 16; x < 48; ++x) img.set(x, y, 255);
    }
    targets.add(std::move(img));

    shadow::Solver solver;
    CHECK(solver.setup(16, 16, 16, {shadow::Axis::Z}, targets, nullptr));

    shadow::OptimizeOptions opt;
    opt.max_sweeps_per_restart = 32;
    opt.max_restarts = 4;
    opt.seed = 3;

    shadow::Optimizer optimizer(solver);
    const auto result = optimizer.run(opt);

    std::printf("        能量 %lld（初始 %lld），理论下界 0\n", (long long)result.best_energy,
                (long long)result.initial_energy);
    CHECK_EQ(result.best_energy, 0);
}

void test_single_view_reaches_bound() {
    header("单视图 + 圆形目标：必须恰好达到理论下界（不是 0，因为边界块不可精确表示）");

    shadow::TargetSet targets(128, 128, 1);
    targets.add(shadow::gen::circle(128, 128));

    const int64_t bound = single_view_lower_bound(targets.view(0), 16, 128);
    std::printf("        理论下界 = %lld / 16384\n", (long long)bound);
    CHECK(bound > 0);  // 圆形边界块必然产生误差

    shadow::Solver solver;
    CHECK(solver.setup(16, 16, 16, {shadow::Axis::Z}, targets, nullptr));

    shadow::OptimizeOptions opt;
    opt.max_sweeps_per_restart = 64;
    opt.max_restarts = 8;
    opt.seed = 3;

    shadow::Optimizer optimizer(solver);
    const auto result = optimizer.run(opt);

    std::printf("        求解结果 = %lld\n", (long long)result.best_energy);
    CHECK(result.best_energy >= bound);   // 不可能低于下界
    CHECK_EQ(result.best_energy, bound);  // 单视图各块独立，必须能达到
}

// ---------------------------------------------------------------- 可解性

void test_solvable_instance() {
    header("可解性自洽：由已知体素集投影出的目标，必须能解回接近 0 误差");

    struct Case {
        int n;
        int img;
        int fill;
        uint32_t seed;
    };
    const Case cases[] = {
        {16, 64, 20, 11u}, {16, 64, 40, 12u}, {24, 96, 25, 13u}, {32, 128, 30, 14u},
    };

    for (const Case& c : cases) {
        const shadow::TargetSet targets = make_self_consistent(c.n, c.img, c.seed, c.fill);

        shadow::Solver solver;
        std::string err;
        if (!solver.setup(c.n, c.n, c.n,
                          {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z}, targets, &err)) {
            std::printf("        构建失败: %s\n", err.c_str());
            CHECK(false);
            continue;
        }

        shadow::OptimizeOptions opt;
        opt.max_sweeps_per_restart = 120;
        opt.max_restarts = 24;
        opt.seed = c.seed;

        shadow::Optimizer optimizer(solver);
        const auto result = optimizer.run(opt);

        const double total = static_cast<double>(c.img) * c.img * 3.0;
        const double pct = 100.0 * static_cast<double>(result.best_energy) / total;
        std::printf("        n=%2d img=%3d fill=%2d%% -> 误差 %.3f%%（%lld/%d 像素），扫描 %d 遍\n",
                    c.n, c.img, c.fill, pct, (long long)result.best_energy,
                    static_cast<int>(total), result.sweeps);

        CHECK(pct < 2.0);
    }
}

// ---------------------------------------------------------------- 下界对照

void test_demo_against_bound() {
    header("实际目标图 vs 理论下界：检验粗分辨率下误差是否已接近不可消除的部分");

    shadow::TargetSet targets;
    std::string gen_err;
    CHECK(shadow::gen::build_preset("demo", 128, 7, "", targets, &gen_err));

    for (int n : {16, 32, 64}) {
        shadow::Solver solver;
        if (!solver.setup(n, n, n, {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z}, targets,
                          nullptr)) {
            CHECK(false);
            continue;
        }

        shadow::OptimizeOptions opt;
        opt.max_sweeps_per_restart = 64;
        opt.max_restarts = 8;
        opt.seed = 1;

        shadow::Optimizer optimizer(solver);
        const auto result = optimizer.run(opt);

        const int64_t bound = joint_lower_bound(targets, n);
        const double total = 3.0 * 128 * 128;
        std::printf(
            "        n=%2d: 误差 %6.2f%%，下界 %6.2f%%，差距 %5.2f 个百分点\n", n,
            100.0 * static_cast<double>(result.best_energy) / total,
            100.0 * static_cast<double>(bound) / total,
            100.0 * static_cast<double>(result.best_energy - bound) / total);

        CHECK(result.best_energy >= bound);
    }
}

// ---------------------------------------------------------------- 单调性

void test_sweep_monotone() {
    header("单调性：单次重启内，能量随 sweep 单调不增");

    shadow::TargetSet targets;
    std::string gen_err;
    CHECK(shadow::gen::build_preset("demo", 64, 5, "", targets, &gen_err));

    shadow::Solver solver;
    CHECK(solver.setup(16, 16, 16,
                       {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z}, targets, nullptr));

    shadow::OptimizeOptions opt;
    opt.max_sweeps_per_restart = 64;
    opt.max_restarts = 1;  // 只看单次重启，排除扰动造成的上升
    opt.seed = 7;

    shadow::Optimizer optimizer(solver);
    const auto result = optimizer.run(opt);

    int violations = 0;
    int64_t prev = result.initial_energy;
    for (const auto& sample : result.curve) {
        if (sample.energy > prev) ++violations;
        prev = sample.energy;
    }
    CHECK_EQ(violations, 0);
    CHECK(!result.curve.empty());
    CHECK_EQ(result.best_energy, prev);
}

// ---------------------------------------------------------------- 确定性

void test_determinism() {
    header("确定性：同 seed 两次运行结果必须完全一致");

    shadow::TargetSet targets;
    CHECK(shadow::gen::build_preset("mixed", 64, 5, "", targets, nullptr));

    auto solve_once = [&](uint32_t seed, std::vector<uint8_t>& occ, int64_t& energy) {
        shadow::Solver solver;
        if (!solver.setup(16, 16, 16,
                          {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z}, targets, nullptr)) {
            return false;
        }
        shadow::OptimizeOptions opt;
        opt.max_sweeps_per_restart = 32;
        opt.max_restarts = 6;
        opt.seed = seed;
        shadow::Optimizer optimizer(solver);
        const auto result = optimizer.run(opt);
        occ = solver.occupancy();
        energy = result.best_energy;
        return true;
    };

    std::vector<uint8_t> a;
    std::vector<uint8_t> b;
    int64_t ea = 0;
    int64_t eb = 0;
    CHECK(solve_once(42u, a, ea));
    CHECK(solve_once(42u, b, eb));
    CHECK_EQ(ea, eb);
    CHECK(a == b);

    std::vector<uint8_t> c;
    int64_t ec = 0;
    CHECK(solve_once(43u, c, ec));
    std::printf("        seed 42 -> %lld，seed 43 -> %lld%s\n", (long long)ea, (long long)ec,
                ec == ea ? "" : "（不同，符合预期）");
}

// ---------------------------------------------------------------- 收敛与记账

void test_converges_and_bookkeeping() {
    header("收敛性：小规模问题应扫到 0 翻转；最优解必须保留");

    shadow::TargetSet targets;
    CHECK(shadow::gen::build_preset("demo", 32, 5, "", targets, nullptr));

    shadow::Solver solver;
    CHECK(solver.setup(8, 8, 8,
                       {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z}, targets, nullptr));

    shadow::OptimizeOptions opt;
    opt.max_sweeps_per_restart = 64;
    opt.max_restarts = 8;
    opt.seed = 1;

    shadow::Optimizer optimizer(solver);
    const auto result = optimizer.run(opt);

    CHECK(result.reached_local_optimum);
    CHECK(result.best_energy <= result.initial_energy);
    CHECK_EQ(solver.energy(), result.best_energy);
    CHECK_EQ(result.restarts_executed, 8);
}

void test_invalid_solver() {
    header("错误分支：未初始化的求解器不应崩溃");
    shadow::Solver solver;
    shadow::Optimizer optimizer(solver);
    const auto result = optimizer.run(shadow::OptimizeOptions{});
    CHECK_EQ(result.best_energy, 0);
    CHECK_EQ(result.sweeps, 0);
    CHECK(result.curve.empty());
}

}  // namespace

int main() {
    test_single_view_aligned_exact();
    test_single_view_reaches_bound();
    test_solvable_instance();
    test_demo_against_bound();
    test_sweep_monotone();
    test_determinism();
    test_converges_and_bookkeeping();
    test_invalid_solver();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
