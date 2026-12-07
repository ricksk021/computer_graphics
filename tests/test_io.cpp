// .vox / .tgt 读写单元测试。
//
// 覆盖三类要求（对应计划书 S0.5 的自查项）：
//   1. 写-读往返后逐字节一致，且文件布局与方案设计 §5.3 完全吻合；
//   2. 边界情形：全空网格、全满网格、非立方网格、彩色通道；
//   3. 错误分支：魔数错误、版本错误、尺寸非法、字节数不符、文件不存在、
//      文件过短 —— 全部返回失败状态，不允许崩溃。
#include "core/image.h"
#include "core/io.h"
#include "core/voxel.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_pass = 0;
int g_fail = 0;
fs::path g_dir;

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
        const long long _b = static_cast<long long>(b);                                       \
        if (_a == _b) {                                                                      \
            ++g_pass;                                                                        \
        } else {                                                                             \
            ++g_fail;                                                                        \
            std::printf("  [FAIL] %s:%d  %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, #a, \
                        #b, _a, _b);                                                         \
        }                                                                                    \
    } while (0)

void header(const char* title) { std::printf("\n[测试] %s\n", title); }

std::string path_of(const char* name) { return (g_dir / name).string(); }

std::vector<uint8_t> read_raw(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f),
                                std::istreambuf_iterator<char>());
}

void write_raw(const std::string& p, const std::vector<uint8_t>& bytes) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
}

// 可复现的伪随机填充，保证每次运行数据一致
void fill_varied(std::vector<uint8_t>& v) {
    uint32_t s = 20251207u;
    for (auto& b : v) {
        s = s * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(s >> 24);
    }
}

// ---------------------------------------------------------------- 往返测试

