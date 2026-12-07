// 求解器核心（覆盖计数 + 能量 + 增量更新）单元测试。
//
// 这是全项目最关键的一步。验证策略分四层：
//   1. 不变量：全空/全满状态下能量有闭式答案，直接对死；
//   2. 增量对拍：每翻转一次，就用 recompute_energy() 从占据状态完整重算
//      覆盖计数与能量，与增量维护的值逐项比对（1000 次）；
//   3. delta 自洽：delta_flip() 的预测值必须等于翻转前后能量之差；
//   4. 几何独立验证：用 project_rect 直接投影（不走 CSR 表）重建影子，
//      与求解器内部的覆盖计数比对。
#include "core/target_gen.h"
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

// splitmix64：低位混合良好，不会像 LCG 取 2 的幂模那样退化成"无重复置换"。
// 早先版本用了 LCG，结果 1000 次抽样恰好没有一个重复体素，导致"删除体素"的
// 代码路径从未被测试覆盖（变异测试把这个问题暴露了出来）。
struct Rng {
    uint64_t state;
    explicit Rng(uint64_t seed) : state(seed) {}
    uint64_t next() {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
};

std::vector<shadow::Axis> axes3() {
    return {shadow::Axis::X, shadow::Axis::Y, shadow::Axis::Z};
}

// 用生成器造一组目标图（圆/方/环），尺寸 size×size
bool make_targets(int size, shadow::TargetSet& out) {
    std::string err;
    return shadow::gen::build_preset("demo", size, 7, "", out, &err);
}

size_t count_target_ones(const shadow::TargetSet& set) {
    size_t n = 0;
    for (const auto& img : set.views()) {
        for (uint8_t b : img.bytes()) {
            if (b) ++n;
        }
    }
    return n;
}

size_t count_target_zeros(const shadow::TargetSet& set) {
    size_t total = 0;
    for (const auto& img : set.views()) total += img.bytes().size();
    return total - count_target_ones(set);
}

// 几何独立验证：用 project_rect 直接投影重建影子（完全不走 CSR 表）
std::vector<uint8_t> geometric_shadow(const shadow::Solver& solver, size_t k) {
    const shadow::Projector& proj = solver.projector();
    const shadow::ViewSpec& spec = proj.view(k);
    const int nx = proj.nx();
    const int ny = proj.ny();

    std::vector<int> count(static_cast<size_t>(spec.width) * spec.height, 0);
    for (size_t v = 0; v < solver.voxel_count(); ++v) {
        if (!solver.occupied(v)) continue;
        const int x = static_cast<int>(v % static_cast<size_t>(nx));
        const int y = static_cast<int>((v / static_cast<size_t>(nx)) % static_cast<size_t>(ny));
        const int z = static_cast<int>(v / (static_cast<size_t>(nx) * static_cast<size_t>(ny)));

        int u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        proj.project_rect(k, x, y, z, u0, v0, u1, v1);
        for (int b = v0; b <= v1; ++b) {
            for (int a = u0; a <= u1; ++a) {
                ++count[static_cast<size_t>(b) * spec.width + a];
            }
        }
    }

    std::vector<uint8_t> out(count.size(), 0);
    for (size_t i = 0; i < count.size(); ++i) out[i] = count[i] > 0 ? 1 : 0;
    return out;
}

// 比较内部覆盖计数与外部重算结果
bool coverage_matches_geometry(const shadow::Solver& solver, size_t k) {
    const auto expect = geometric_shadow(solver, k);
    for (size_t p = 0; p < expect.size(); ++p) {
        if (solver.shadow(k, p) != (expect[p] != 0)) return false;
    }
    return true;
}

// ---------------------------------------------------------------- 构建

void test_setup() {
    header("构建：32³ 网格 + 三张 64² 目标图");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));
    CHECK_EQ(targets.count(), 3u);

    shadow::Solver solver;
    std::string err;
    CHECK(solver.setup(32, 32, 32, axes3(), targets, &err));
    if (!err.empty()) std::printf("        错误: %s\n", err.c_str());

    CHECK(solver.valid());
    CHECK_EQ(solver.nx(), 32);
    CHECK_EQ(solver.voxel_count(), 32u * 32u * 32u);
    CHECK_EQ(solver.view_count(), 3u);
    CHECK_EQ(solver.image_width(), 64);
    CHECK_EQ(solver.occupied_count(), 0u);
}

// ---------------------------------------------------------------- 不变量

