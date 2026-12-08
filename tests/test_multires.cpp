// 多分辨率金字塔测试。
//
// 核心不变量：按比例复制上采样（每个粗体素裂成 2×2×2）必须**精确保持影子与能量**。
// 理由：沿投影方向的 2 个子体素是冗余的，横向的 4 个子体素正好铺满父体素覆盖的
// 那片像素，所以像素级的遮挡关系完全不变。这条不变量若能验证，就说明上采样实现
// 与投影实现是自洽的。
#include "core/random.h"
#include "core/target_gen.h"
#include "solver/multires.h"
#include "solver/projector.h"
#include "solver/solver.h"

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

std::vector<shadow::Axis> axes3() {
    return {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z};
}

shadow::TargetSet demo_targets(int size) {
    shadow::TargetSet targets;
    std::string err;
    shadow::gen::build_preset("demo", size, 7, "", targets, &err);
    return targets;
}

// ---------------------------------------------------------------- 上采样

void test_upsample_preserves_energy() {
    header("上采样不变量：复制式上采样后能量必须严格不变");

    const shadow::TargetSet targets = demo_targets(128);

    struct Case {
        int coarse;
        int fine;
    };
    const Case cases[] = {{8, 16}, {16, 32}, {32, 64}, {16, 64}};

    for (const Case& c : cases) {
        shadow::Solver coarse;
        shadow::Solver fine;
        CHECK(coarse.setup(c.coarse, c.coarse, c.coarse, axes3(), targets, nullptr));
        CHECK(fine.setup(c.fine, c.fine, c.fine, axes3(), targets, nullptr));

        shadow::Rng rng(12345u);
        int mismatches = 0;

        for (int trial = 0; trial < 12; ++trial) {
            // 随机占据状态（密度约 20%）
            std::vector<uint8_t> occ(coarse.voxel_count(), 0);
            for (auto& o : occ) o = (rng.below(100) < 20) ? 1 : 0;
            CHECK(coarse.set_occupancy(occ));

            shadow::Rng upsample_rng(999u + static_cast<uint64_t>(trial));
            bool ok = false;
            std::vector<uint8_t> up =
                shadow::upsample_occupancy(coarse.occupancy(), c.coarse, c.fine, false,
                                           upsample_rng, &ok);
            CHECK(ok);
            CHECK(fine.set_occupancy(up));

            if (fine.energy() != coarse.energy()) ++mismatches;
        }

        std::printf("        %2d³ -> %2d³: 12 次随机状态，能量不一致 %d 次\n", c.coarse, c.fine,
                    mismatches);
        CHECK_EQ(mismatches, 0);
    }
}

void test_upsample_basic_shape() {
    header("上采样基本性质：尺寸、整除校验、全零父代");

    // 粗分辨率全零 -> 细分辨率必须全零
    shadow::Rng rng(1u);
    std::vector<uint8_t> zeros(8 * 8 * 8, 0);
    bool ok = false;
    std::vector<uint8_t> up =
        shadow::upsample_occupancy(zeros, 8, 16, false, rng, &ok);
    CHECK(ok);
    CHECK_EQ(up.size(), static_cast<size_t>(16) * 16 * 16);
    size_t ones = 0;
    for (uint8_t v : up) {
        if (v) ++ones;
    }
    CHECK_EQ(ones, 0u);

    // 单个粗体素为 1 -> 恰好 8 个子体素为 1（2×2×2）
    std::vector<uint8_t> single(8 * 8 * 8, 0);
    single[0] = 1;
    up = shadow::upsample_occupancy(single, 8, 16, false, rng, &ok);
    CHECK(ok);
    ones = 0;
    for (uint8_t v : up) {
        if (v) ++ones;
    }
    CHECK_EQ(ones, 8u);

    // 非整数倍必须失败
    (void)shadow::upsample_occupancy(single, 8, 20, false, rng, &ok);
    CHECK(!ok);

    // 尺寸不匹配必须失败
    std::vector<uint8_t> wrong(10, 0);
    (void)shadow::upsample_occupancy(wrong, 8, 16, false, rng, &ok);
    CHECK(!ok);
}

void test_random_split_differs() {
    header("随机分裂：会改变占据数量（用于对照实验，默认不启用）");

    std::vector<uint8_t> single(8 * 8 * 8, 0);
    single[0] = 1;

    shadow::Rng rng_a(7u);
    shadow::Rng rng_b(7u);
    bool ok = false;
    const auto replicate = shadow::upsample_occupancy(single, 8, 16, false, rng_a, &ok);
    const auto split = shadow::upsample_occupancy(single, 8, 16, true, rng_b, &ok);
    CHECK(ok);

    size_t ones_rep = 0;
    size_t ones_split = 0;
    for (uint8_t v : replicate) {
        if (v) ++ones_rep;
    }
    for (uint8_t v : split) {
        if (v) ++ones_split;
    }
    std::printf("        复制: %zu 个，分裂: %zu 个（期望约 4 个）\n", ones_rep, ones_split);
    CHECK_EQ(ones_rep, 8u);
    CHECK(ones_split <= 8u);
}

// ---------------------------------------------------------------- 端到端

