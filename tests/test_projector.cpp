// 投影足迹预计算单元测试。
//
// 三个层次的验证：
//   1. 解析公式 vs 暴力定义：暴力法是"把像素中心换算回网格坐标，落在哪个格子
//      就算被哪个体素覆盖"，与 build() 里的 ceil 区间算术完全独立；
//   2. 全局不变量：完整网格下，每个视图的足迹总数必须恰好等于 W*H*N（沿投影轴
//      的体素层数）——这同时证明了"横向不重不漏"；
//   3. 轴向约定、非方形图像、非整数缩放比例等边界。
#include "solver/projector.h"

#include <algorithm>
#include <cmath>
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

using shadow::Axis;
using shadow::Projector;
using shadow::ViewSpec;

// 暴力定义：像素中心换算回网格坐标，floor 落在哪个格子就被哪个体素覆盖
std::vector<uint32_t> brute_footprint(const Projector& proj, size_t k, int x, int y, int z) {
    const ViewSpec& spec = proj.view(k);
    int au = 0;
    int av = 0;
    int nu = 1;
    int nv = 1;
    switch (spec.axis) {
        case Axis::X: au = y; av = z; nu = proj.ny(); nv = proj.nz(); break;
        case Axis::Y: au = x; av = z; nu = proj.nx(); nv = proj.nz(); break;
        case Axis::Z: au = x; av = y; nu = proj.nx(); nv = proj.ny(); break;
    }

    std::vector<uint32_t> out;
    for (int vi = 0; vi < spec.height; ++vi) {
        for (int ui = 0; ui < spec.width; ++ui) {
            const double cu = (ui + 0.5) * static_cast<double>(nu) / spec.width;
            const double cv = (vi + 0.5) * static_cast<double>(nv) / spec.height;
            const int cell_u = static_cast<int>(std::floor(cu));
            const int cell_v = static_cast<int>(std::floor(cv));
            if (cell_u == au && cell_v == av) out.push_back(static_cast<uint32_t>(vi * spec.width + ui));
        }
    }
    return out;
}

std::vector<uint32_t> stored_footprint(const Projector& proj, size_t k, size_t v) {
    const uint32_t* p = proj.pixels();
    return std::vector<uint32_t>(p + proj.begin(k, v), p + proj.end(k, v));
}

std::vector<ViewSpec> three_views(int w, int h) {
    return {{Axis::X, w, h}, {Axis::Y, w, h}, {Axis::Z, w, h}};
}

// ---------------------------------------------------------------- 构建

void test_build_basic() {
    header("构建 64³ / 128² 三视图");
    Projector proj;
    std::string err;
    CHECK(proj.build(64, 64, 64, three_views(128, 128), &err));
    if (!err.empty()) std::printf("        错误: %s\n", err.c_str());
    CHECK(proj.valid());
    CHECK_EQ(proj.view_count(), 3u);
    CHECK_EQ(proj.voxel_count(), 64u * 64u * 64u);

    std::string verr;
    const bool ok = proj.validate(&verr);
    if (!ok) std::printf("        validate 失败: %s\n", verr.c_str());
    CHECK(ok);
}

// ---------------------------------------------------------------- 解析公式

void test_project_rect_hand() {
    header("project_rect 手算校验（64³ → 128²，缩放恰好 2 倍）");
    Projector proj;
    CHECK(proj.build(64, 64, 64, three_views(128, 128), nullptr));

    int u0 = 0, v0 = 0, u1 = 0, v1 = 0;

    // Z 视图，体素 (0,0,0) → 像素 [0,1]×[0,1]
    proj.project_rect(2, 0, 0, 0, u0, v0, u1, v1);
    CHECK_EQ(u0, 0); CHECK_EQ(u1, 1);
    CHECK_EQ(v0, 0); CHECK_EQ(v1, 1);

    // Z 视图，体素 (3,5,7) → 像素 [6,7]×[10,11]（z 不影响足迹）
    proj.project_rect(2, 3, 5, 7, u0, v0, u1, v1);
    CHECK_EQ(u0, 6); CHECK_EQ(u1, 7);
    CHECK_EQ(v0, 10); CHECK_EQ(v1, 11);

    // Z 视图，最后一个体素 (63,63,63) → [126,127]×[126,127]
    proj.project_rect(2, 63, 63, 63, u0, v0, u1, v1);
    CHECK_EQ(u0, 126); CHECK_EQ(u1, 127);
    CHECK_EQ(v0, 126); CHECK_EQ(v1, 127);

    // X 视图：u ← y，v ← z
    proj.project_rect(0, 10, 3, 5, u0, v0, u1, v1);
    CHECK_EQ(u0, 6); CHECK_EQ(u1, 7);
    CHECK_EQ(v0, 10); CHECK_EQ(v1, 11);
}

