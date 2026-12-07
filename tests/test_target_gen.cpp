// 目标图生成器单元测试。
//
// 目的不是"再验证一遍肉眼能看出来的东西"，而是把形状的几何性质
// 钉成可回归的断言：圆心必须是亮的、四角必须是暗的、覆盖率必须落在
// 合理区间、同 seed 必须逐字节一致。以后改动生成器时，这些断言会
// 立刻告诉你有没有破坏下游依赖的性质。
#include "core/image.h"
#include "core/target_gen.h"

#include <cstdio>
#include <cstring>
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

void header(const char* title) { std::printf("\n[测试] %s\n", title); }

// 覆盖率（非零像素占比，百分数）
double coverage(const shadow::Image& img) {
    if (img.pixel_count() == 0) return 0.0;
    size_t lit = 0;
    for (uint8_t b : img.bytes()) {
        if (b != 0) ++lit;
    }
    return 100.0 * static_cast<double>(lit) / static_cast<double>(img.pixel_count());
}

bool in_range(double v, double lo, double hi) { return v >= lo && v <= hi; }

void test_circle() {
    header("圆形：圆心亮、四角暗、覆盖率合理");
    const shadow::Image img = shadow::gen::circle(128, 128);
    CHECK(img.valid());
    CHECK(img.get(64, 64) == 255);   // 圆心
    CHECK(img.get(2, 2) == 0);       // 左上角
    CHECK(img.get(125, 125) == 0);   // 右下角
    CHECK(img.get(64, 8) == 0);      // 正上方边缘外
    // 半径 0.34*128 ≈ 43.5，面积占比 π*43.5²/128² ≈ 36.3%
    CHECK(in_range(coverage(img), 33.0, 40.0));
}

void test_square() {
    header("方形：中心亮、四角暗、覆盖率合理");
    const shadow::Image img = shadow::gen::square(128, 128);
    CHECK(img.get(64, 64) == 255);
    CHECK(img.get(2, 2) == 0);
    // 半边长 = 0.30*128 = 38.4，纵向覆盖 y ∈ [25.6, 102.4]
    CHECK(img.get(64, 30) == 255);  // 在内
    CHECK(img.get(64, 20) == 0);    // 在外（|20-64| = 44 > 38.4）
    CHECK(img.get(64, 102) == 255); // 刚进边界内
    CHECK(img.get(64, 105) == 0);   // 刚出边界外
    // 边长 2*38.4 = 76.8，面积占比 (76.8/128)² ≈ 36%
    CHECK(in_range(coverage(img), 33.0, 40.0));
}

void test_ring() {
    header("环形：中心空、环带亮、覆盖率合理");
    const shadow::Image img = shadow::gen::ring(128, 128);
    CHECK(img.get(64, 64) == 0);    // 中心是空心的
    CHECK(img.get(64, 24) == 255);  // 正上方环带内（外径 0.40*128≈51，内径 0.22*128≈28）
    CHECK(img.get(2, 2) == 0);
    CHECK(in_range(coverage(img), 25.0, 38.0));
}

void test_triangle() {
    header("三角：顶点附近亮、底部两角暗");
    const shadow::Image img = shadow::gen::triangle(128, 128);
    CHECK(img.get(64, 60) == 255);  // 中部
    CHECK(img.get(4, 4) == 0);
    CHECK(img.get(124, 124) == 0);
    CHECK(coverage(img) > 10.0);
}

void test_noise_determinism() {
    header("噪声：同 seed 一致、异 seed 不同、密度正确");
    const shadow::Image a = shadow::gen::noise(96, 96, 12345, 0.30);
    const shadow::Image b = shadow::gen::noise(96, 96, 12345, 0.30);
    const shadow::Image c = shadow::gen::noise(96, 96, 99999, 0.30);

    CHECK(a.valid());
    CHECK(a.bytes() == b.bytes());  // 同 seed 逐字节一致
    CHECK(a.bytes() != c.bytes());  // 异 seed 必须不同
    CHECK(in_range(coverage(a), 27.0, 33.0));
}

void test_text() {
    header("文字：能渲染出非空图形");
    shadow::Image img;
    std::string err;
    const bool ok = shadow::gen::text("A", 128, 128, "", img, &err);
    CHECK(ok);
    if (!ok) {
        std::printf("        错误信息: %s\n", err.c_str());
        return;
    }
    CHECK(img.valid());
    CHECK(coverage(img) > 3.0);    // 不能是一张空图
    CHECK(coverage(img) < 40.0);   // 也不该糊满
}

void test_preset_and_sheet() {
    header("预设组合与预览拼图");
    shadow::TargetSet set;
    std::string err;
    CHECK(shadow::gen::build_preset("demo", 64, 0, "", set, &err));
    CHECK(set.valid());
    CHECK(set.count() == 3u);
    CHECK(set.width() == 64);
    CHECK(set.height() == 64);
    CHECK(set.channels() == 1);

    const shadow::Image sheet = shadow::gen::make_contact_sheet(set, 6);
    CHECK(sheet.valid());
    CHECK(sheet.width() == 3 * 64 + 2 * 6);
    CHECK(sheet.height() == 64);

    // 未知预设必须失败，而不是静默返回空集
    shadow::TargetSet bad;
    CHECK(!shadow::gen::build_preset("no_such_preset", 64, 0, "", bad, &err));
    CHECK(!err.empty());
}

void test_text_utf8() {
    header("文字：UTF-8 多字节字符串不应崩溃");
    // 没有 CJK 字体时这些码点会被渲染成缺字形方框或空白，
    // 但函数必须正常返回、不崩溃、不越界。
    shadow::Image img;
    std::string err;
    const bool ok = shadow::gen::text("光", 64, 64, "", img, &err);
    if (ok) {
        CHECK(img.valid());
    } else {
        // 找不到字体也是合法结果，但必须给出错误信息
        CHECK(!err.empty());
    }
    // ASCII 与多字节混排
    shadow::Image mixed;
    CHECK(shadow::gen::text("A光", 64, 64, "", mixed, &err) || !err.empty());
}

}  // namespace

int main() {
    test_circle();
    test_square();
    test_ring();
    test_triangle();
    test_noise_determinism();
    test_text();
    test_preset_and_sheet();
    test_text_utf8();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