void test_vox_roundtrip_cubic() {
    header("vox 往返：立方 8³，单通道，文件布局校验");

    shadow::VoxelGrid g(8, 8, 8, 1);
    fill_varied(g.bytes());
    const std::vector<uint8_t> original = g.bytes();

    const std::string p = path_of("cube.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.nx(), 8);
    CHECK_EQ(h.ny(), 8);
    CHECK_EQ(h.nz(), 8);
    CHECK_EQ(h.channels(), 1);
    CHECK(h.bytes() == original);  // 逐字节一致

    // 文件布局必须与 §5.3 完全吻合
    const std::vector<uint8_t> raw = read_raw(p);
    CHECK_EQ(raw.size(), shadow::io::kVoxHeaderSize + 512);
    CHECK(std::memcmp(raw.data(), "SVOX", 4) == 0);
    CHECK_EQ(raw[4], shadow::io::kVoxVersion);
    CHECK_EQ(raw[5], 1);   // channels
    CHECK_EQ(raw[6], 0);   // reserved 低字节
    CHECK_EQ(raw[7], 0);   // reserved 高字节
    CHECK_EQ(raw[8], 8);   // nx 小端
    CHECK_EQ(raw[9], 0);
    CHECK_EQ(raw[12], 8);  // ny
    CHECK_EQ(raw[16], 8);  // nz
    CHECK_EQ(raw[20], 1);  // frames
    CHECK(std::memcmp(raw.data() + shadow::io::kVoxHeaderSize, original.data(), 512) == 0);
}

void test_vox_layout_order() {
    header("vox 数据布局：[z][y][x][c]");

    shadow::VoxelGrid g(5, 4, 3, 1, 0);
    g.set(1, 2, 1, 200);
    const std::string p = path_of("layout.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    const std::vector<uint8_t> raw = read_raw(p);
    // index = ((z*ny + y)*nx + x)
    const size_t idx = (static_cast<size_t>(1) * 4 + 2) * 5 + 1;
    CHECK_EQ(raw[shadow::io::kVoxHeaderSize + idx], 200);

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.get(1, 2, 1), 200);
    CHECK_EQ(h.get(0, 0, 0), 0);
    // 反向确认：把 200 放到别的坐标上会读到 0
    CHECK_EQ(h.get(2, 1, 1), 0);
}

void test_vox_roundtrip_non_cubic() {
    header("vox 往返：非立方 5×3×7");

    shadow::VoxelGrid g(5, 3, 7, 1);
    fill_varied(g.bytes());
    const std::vector<uint8_t> original = g.bytes();

    const std::string p = path_of("noncube.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.nx(), 5);
    CHECK_EQ(h.ny(), 3);
    CHECK_EQ(h.nz(), 7);
    CHECK(h.bytes() == original);
}

void test_vox_roundtrip_color() {
    header("vox 往返：三通道（彩色透射）");

    shadow::VoxelGrid g(6, 6, 6, 3);
    fill_varied(g.bytes());
    const std::vector<uint8_t> original = g.bytes();

    const std::string p = path_of("color.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.channels(), 3);
    CHECK(h.bytes() == original);

    const std::vector<uint8_t> raw = read_raw(p);
    CHECK_EQ(raw[5], 3);
    CHECK_EQ(raw.size(), shadow::io::kVoxHeaderSize + 6 * 6 * 6 * 3);
}

void test_vox_roundtrip_all_zero() {
    header("vox 边界：全空（全 0）");

    shadow::VoxelGrid g(9, 9, 9, 1, 0);
    CHECK_EQ(g.count_nonzero(), 0);

    const std::string p = path_of("zero.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.count_nonzero(), 0);
    CHECK(h.bytes() == g.bytes());
}

void test_vox_roundtrip_all_full() {
    header("vox 边界：全满（全 255）");

    shadow::VoxelGrid g(4, 6, 8, 1, 255);
    CHECK_EQ(g.count_nonzero(), static_cast<size_t>(4 * 6 * 8));

    const std::string p = path_of("full.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.count_nonzero(), static_cast<size_t>(4 * 6 * 8));
    CHECK(h.bytes() == g.bytes());
}

void test_vox_roundtrip_odd_single_voxel() {
    header("vox 边界：1×1×1 最小网格");

    shadow::VoxelGrid g(1, 1, 1, 1, 0);
    g.set(0, 0, 0, 137);

    const std::string p = path_of("tiny.vox");
    CHECK(shadow::io::save_vox(p, g).ok());

    shadow::VoxelGrid h;
    CHECK(shadow::io::load_vox(p, h).ok());
    CHECK_EQ(h.get(0, 0, 0), 137);
    CHECK_EQ(read_raw(p).size(), shadow::io::kVoxHeaderSize + 1);
}

// ---------------------------------------------------------------- 错误分支

void test_vox_errors() {
    header("vox 错误分支");

    // 先造一个合法文件，后面基于它的字节做变异
    shadow::VoxelGrid good(4, 4, 4, 1, 0);
    good.set(1, 1, 1, 42);
    const std::string goodPath = path_of("good.vox");
    CHECK(shadow::io::save_vox(goodPath, good).ok());
    const std::vector<uint8_t> goodBytes = read_raw(goodPath);

    // 1) 文件不存在
    {
        shadow::VoxelGrid g;
        const auto r = shadow::io::load_vox(path_of("does_not_exist.vox"), g);
        CHECK(r.status == shadow::io::Status::NotFound);
        CHECK(!r.ok());
    }

    // 2) 魔数错误
    {
        auto b = goodBytes;
        b[0] = 'X';
        write_raw(path_of("bad_magic.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("bad_magic.vox"), g).status ==
              shadow::io::Status::BadMagic);
    }

    // 3) 版本号错误
    {
        auto b = goodBytes;
        b[4] = 99;
        write_raw(path_of("bad_version.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("bad_version.vox"), g).status ==
              shadow::io::Status::UnsupportedVersion);
    }

    // 4) 通道数非法（只允许 1 或 3）
    {
        auto b = goodBytes;
        b[5] = 2;
        write_raw(path_of("bad_channels.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("bad_channels.vox"), g).status ==
              shadow::io::Status::InvalidHeader);
    }

    // 5) 网格尺寸为 0
    {
        auto b = goodBytes;
        b[8] = b[9] = b[10] = b[11] = 0;
        write_raw(path_of("zero_dim.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("zero_dim.vox"), g).status ==
              shadow::io::Status::InvalidHeader);
    }

    // 6) 网格尺寸过大（超过 kMaxDim，防止超大分配）
    {
        auto b = goodBytes;
        // nx = 5000
        b[8] = 0x88;
        b[9] = 0x13;
        b[10] = 0;
        b[11] = 0;
        write_raw(path_of("huge_dim.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("huge_dim.vox"), g).status ==
              shadow::io::Status::InvalidHeader);
    }

    // 7) 数据区被截断（字节数不符）
    {
        auto b = goodBytes;
        b.resize(b.size() - 1);
        write_raw(path_of("truncated.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("truncated.vox"), g).status ==
              shadow::io::Status::SizeMismatch);
    }

    // 8) 多帧暂不支持
    {
        auto b = goodBytes;
        b[20] = 2;
        write_raw(path_of("frames2.vox"), b);
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("frames2.vox"), g).status ==
              shadow::io::Status::UnsupportedFrames);
    }

    // 9) 文件短于头部
    {
        write_raw(path_of("short.vox"), std::vector<uint8_t>(10, 0));
        shadow::VoxelGrid g;
        CHECK(shadow::io::load_vox(path_of("short.vox"), g).status ==
              shadow::io::Status::InvalidHeader);
    }

    // 10) 保存非法网格
    {
        shadow::VoxelGrid empty;
        CHECK(shadow::io::save_vox(path_of("never.vox"), empty).status ==
              shadow::io::Status::InvalidHeader);
        // 上面失败时不应产生文件
        CHECK(!fs::exists(path_of("never.vox")));
    }

    // 11) 错误信息不为空，便于定位
    {
        shadow::VoxelGrid g;
        const auto r = shadow::io::load_vox(path_of("bad_magic.vox"), g);
        CHECK(!r.message.empty());
        CHECK(std::strlen(shadow::io::to_string(r.status)) > 0);
    }
}

// ---------------------------------------------------------------- 目标图

void test_tgt_roundtrip() {
    header("tgt 往返：3 视图 16×12 单通道");

    shadow::TargetSet set(16, 12, 1);
    for (int k = 0; k < 3; ++k) {
        shadow::Image img(16, 12, 1, 0);
        for (int y = 0; y < 12; ++y) {
            for (int x = 0; x < 16; ++x) {
                img.set(x, y, static_cast<uint8_t>((x * 7 + y * 13 + k * 31) & 0xff));
            }
        }
        CHECK(set.add(std::move(img)));
    }
    CHECK_EQ(set.count(), 3u);

    const std::string p = path_of("targets.tgt");
    CHECK(shadow::io::save_tgt(p, set).ok());

    const std::vector<uint8_t> raw = read_raw(p);
    CHECK_EQ(raw.size(), shadow::io::kTgtHeaderSize + 3u * 16u * 12u);
    CHECK(std::memcmp(raw.data(), "STGT", 4) == 0);
    CHECK_EQ(raw[4], shadow::io::kTgtVersion);
    CHECK_EQ(raw[5], 1);
    CHECK_EQ(raw[8], 16);
    CHECK_EQ(raw[12], 12);
    CHECK_EQ(raw[16], 3);

    shadow::TargetSet loaded;
    CHECK(shadow::io::load_tgt(p, loaded).ok());
    CHECK_EQ(loaded.count(), 3u);
    CHECK_EQ(loaded.width(), 16);
    CHECK_EQ(loaded.height(), 12);
    CHECK(loaded.valid());

    bool identical = true;
    for (size_t k = 0; k < 3; ++k) {
        if (loaded.view(k).bytes() != set.view(k).bytes()) identical = false;
    }
    CHECK(identical);  // 每个视图逐字节一致
}

void test_tgt_color_and_errors() {
    header("tgt 三通道 + 错误分支");

    // 三通道往返
    shadow::TargetSet set(8, 8, 3);
    shadow::Image img(8, 8, 3);
    fill_varied(img.bytes());
    CHECK(set.add(std::move(img)));
    const std::string p = path_of("rgb.tgt");
    CHECK(shadow::io::save_tgt(p, set).ok());

    shadow::TargetSet loaded;
    CHECK(shadow::io::load_tgt(p, loaded).ok());
    CHECK_EQ(loaded.channels(), 3);
    CHECK(loaded.view(0).bytes() == set.view(0).bytes());

    // 尺寸不一致的视图必须被拒绝
    {
        shadow::TargetSet s(8, 8, 1);
        CHECK(s.add(shadow::Image(8, 8, 1)));
        CHECK(!s.add(shadow::Image(4, 4, 1)));  // 尺寸不同 -> false
        CHECK_EQ(s.count(), 1u);
    }

    // 空集合不能保存
    {
        shadow::TargetSet s;
        CHECK(shadow::io::save_tgt(path_of("empty.tgt"), s).status ==
              shadow::io::Status::InvalidHeader);
    }

    const std::vector<uint8_t> good = read_raw(p);

    // 魔数错误
    {
        auto b = good;
        b[0] = 'Z';
        write_raw(path_of("bad_magic.tgt"), b);
        shadow::TargetSet s;
        CHECK(shadow::io::load_tgt(path_of("bad_magic.tgt"), s).status ==
              shadow::io::Status::BadMagic);
    }

    // 视图数为 0
    {
        auto b = good;
        b[16] = b[17] = b[18] = b[19] = 0;
        write_raw(path_of("zero_views.tgt"), b);
        shadow::TargetSet s;
        CHECK(shadow::io::load_tgt(path_of("zero_views.tgt"), s).status ==
              shadow::io::Status::InvalidHeader);
    }

    // 字节数不符
    {
        auto b = good;
        b.resize(b.size() - 3);
        write_raw(path_of("short_data.tgt"), b);
        shadow::TargetSet s;
        CHECK(shadow::io::load_tgt(path_of("short_data.tgt"), s).status ==
              shadow::io::Status::SizeMismatch);
    }

    // 文件不存在
    {
        shadow::TargetSet s;
        CHECK(shadow::io::load_tgt(path_of("nope.tgt"), s).status ==
              shadow::io::Status::NotFound);
    }
}

}  // namespace

int main() {
    g_dir = fs::temp_directory_path() / "shadow_sculpture_test_io";
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    fs::create_directories(g_dir, ec);
    if (ec) {
        std::printf("无法创建测试目录: %s\n", ec.message().c_str());
        return 2;
    }
    std::printf("测试目录: %s\n", g_dir.string().c_str());

    test_vox_roundtrip_cubic();
    test_vox_layout_order();
    test_vox_roundtrip_non_cubic();
    test_vox_roundtrip_color();
    test_vox_roundtrip_all_zero();
    test_vox_roundtrip_all_full();
    test_vox_roundtrip_odd_single_voxel();
    test_vox_errors();
    test_tgt_roundtrip();
    test_tgt_color_and_errors();

    std::printf("\n==================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("==================================\n");
    std::printf("%s\n", g_fail == 0 ? "PASS" : "FAIL");

    fs::remove_all(g_dir, ec);
    return g_fail == 0 ? 0 : 1;
}