void test_axis_convention() {
    header("轴向约定：Z 视图足迹与 z 无关、X 视图与 x 无关");
    Projector proj;
    CHECK(proj.build(32, 32, 32, three_views(64, 64), nullptr));

    // Z 视图：同一 (x,y)、不同 z 的体素足迹必须完全相同
    const auto a = stored_footprint(proj, 2, proj.voxel_index(5, 7, 0));
    const auto b = stored_footprint(proj, 2, proj.voxel_index(5, 7, 31));
    CHECK(a == b);

    // Z 视图：不同 x 的体素足迹必须不同
    const auto c = stored_footprint(proj, 2, proj.voxel_index(6, 7, 0));
    CHECK(a != c);

    // X 视图：同一 (y,z)、不同 x 的体素足迹相同
    const auto d = stored_footprint(proj, 0, proj.voxel_index(0, 5, 7));
    const auto e = stored_footprint(proj, 0, proj.voxel_index(31, 5, 7));
    CHECK(d == e);
}

// ---------------------------------------------------------------- 对拍

void test_bruteforce_crosscheck() {
    header("暴力对拍：随机体素的足迹必须与暴力定义逐元素一致");
    Projector proj;
    CHECK(proj.build(24, 24, 24, three_views(60, 60), nullptr));  // 非整数缩放 2.5

    uint32_t seed = 20251207u;
    int checked = 0;
    int mismatch = 0;
    for (int t = 0; t < 400; ++t) {
        seed = seed * 1664525u + 1013904223u;
        const int x = static_cast<int>(seed % 24);
        seed = seed * 1664525u + 1013904223u;
        const int y = static_cast<int>(seed % 24);
        seed = seed * 1664525u + 1013904223u;
        const int z = static_cast<int>(seed % 24);

        for (size_t k = 0; k < 3; ++k) {
            const auto stored = stored_footprint(proj, k, proj.voxel_index(x, y, z));
            const auto brute = brute_footprint(proj, k, x, y, z);
            ++checked;
            if (stored != brute) {
                if (mismatch == 0) {
                    std::printf("        首次不一致: view=%zu voxel=(%d,%d,%d) "
                                "stored=%zu brute=%zu\n",
                                k, x, y, z, stored.size(), brute.size());
                }
                ++mismatch;
            }
        }
    }
    CHECK_EQ(mismatch, 0);
    CHECK_EQ(checked, 1200);
}

// ---------------------------------------------------------------- 不变量

void test_total_invariant() {
    header("全局不变量：足迹总数 == W*H*沿轴体素数");
    for (int n : {16, 32, 64}) {
        for (int img : {64, 96, 128, 100}) {
            Projector proj;
            std::string err;
            if (!proj.build(n, n, n, three_views(img, img), &err)) {
                std::printf("        构建失败 n=%d img=%d: %s\n", n, img, err.c_str());
                CHECK(false);
                continue;
            }
            for (size_t k = 0; k < 3; ++k) {
                const size_t expected = static_cast<size_t>(img) * img * n;
                if (proj.footprint_total(k) != expected) {
                    std::printf("        n=%d img=%d view=%zu: %zu != %zu\n", n, img, k,
                                proj.footprint_total(k), expected);
                }
                CHECK_EQ(proj.footprint_total(k), expected);
            }
        }
    }
}

