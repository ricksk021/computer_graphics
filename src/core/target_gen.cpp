// 目标图生成：程序化地造出"希望影子长成什么样"的二维图像。
#include "core/target_gen.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>

namespace shadow::gen {
namespace {

constexpr int kSuperSample = 4;  // 4x4 超采样后阈值化，边缘干净

template <typename InsideFn>
Image rasterize(int w, int h, InsideFn inside) {
    Image img(w, h, 1, 0);
    if (!img.valid()) return img;

    const int total = kSuperSample * kSuperSample;
    const double step = 1.0 / kSuperSample;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int hit = 0;
            for (int sy = 0; sy < kSuperSample; ++sy) {
                for (int sx = 0; sx < kSuperSample; ++sx) {
                    const double px = x + (sx + 0.5) * step;
                    const double py = y + (sy + 0.5) * step;
                    if (inside(px, py)) ++hit;
                }
            }
            img.set(x, y, (hit * 2 >= total) ? 255 : 0);
        }
    }
    return img;
}

std::vector<uint32_t> decode_utf8(const std::string& s) {
    std::vector<uint32_t> out;
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int extra = 0;
        if (c < 0x80) {
            cp = c;
            extra = 0;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            extra = 3;
        } else {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }

        if (i + static_cast<size_t>(extra) >= s.size()) {
            out.push_back(0xFFFD);
            break;
        }
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
            if ((cc & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        out.push_back(ok ? cp : 0xFFFD);
        i += static_cast<size_t>(extra) + 1;
    }
    return out;
}

bool load_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff n = f.tellg();
    if (n <= 0) return false;
    out.resize(static_cast<size_t>(n));
    f.seekg(0);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), n));
}

const char* kFontCandidates[] = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
    "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
};

std::string pick_font(const std::string& requested) {
    if (!requested.empty()) return requested;
    for (const char* c : kFontCandidates) {
        std::ifstream probe(c, std::ios::binary);
        if (probe.good()) return c;
    }
    return {};
}

void set_error(std::string* error, const std::string& msg) {
    if (error) *error = msg;
}

}  // namespace

// ---------------------------------------------------------------- 基本图形

Image circle(int w, int h, double radius_ratio) {
    const double cx = w * 0.5;
    const double cy = h * 0.5;
    const double r = std::min(w, h) * radius_ratio;
    const double r2 = r * r;
    return rasterize(w, h, [=](double px, double py) {
        const double dx = px - cx;
        const double dy = py - cy;
        return dx * dx + dy * dy <= r2;
    });
}

Image square(int w, int h, double half_ratio) {
    const double cx = w * 0.5;
    const double cy = h * 0.5;
    const double s = std::min(w, h) * half_ratio;
    return rasterize(w, h, [=](double px, double py) {
        return std::abs(px - cx) <= s && std::abs(py - cy) <= s;
    });
}

Image triangle(int w, int h, double half_ratio) {
    const double cx = w * 0.5;
    const double cy = h * 0.5;
    const double s = std::min(w, h) * half_ratio;

    const double ax = cx;
    const double ay = cy - s;
    const double bx = cx - s * 0.95;
    const double by = cy + s * 0.8;
    const double qx = cx + s * 0.95;
    const double qy = cy + s * 0.8;

    auto edge = [](double x0, double y0, double x1, double y1, double px, double py) {
        return (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
    };
    return rasterize(w, h, [=](double px, double py) {
        const double e0 = edge(ax, ay, bx, by, px, py);
        const double e1 = edge(bx, by, qx, qy, px, py);
        const double e2 = edge(qx, qy, ax, ay, px, py);
        const bool positive = e0 >= 0 && e1 >= 0 && e2 >= 0;
        const bool negative = e0 <= 0 && e1 <= 0 && e2 <= 0;
        return positive || negative;
    });
}

Image ring(int w, int h, double outer_ratio, double inner_ratio) {
    const double cx = w * 0.5;
    const double cy = h * 0.5;
    const double s = std::min(w, h);
    const double ro2 = (s * outer_ratio) * (s * outer_ratio);
    const double ri2 = (s * inner_ratio) * (s * inner_ratio);
    return rasterize(w, h, [=](double px, double py) {
        const double dx = px - cx;
        const double dy = py - cy;
        const double d2 = dx * dx + dy * dy;
        return d2 <= ro2 && d2 >= ri2;
    });
}

Image noise(int w, int h, uint32_t seed, double density) {
    Image img(w, h, 1, 0);
    if (!img.valid()) return img;

    uint32_t s = seed ? seed : 1u;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            s = s * 1664525u + 1013904223u;  // 线性同余，同 seed 必然同结果
            const double u = static_cast<double>(s >> 8) / 16777216.0;
            img.set(x, y, u < density ? 255 : 0);
        }
    }
    return img;
}

// ---------------------------------------------------------------- 文字