void test_reset_invariants() {
    header("不变量：全空/全满状态下的闭式能量");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));
    const size_t ones = count_target_ones(targets);
    const size_t zeros = count_target_zeros(targets);

    shadow::Solver solver;
    CHECK(solver.setup(32, 32, 32, axes3(), targets, nullptr));

    // 全空：没有任何影子，能量 = 目标中为 1 的像素数
    solver.reset(0);
    CHECK_EQ(solver.energy(), static_cast<long long>(ones));
    CHECK_EQ(solver.occupied_count(), 0u);
    CHECK_EQ(solver.recompute_energy(), static_cast<long long>(ones));

    // 全满：处处有影子，能量 = 目标中为 0 的像素数
    solver.reset(255);  // 非 0/1 的值应被规整为 1
    CHECK_EQ(solver.energy(), static_cast<long long>(zeros));
    CHECK_EQ(solver.occupied_count(), 32u * 32u * 32u);

    // 全满时每个像素的覆盖计数应等于沿投影轴的体素层数
    for (size_t k = 0; k < 3; ++k) {
        const shadow::ViewSpec& spec = solver.projector().view(k);
        for (size_t p = 0; p < static_cast<size_t>(spec.width) * spec.height; ++p) {
            if (solver.coverage(k, p) != 32) {
                std::printf("        view=%zu p=%zu coverage=%d\n", k, p, solver.coverage(k, p));
                CHECK(false);
                break;
            }
        }
    }
    CHECK_EQ(solver.recompute_energy(), static_cast<long long>(zeros));

    // 能量守恒：ones + zeros == 总像素数
    CHECK_EQ(ones + zeros, 3u * 64u * 64u);
}

// ---------------------------------------------------------------- 核心：增量对拍

void test_incremental_vs_bruteforce() {
    header("核心：1000 次随机翻转，增量状态 vs 强制重建状态");

    const int N = 32;
    const int IMG = 64;

    shadow::TargetSet targets;
    CHECK(make_targets(IMG, targets));

    // 两个实例：inc 只走增量、永不重建；ref 每轮强制从占据状态完整重算。
    // 如果 inc 的增量维护有任何漂移，两者会立刻分叉。
    shadow::Solver inc;
    shadow::Solver ref;
    CHECK(inc.setup(N, N, N, axes3(), targets, nullptr));
    CHECK(ref.setup(N, N, N, axes3(), targets, nullptr));

    Rng rng(20251207u);
    int energy_mismatch = 0;
    int delta_mismatch = 0;
    int coverage_mismatch = 0;
    int occupancy_mismatch = 0;
    int additions = 0;
    int removals = 0;
    bool reported = false;

    const size_t V = inc.voxel_count();
    const size_t P = static_cast<size_t>(inc.image_width()) * inc.image_height();

    for (int iter = 0; iter < 1000; ++iter) {
        // 大部分翻转集中在 128 个体素的小子集里反复开关，保证"移除"分支被
        // 大量覆盖；小部分撒在全局，兼顾位置多样性。
        // （早先版本全程均匀抽样，1000 次里只撞车 15 次，等于几乎没测到删除。）
        const size_t v = (iter % 4 == 0) ? rng.below(V) : rng.below(128);
        if (inc.occupied(v)) {
            ++removals;
        } else {
            ++additions;
        }

        // --- 差分预测与实际变化 ---
        const int64_t before = inc.energy();
        const int64_t predicted = inc.delta_flip(v);
        inc.flip(v);
        ref.flip(v);
        const int64_t after = inc.energy();
        if (predicted != after - before) ++delta_mismatch;

        // --- 让 ref 彻底重建，再与 inc 的状态对比 ---
        ref.recompute_energy();

        if (inc.energy() != ref.energy()) {
            if (!reported) {
                reported = true;
                std::printf("        能量分叉: iter=%d inc=%lld ref=%lld\n", iter,
                            (long long)inc.energy(), (long long)ref.energy());
            }
            ++energy_mismatch;
        }
        if (inc.occupied_count() != ref.occupied_count()) ++occupancy_mismatch;

        for (size_t k = 0; k < 3; ++k) {
            bool same = true;
            for (size_t p = 0; p < P; ++p) {
                if (inc.shadow(k, p) != ref.shadow(k, p)) {
                    same = false;
                    break;
                }
            }
            if (!same) ++coverage_mismatch;
        }

        // --- 每 100 轮做一次完全独立的几何校验（不走 CSR 表）---
        if (iter % 100 == 99) {
            for (size_t k = 0; k < 3; ++k) {
                CHECK(coverage_matches_geometry(inc, k));
            }
        }
    }

    CHECK_EQ(delta_mismatch, 0);
    CHECK_EQ(energy_mismatch, 0);
    CHECK_EQ(occupancy_mismatch, 0);
    CHECK_EQ(coverage_mismatch, 0);

    // 关键：必须真的发生过足够多的"移除"，否则测不到 c 递减的那条路径
    std::printf("        新增 %d 次，移除 %d 次\n", additions, removals);
    CHECK(additions > 200);
    CHECK(removals > 200);

    std::printf("        最终能量 = %lld，占据体素 = %zu\n", (long long)inc.energy(),
                inc.occupied_count());
}