void test_multires_quality() {
    header("端到端：8→16→32→64 多分辨率求解（默认参数）");

    const shadow::TargetSet targets = demo_targets(128);

    shadow::MultiresOptions opt;
    opt.start_res = 8;
    opt.final_res = 64;
    opt.seed = 1;
    // 其余用默认值：random_split = true，预算 32 次重启 × 64 遍（最粗层）

    const shadow::MultiresOutcome outcome = shadow::solve_multires(axes3(), targets, opt);
    CHECK(outcome.ok);
    if (!outcome.ok) {
        std::printf("        错误: %s\n", outcome.error.c_str());
        return;
    }

    CHECK_EQ(outcome.levels.size(), static_cast<size_t>(4));
    for (const auto& level : outcome.levels) {
        std::printf("        %2d³: %lld → %lld（%.2f 秒）\n", level.res,
                    (long long)level.energy_before, (long long)level.energy_after, level.seconds);
    }

    // 随机分裂会丢掉部分子体素，所以能量会短暂升高再被优化压回去：
    // 这里只要求每层优化后不劣于进入本层时的能量。
    for (const auto& level : outcome.levels) {
        CHECK(level.energy_after <= level.energy_before);
    }

    const double pixels = 3.0 * 128 * 128;
    const double pct = 100.0 * static_cast<double>(outcome.solver.energy()) / pixels;
    std::printf("        最终误差 %.2f%%，总耗时 %.2f 秒\n", pct, outcome.seconds);
    CHECK(pct < 6.0);
}

void test_replicate_chain_energy() {
    header("复制式上采样的层级能量链：每层进入能量必须等于上一层优化后能量");

    const shadow::TargetSet targets = demo_targets(64);

    shadow::MultiresOptions opt;
    opt.start_res = 8;
    opt.final_res = 32;
    opt.seed = 3;
    opt.random_split = false;  // 纯复制，才会严格保持能量
    opt.base_restarts = 4;
    opt.base_sweeps = 8;

    const shadow::MultiresOutcome outcome = shadow::solve_multires(axes3(), targets, opt);
    CHECK(outcome.ok);
    if (!outcome.ok) return;

    for (size_t i = 1; i < outcome.levels.size(); ++i) {
        std::printf("        %2d³ 进入能量 %lld，上一层结束 %lld\n", outcome.levels[i].res,
                    (long long)outcome.levels[i].energy_before,
                    (long long)outcome.levels[i - 1].energy_after);
        CHECK_EQ(outcome.levels[i].energy_before, outcome.levels[i - 1].energy_after);
    }
}

void test_split_beats_replicate() {
    header("上采样方式对比：随机分裂必须优于按比例复制");

    const shadow::TargetSet targets = demo_targets(128);

    auto run = [&](bool split, int64_t& energy, double& seconds) {
        shadow::MultiresOptions opt;
        opt.start_res = 8;
        opt.final_res = 64;
        opt.seed = 1;
        opt.random_split = split;
        opt.base_restarts = 32;
        opt.base_sweeps = 64;
        const auto outcome = shadow::solve_multires(axes3(), targets, opt);
        if (!outcome.ok) return false;
        energy = outcome.solver.energy();
        seconds = outcome.seconds;
        return true;
    };

    int64_t e_split = 0;
    int64_t e_replicate = 0;
    double t_split = 0.0;
    double t_replicate = 0.0;
    CHECK(run(true, e_split, t_split));
    CHECK(run(false, e_replicate, t_replicate));

    std::printf("        随机分裂: %lld（%.2f 秒）  按比例复制: %lld（%.2f 秒）\n",
                (long long)e_split, t_split, (long long)e_replicate, t_replicate);

    // 复制式上采样会把粗层的局部最优原样复制上去，细层无法突破；
    // 这条断言把这个实测结论固化下来，防止以后有人把默认值改回复制。
    CHECK(e_split < e_replicate);
}

void test_multires_determinism() {
    header("确定性：同参数两次运行结果必须完全一致");

    const shadow::TargetSet targets = demo_targets(64);

    auto run_once = [&](std::vector<uint8_t>& occ, int64_t& energy) {
        shadow::MultiresOptions opt;
        opt.start_res = 8;
        opt.final_res = 32;
        opt.seed = 5;
        opt.base_restarts = 4;
        opt.base_sweeps = 16;
        const auto outcome = shadow::solve_multires(axes3(), targets, opt);
        if (!outcome.ok) return false;
        occ = outcome.solver.occupancy();
        energy = outcome.solver.energy();
        return true;
    };

    std::vector<uint8_t> a;
    std::vector<uint8_t> b;
    int64_t ea = 0;
    int64_t eb = 0;
    CHECK(run_once(a, ea));
    CHECK(run_once(b, eb));
    CHECK_EQ(ea, eb);
    CHECK(a == b);
}

void test_multires_errors() {
    header("错误分支");

    const shadow::TargetSet targets = demo_targets(64);

    shadow::MultiresOptions bad;
    bad.start_res = 10;  // 不能整除 64
    bad.final_res = 64;
    auto outcome = shadow::solve_multires(axes3(), targets, bad);
    CHECK(!outcome.ok);
    CHECK(!outcome.error.empty());

    bad.start_res = 128;  // 大于最终分辨率
    bad.final_res = 64;
    outcome = shadow::solve_multires(axes3(), targets, bad);
    CHECK(!outcome.ok);

    // 轴数与目标图数不一致
    shadow::MultiresOptions good;
    good.start_res = 8;
    good.final_res = 8;
    outcome = shadow::solve_multires({shadow::Axis::X}, targets, good);
    CHECK(!outcome.ok);
}

}  // namespace

int main() {
    test_upsample_basic_shape();
    test_upsample_preserves_energy();
    test_random_split_differs();
    test_multires_quality();
    test_replicate_chain_energy();
    test_split_beats_replicate();
    test_multires_determinism();
    test_multires_errors();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