bool text(const std::string& utf8, int w, int h, const std::string& font_path, Image& out,
          std::string* error) {
    const std::string font = pick_font(font_path);
    if (font.empty()) {
        set_error(error, "找不到可用字体，请用 --font 指定 .ttf 文件");
        return false;
    }

    std::vector<uint8_t> ttf;
    if (!load_file(font, ttf)) {
        set_error(error, "无法读取字体文件: " + font);
        return false;
    }

    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) {
        set_error(error, "字体解析失败: " + font);
        return false;
    }

    const std::vector<uint32_t> codepoints = decode_utf8(utf8);
    if (codepoints.empty()) {
        set_error(error, "文字内容为空");
        return false;
    }

    // 先按目标高度估字号，若总宽超限再等比收缩。
    // 0.80 而非更小：字形要在 64³ 体素网格上仍然可解，
    // 笔画太细会导致投影后不足 2 个体素宽，求解质量明显下降。
    float scale = stbtt_ScaleForPixelHeight(&info, static_cast<float>(h) * 0.80f);
    auto measure = [&](float sc) {
        float total = 0.0f;
        for (uint32_t cp : codepoints) {
            int adv = 0;
            int lsb = 0;
            stbtt_GetCodepointHMetrics(&info, cp, &adv, &lsb);
            total += static_cast<float>(adv) * sc;
        }
        return total;
    };

    const float max_width = static_cast<float>(w) * 0.86f;
    float total_width = measure(scale);
    if (total_width > max_width && total_width > 0.0f) {
        scale *= max_width / total_width;
        total_width = measure(scale);
    }

    int ascent = 0;
    int descent = 0;
    int line_gap = 0;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &line_gap);
    const float ascent_px = static_cast<float>(ascent) * scale;
    const float text_height = ascent_px - static_cast<float>(descent) * scale;
    const float baseline = (static_cast<float>(h) - text_height) * 0.5f + ascent_px;

    Image canvas(w, h, 1, 0);
    if (!canvas.valid()) {
        set_error(error, "图像尺寸非法");
        return false;
    }

    float pen_x = (static_cast<float>(w) - total_width) * 0.5f;
    for (uint32_t cp : codepoints) {
        int gx0 = 0;
        int gy0 = 0;
        int gx1 = 0;
        int gy1 = 0;
        stbtt_GetCodepointBitmapBox(&info, cp, scale, scale, &gx0, &gy0, &gx1, &gy1);
        const int bw = gx1 - gx0;
        const int bh = gy1 - gy0;

        if (bw > 0 && bh > 0) {
            std::vector<uint8_t> bitmap(static_cast<size_t>(bw) * static_cast<size_t>(bh), 0);
            stbtt_MakeCodepointBitmap(&info, bitmap.data(), bw, bh, bw, scale, scale, cp);

            const int ox = static_cast<int>(std::lround(pen_x)) + gx0;
            const int oy = static_cast<int>(std::lround(baseline)) + gy0;
            for (int yy = 0; yy < bh; ++yy) {
                for (int xx = 0; xx < bw; ++xx) {
                    const int px = ox + xx;
                    const int py = oy + yy;
                    if (px < 0 || py < 0 || px >= w || py >= h) continue;
                    const size_t idx = static_cast<size_t>(yy) * static_cast<size_t>(bw) +
                                       static_cast<size_t>(xx);
                    if (bitmap[idx] > 127) canvas.set(px, py, 255);
                }
            }
        }

        int adv = 0;
        int lsb = 0;
        stbtt_GetCodepointHMetrics(&info, cp, &adv, &lsb);
        pen_x += static_cast<float>(adv) * scale;
    }

    out = std::move(canvas);
    return true;
}

// ---------------------------------------------------------------- 预设

const char* preset_names() { return "demo, glyph, mixed, noise"; }

bool build_preset(const std::string& preset, int size, uint32_t seed, const std::string& font_path,
                  TargetSet& out, std::string* error) {
    if (size <= 0) {
        set_error(error, "尺寸必须为正");
        return false;
    }

    TargetSet result(size, size, 1);
    bool ok = false;

    if (preset == "demo") {
        ok = result.add(circle(size, size)) && result.add(square(size, size)) &&
             result.add(ring(size, size));
    } else if (preset == "glyph") {
        for (const char* s : {"A", "B", "C"}) {
            Image img;
            if (!text(s, size, size, font_path, img, error)) return false;
            ok = result.add(std::move(img));
            if (!ok) break;
        }
    } else if (preset == "mixed") {
        Image glyph;
        if (!text("S", size, size, font_path, glyph, error)) return false;
        ok = result.add(circle(size, size)) && result.add(std::move(glyph)) &&
             result.add(square(size, size));
    } else if (preset == "noise") {
        ok = result.add(noise(size, size, seed + 1)) && result.add(noise(size, size, seed + 2)) &&
             result.add(noise(size, size, seed + 3));
    } else {
        set_error(error, "未知预设: " + preset + "（可用: " + preset_names() + "）");
        return false;
    }

    if (!ok || !result.valid()) {
        set_error(error, "生成目标图失败");
        return false;
    }
    out = std::move(result);
    return true;
}

// ---------------------------------------------------------------- 预览拼图

Image make_contact_sheet(const TargetSet& set, int gap) {
    if (set.count() == 0) return Image();

    const int n = static_cast<int>(set.count());
    const int w = set.width();
    const int h = set.height();
    const int sheet_w = n * w + (n - 1) * gap;

    Image sheet(sheet_w, h, 1, 32);  // 深灰背景，便于看清每个视图的边界
    for (int k = 0; k < n; ++k) {
        const Image& view = set.view(static_cast<size_t>(k));
        const int ox = k * (w + gap);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                sheet.set(ox + x, y, view.get(x, y));
            }
        }
    }
    return sheet;
}

}  // namespace shadow::gen