void test_delta_without_mutation() {
    header("delta_set 必须是只读的（不改变能量与占据状态）");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));

    shadow::Solver solver;
    CHECK(solver.setup(32, 32, 32, axes3(), targets, nullptr));

    Rng rng(424242u);
    int mutated = 0;
    for (int i = 0; i < 200; ++i) {
        const size_t v = rng.below(solver.voxel_count());
        const int64_t e0 = solver.energy();
        const size_t o0 = solver.occupied_count();
        const bool s0 = solver.occupied(v);

        (void)solver.delta_set(v, 1);
        (void)solver.delta_set(v, 0);
        (void)solver.delta_flip(v);

        if (solver.energy() != e0 || solver.occupied_count() != o0 || solver.occupied(v) != s0) {
            ++mutated;
        }
    }
    CHECK_EQ(mutated, 0);

    // 设为当前值必须是空操作
    const size_t v = 12345;
    const uint8_t cur = solver.occupied(v) ? 1 : 0;
    const int64_t e0 = solver.energy();
    CHECK_EQ(solver.delta_set(v, cur), 0);
    solver.set(v, cur);
    CHECK_EQ(solver.energy(), e0);
}

void test_set_matches_delta() {
    header("set() 的实际效果必须与 delta_set() 的预测一致（两种值都测）");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));

    shadow::Solver solver;
    CHECK(solver.setup(24, 24, 24, axes3(), targets, nullptr));

    Rng rng(777u);
    int mismatch = 0;
    for (int i = 0; i < 300; ++i) {
        const size_t v = rng.below(solver.voxel_count());
        const uint8_t want = static_cast<uint8_t>(rng.next() & 1u);

        const int64_t e0 = solver.energy();
        const int64_t predicted = solver.delta_set(v, want);
        solver.set(v, want);
        if (solver.energy() - e0 != predicted) ++mismatch;
    }
    CHECK_EQ(mismatch, 0);
}

// ---------------------------------------------------------------- 可逆性

void test_roundtrip_invariant() {
    header("可逆性：加入体素再移除，必须逐像素完全回到原状态");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));

    shadow::Solver solver;
    CHECK(solver.setup(32, 32, 32, axes3(), targets, nullptr));

    const size_t P = static_cast<size_t>(solver.image_width()) * solver.image_height();
    std::vector<int32_t> snapshot(3 * P, 0);

    auto take_snapshot = [&]() {
        for (size_t k = 0; k < 3; ++k) {
            for (size_t p = 0; p < P; ++p) snapshot[k * P + p] = solver.coverage(k, p);
        }
    };
    auto matches_snapshot = [&]() {
        for (size_t k = 0; k < 3; ++k) {
            for (size_t p = 0; p < P; ++p) {
                if (solver.coverage(k, p) != snapshot[k * P + p]) return false;
            }
        }
        return true;
    };

    Rng rng(13579u);
    int energy_bad = 0;
    int coverage_bad = 0;
    int occupied_bad = 0;

    for (int i = 0; i < 200; ++i) {
        const size_t v = rng.below(solver.voxel_count());
        if (solver.occupied(v)) continue;

        const int64_t e0 = solver.energy();
        const size_t o0 = solver.occupied_count();
        take_snapshot();

        solver.set(v, 1);
        solver.set(v, 0);

        if (solver.energy() != e0) ++energy_bad;
        if (solver.occupied_count() != o0) ++occupied_bad;
        if (!matches_snapshot()) ++coverage_bad;
    }
    CHECK_EQ(energy_bad, 0);
    CHECK_EQ(occupied_bad, 0);
    CHECK_EQ(coverage_bad, 0);

    // 同一个体素反复开关 50 次，能量必须严格回到原值
    const size_t v = 999;
    const int64_t base = solver.energy();
    int drift = 0;
    for (int i = 0; i < 50; ++i) {
        solver.flip(v);
        solver.flip(v);
        if (solver.energy() != base) ++drift;
    }
    CHECK_EQ(drift, 0);
}

