// 正则化测试：表面积项、度数惩罚、连通分量标记与剪枝。
//
// 最容易出错的是两个正则项的**增量计算**（尤其是度数惩罚要检查邻居的邻居），
// 所以核心测试是：每次随机翻转后，用暴力法从占据状态完整重算，与增量维护的
// 值逐项比对。
#include "core/random.h"
#include "core/target_gen.h"
#include "solver/components.h"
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

int n6_of(const std::vector<uint8_t>& occ, int nx, int ny, int nz, int x, int y, int z) {
    int n = 0;
    const int dx[6] = {-1, 1, 0, 0, 0, 0};
    const int dy[6] = {0, 0, -1, 1, 0, 0};
    const int dz[6] = {0, 0, 0, 0, -1, 1};
    for (int i = 0; i < 6; ++i) {
        const int cx = x + dx[i];
        const int cy = y + dy[i];
        const int cz = z + dz[i];
        if (cx < 0 || cy < 0 || cz < 0 || cx >= nx || cy >= ny || cz >= nz) continue;
        const size_t idx =
            (static_cast<size_t>(cz) * ny + static_cast<size_t>(cy)) * nx + static_cast<size_t>(cx);
        if (occ[idx]) ++n;
    }
    return n;
}

int64_t brute_surface(const std::vector<uint8_t>& occ, int nx, int ny, int nz) {
    int64_t total = 0;
    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const size_t idx =
                    (static_cast<size_t>(z) * ny + static_cast<size_t>(y)) * nx + x;
                if (!occ[idx]) continue;
                total += 6 - n6_of(occ, nx, ny, nz, x, y, z);
            }
        }
    }
    return total;
}

int64_t brute_degree(const std::vector<uint8_t>& occ, int nx, int ny, int nz, int threshold) {
    int64_t total = 0;
    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const size_t idx =
                    (static_cast<size_t>(z) * ny + static_cast<size_t>(y)) * nx + x;
                if (!occ[idx]) continue;
                const int n6 = n6_of(occ, nx, ny, nz, x, y, z);
                if (n6 < threshold) total += threshold - n6;
            }
        }
    }
    return total;
}

// ---------------------------------------------------------------- 增量对拍

void test_incremental_regularizers() {
    header("增量对拍：表面积与度数惩罚每次翻转后都必须与暴力重算一致");

    shadow::TargetSet targets;
    std::string err;
    CHECK(shadow::gen::build_preset("demo", 64, 7, "", targets, &err));

    shadow::Solver solver;
    CHECK(solver.setup(24, 24, 24, axes3(), targets, nullptr));
    solver.set_surface_weight(3);
    solver.set_degree_weight(5, 2);

    shadow::Rng rng(2024u);
    int surface_bad = 0;
    int degree_bad = 0;
    int energy_bad = 0;

    const int nx = solver.nx();
    const int ny = solver.ny();
    const int nz = solver.nz();

    for (int i = 0; i < 600; ++i) {
        // 集中在小子集，保证有大量"移除"
        const size_t v = rng.below(200);
        solver.flip(v);

        const std::vector<uint8_t> occ = solver.occupancy();
        const int64_t s = brute_surface(occ, nx, ny, nz);
        const int64_t d = brute_degree(occ, nx, ny, nz, 2);
        if (solver.surface_energy() != s) ++surface_bad;
        if (solver.degree_penalty() != d) ++degree_bad;
        if (solver.energy() != solver.data_energy() + 3 * s + 5 * d) ++energy_bad;
    }

    std::printf("        表面积不一致 %d 次，度数不一致 %d 次，能量组合不一致 %d 次\n",
                surface_bad, degree_bad, energy_bad);
    CHECK_EQ(surface_bad, 0);
    CHECK_EQ(degree_bad, 0);
    CHECK_EQ(energy_bad, 0);
}

void test_recompute_consistency() {
    header("重算一致性：recompute_energy 后各分量仍自洽");

    shadow::TargetSet targets;
    CHECK(shadow::gen::build_preset("demo", 64, 7, "", targets, nullptr));

    shadow::Solver solver;
    CHECK(solver.setup(16, 16, 16, axes3(), targets, nullptr));
    solver.set_surface_weight(2);
    solver.set_degree_weight(4, 2);

    shadow::Rng rng(99u);
    for (int i = 0; i < 300; ++i) solver.flip(rng.below(400));

    const int64_t data_before = solver.data_energy();
    const int64_t surface_before = solver.surface_energy();
    const int64_t degree_before = solver.degree_penalty();

    const int64_t total = solver.recompute_energy();
    CHECK_EQ(solver.data_energy(), data_before);
    CHECK_EQ(solver.surface_energy(), surface_before);
    CHECK_EQ(solver.degree_penalty(), degree_before);
    CHECK_EQ(total, solver.energy());
}

// ---------------------------------------------------------------- 权重语义