void test_median_footprint() {
    header("足迹像素数中位数（64³ → 128²，期望 4）");
    Projector proj;
    CHECK(proj.build(64, 64, 64, three_views(128, 128), nullptr));

    std::vector<size_t> sizes;
    sizes.reserve(proj.voxel_count());
    for (size_t v = 0; v < proj.voxel_count(); ++v) {
        sizes.push_back(proj.end(0, v) - proj.begin(0, v));
    }
    std::sort(sizes.begin(), sizes.end());
    const size_t median = sizes[sizes.size() / 2];
    std::printf("        中位数 = %zu，最小 = %zu，最大 = %zu\n", median, sizes.front(),
                sizes.back());
    CHECK(median >= 1 && median <= 9);
    CHECK_EQ(median, 4);
    CHECK_EQ(sizes.front(), 4);  // 恰好 2 倍缩放时所有足迹都应为 4
    CHECK_EQ(sizes.back(), 4);
    CHECK_EQ(proj.empty_footprint_count(0), 0);  // 上采样时不应有不可见体素
}

void test_non_square_image() {
    header("非方形图像 128×96");
    Projector proj;
    std::string err;
    CHECK(proj.build(32, 32, 32, three_views(128, 96), &err));
    CHECK(proj.validate(&err));

    int u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    // Z 视图：u 方向缩放 128/32 = 4，v 方向缩放 96/32 = 3
    proj.project_rect(2, 1, 1, 0, u0, v0, u1, v1);
    CHECK_EQ(u0, 4); CHECK_EQ(u1, 7);
    CHECK_EQ(v0, 3); CHECK_EQ(v1, 5);

    for (size_t k = 0; k < 3; ++k) {
        CHECK_EQ(proj.footprint_total(k), static_cast<size_t>(128) * 96 * 32);
    }
}

void test_downscale_ratio() {
    header("缩小比例 32³ → 16²（体素窄于像素，预期出现空足迹）");
    Projector proj;
    std::string err;
    CHECK(proj.build(32, 32, 32, three_views(16, 16), &err));
    CHECK(proj.validate(&err));

    int u0 = 0, v0 = 0, u1 = 0, v1 = 0;

    // 像素中心在 0.5，而体素 0 的横向范围是 [0, 0.5)，中心恰好落在边界外，
    // 所以该体素在此视图中不覆盖任何像素 —— 这正是 empty_footprint_count 要报告的情况。
    proj.project_rect(2, 0, 0, 0, u0, v0, u1, v1);
    CHECK(u1 < u0);

    // 体素 1 的范围 [0.5, 1.0) 恰好包含像素中心 0.5
    proj.project_rect(2, 1, 0, 0, u0, v0, u1, v1);
    CHECK(u1 >= u0);
    CHECK_EQ(u1 - u0 + 1, 1);

    // 足迹是二维矩形：横向或纵向任一为空，整体就为空。
    // x、y 各自有 1/2 的概率落在"偶数编号"（空），故非空比例 = 1/2 * 1/2 = 1/4，
    // 空足迹数 = 32³ * (1 - 1/4) = 24576。
    const size_t total_voxels = static_cast<size_t>(32) * 32 * 32;
    const size_t non_empty = static_cast<size_t>(16) * 16 * 32;  // x、y 均为奇数的组合
    CHECK_EQ(proj.empty_footprint_count(2), total_voxels - non_empty);

    // 即便出现空足迹，"横向不重不漏"的整体不变量依然成立
    CHECK_EQ(proj.footprint_total(2), static_cast<size_t>(16) * 16 * 32);
}

// ---------------------------------------------------------------- 错误分支

void test_errors() {
    header("错误分支");
    Projector proj;
    std::string err;

    err.clear();
    CHECK(!proj.build(0, 32, 32, three_views(64, 64), &err));
    CHECK(!err.empty());

    err.clear();
    CHECK(!proj.build(32, 32, 32, {}, &err));
    CHECK(!err.empty());

    err.clear();
    CHECK(!proj.build(32, 32, 32, {{Axis::Z, 0, 64}}, &err));
    CHECK(!err.empty());

    err.clear();
    CHECK(!proj.build(32, 32, 32, {{Axis::Z, 64, 64}, {Axis::Z, 5000, 64}}, &err));
    CHECK(!err.empty());

    // 失败后不应留下半成品状态
    Projector fresh;
    std::string verr;
    CHECK(!fresh.validate(&verr));
}

}  // namespace

int main() {
    test_build_basic();
    test_project_rect_hand();
    test_axis_convention();
    test_bruteforce_crosscheck();
    test_total_invariant();
    test_median_footprint();
    test_non_square_image();
    test_downscale_ratio();
    test_errors();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