void test_larger_grid() {
    header("规模：64³ 网格 + 128² 目标图（抽查 50 次）");

    shadow::TargetSet targets;
    CHECK(make_targets(128, targets));

    shadow::Solver inc;
    shadow::Solver ref;
    std::string err;
    CHECK(inc.setup(64, 64, 64, axes3(), targets, &err));
    if (!err.empty()) std::printf("        错误: %s\n", err.c_str());
    CHECK(ref.setup(64, 64, 64, axes3(), targets, nullptr));

    Rng rng(99991u);
    int mismatch = 0;
    for (int i = 0; i < 50; ++i) {
        const size_t v = rng.below(inc.voxel_count());
        inc.flip(v);
        ref.flip(v);
        ref.recompute_energy();
        if (inc.energy() != ref.energy()) ++mismatch;
    }
    CHECK_EQ(mismatch, 0);
    CHECK_EQ(inc.projector().empty_footprint_count(0), 0u);
}

// ---------------------------------------------------------------- 导出

void test_export() {
    header("导出：体素网格与影子图");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));

    shadow::Solver solver;
    CHECK(solver.setup(32, 32, 32, axes3(), targets, nullptr));

    for (size_t v = 0; v < 400; ++v) solver.set(v, 1);

    shadow::VoxelGrid grid;
    solver.to_voxel_grid(grid);
    CHECK(grid.valid());
    CHECK_EQ(grid.nx(), 32);
    CHECK_EQ(grid.channels(), 1);

    size_t non_empty = 0;
    for (uint8_t b : grid.bytes()) {
        if (b) ++non_empty;
    }
    CHECK_EQ(non_empty, solver.occupied_count());
    // 导出值应当是 0/255 而非 0/1（便于直接写 PNG）
    CHECK_EQ(static_cast<int>(grid.get(0, 0, 0)) == 0 || static_cast<int>(grid.get(0, 0, 0)) == 255,
             1);

    shadow::Image shadow;
    solver.shadow_to_image(0, shadow);
    CHECK(shadow.valid());
    CHECK_EQ(shadow.width(), 64);
    CHECK_EQ(shadow.height(), 64);

    size_t shadow_px = 0;
    for (uint8_t b : shadow.bytes()) {
        if (b) ++shadow_px;
    }
    CHECK(shadow_px > 0);  // 放了 400 个体素，总该有点影子
}

// ---------------------------------------------------------------- 错误分支

void test_errors() {
    header("错误分支");

    shadow::TargetSet targets;
    CHECK(make_targets(64, targets));
    std::string err;

    // 视图数不一致
    {
        shadow::Solver s;
        err.clear();
        CHECK(!s.setup(32, 32, 32, {shadow::Axis::X, shadow::Axis::Y}, targets, &err));
        CHECK(!err.empty());
    }

    // 网格尺寸非法
    {
        shadow::Solver s;
        err.clear();
        CHECK(!s.setup(0, 32, 32, axes3(), targets, &err));
        CHECK(!err.empty());
    }

    // 空轴列表
    {
        shadow::Solver s;
        err.clear();
        CHECK(!s.setup(32, 32, 32, {}, targets, &err));
        CHECK(!err.empty());
    }

    // 三通道目标图暂不支持
    {
        shadow::TargetSet rgb(64, 64, 3);
        shadow::Image img(64, 64, 3, 0);
        rgb.add(std::move(img));
        shadow::Solver s;
        err.clear();
        CHECK(!s.setup(32, 32, 32, {shadow::Axis::Z}, rgb, &err));
        CHECK(!err.empty());
    }

    // 未 setup 的求解器应当是安全的空对象
    {
        shadow::Solver s;
        CHECK(!s.valid());
        CHECK_EQ(s.energy(), 0);
        s.set(0, 1);
        s.flip(0);
        s.reset(0);
        CHECK_EQ(s.energy(), 0);
        CHECK_EQ(s.delta_flip(0), 0);
    }
}

}  // namespace

int main() {
    test_setup();
    test_reset_invariants();
    test_delta_without_mutation();
    test_set_matches_delta();
    test_roundtrip_invariant();
    test_incremental_vs_bruteforce();
    test_larger_grid();
    test_export();
    test_errors();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