void test_weight_semantics() {
    header("权重语义：权重为 0 时总能量必须等于数据项");

    shadow::TargetSet targets;
    CHECK(shadow::gen::build_preset("demo", 64, 7, "", targets, nullptr));

    shadow::Solver solver;
    CHECK(solver.setup(16, 16, 16, axes3(), targets, nullptr));

    shadow::Rng rng(5u);
    for (int i = 0; i < 100; ++i) solver.flip(rng.below(500));

    CHECK_EQ(solver.energy(), solver.data_energy());

    // 表面上确实有东西可罚（说明后面的权重测试不是空转）
    CHECK(solver.surface_energy() > 0);

    solver.set_surface_weight(1);
    CHECK_EQ(solver.energy(), solver.data_energy() + solver.surface_energy());

    solver.set_degree_weight(1, 2);
    CHECK_EQ(solver.energy(),
             solver.data_energy() + solver.surface_energy() + solver.degree_penalty());

    // 关掉权重必须立刻回到数据项
    solver.set_surface_weight(0);
    solver.set_degree_weight(0, 2);
    CHECK_EQ(solver.energy(), solver.data_energy());
}

void test_set_degree_weight_recomputes() {
    header("改阈值后度数惩罚必须按新阈值重算");

    shadow::TargetSet targets;
    CHECK(shadow::gen::build_preset("demo", 64, 7, "", targets, nullptr));

    shadow::Solver solver;
    CHECK(solver.setup(16, 16, 16, axes3(), targets, nullptr));

    shadow::Rng rng(17u);
    for (int i = 0; i < 200; ++i) solver.flip(rng.below(300));

    const std::vector<uint8_t> occ = solver.occupancy();
    solver.set_degree_weight(0, 3);  // 权重 0 但要求重算
    CHECK_EQ(solver.degree_penalty(), brute_degree(occ, 16, 16, 16, 3));

    solver.set_degree_weight(0, 2);
    CHECK_EQ(solver.degree_penalty(), brute_degree(occ, 16, 16, 16, 2));
}

// ---------------------------------------------------------------- 连通分量

void test_component_labeling() {
    header("连通分量标记：手算用例");

    const int n = 5;
    // 空网格
    {
        std::vector<uint8_t> occ(n * n * n, 0);
        const auto cs = shadow::label_components(occ, n, n, n);
        CHECK_EQ(cs.count, 0u);
    }

    // 单个体素
    {
        std::vector<uint8_t> occ(n * n * n, 0);
        occ[0] = 1;
        const auto cs = shadow::label_components(occ, n, n, n);
        CHECK_EQ(cs.count, 1u);
        CHECK_EQ(cs.sizes[0], 1u);
    }

    // 两个分离的体素
    {
        std::vector<uint8_t> occ(n * n * n, 0);
        occ[0] = 1;
        occ[n * n * n - 1] = 1;
        const auto cs = shadow::label_components(occ, n, n, n);
        CHECK_EQ(cs.count, 2u);
    }

    // 面对相邻 -> 连通
    {
        std::vector<uint8_t> occ(n * n * n, 0);
        occ[0] = 1;
        occ[1] = 1;
        const auto cs = shadow::label_components(occ, n, n, n);
        CHECK_EQ(cs.count, 1u);
        CHECK_EQ(cs.sizes[0], 2u);
    }

    // 对角相邻：26 邻域下算连通（这是刻意选择的语义）
    {
        std::vector<uint8_t> occ(n * n * n, 0);
        const size_t a = 0;
        const size_t b = (static_cast<size_t>(1) * n + 1) * n + 1;  // (1,1,1)
        occ[a] = 1;
        occ[b] = 1;
        const auto cs = shadow::label_components(occ, n, n, n);
        CHECK_EQ(cs.count, 1u);
    }
}

void test_prune() {
    header("剪枝：保留最大的 N 个分量 / 丢弃过小分量");

    const int n = 6;
    std::vector<uint8_t> occ(n * n * n, 0);

    // 造三个分离的块：大小 4、2、1（彼此间隔至少一格）
    auto set = [&](int x, int y, int z) {
        occ[(static_cast<size_t>(z) * n + y) * n + x] = 1;
    };
    set(0, 0, 0); set(1, 0, 0); set(0, 1, 0); set(0, 0, 1);  // 4 个，连通
    set(4, 4, 4); set(5, 4, 4);                              // 2 个
    set(3, 0, 5);                                            // 1 个

    const auto cs = shadow::label_components(occ, n, n, n);
    CHECK_EQ(cs.count, 3u);

    size_t removed_c = 0;
    size_t removed_v = 0;

    // 只保留最大的 1 个
    auto p1 = shadow::prune_components(occ, n, n, n, 1, 0, &removed_c, &removed_v);
    CHECK_EQ(removed_c, 2u);
    CHECK_EQ(removed_v, 3u);  // 2 + 1
    size_t ones = 0;
    for (uint8_t b : p1) {
        if (b) ++ones;
    }
    CHECK_EQ(ones, 4u);

    // 丢弃小于 3 的分量 -> 只剩 4 个那块
    auto p2 = shadow::prune_components(occ, n, n, n, 0, 3, &removed_c, &removed_v);
    CHECK_EQ(removed_c, 2u);
    CHECK_EQ(removed_v, 3u);

    // 不设限制 -> 原样返回
    auto p3 = shadow::prune_components(occ, n, n, n, 0, 0, &removed_c, &removed_v);
    CHECK_EQ(removed_c, 0u);
    CHECK_EQ(removed_v, 0u);
    CHECK(p3 == occ);

    // 剪枝后连通分量数必须真的减少
    const auto cs1 = shadow::label_components(p1, n, n, n);
    CHECK_EQ(cs1.count, 1u);
}

}  // namespace

int main() {
    test_component_labeling();
    test_prune();
    test_incremental_regularizers();
    test_recompute_consistency();
    test_weight_semantics();
    test_set_degree_weight_recomputes();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
