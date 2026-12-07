#include "core/png.h"

// stb 是第三方代码，用系统头文件的告警策略编译会刷出大量无关警告。
// 这里只在包含它的范围内屏蔽，出去立刻恢复。
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif

#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <vector>

namespace shadow {

bool save_png(const std::string& path, const Image& img) {
    if (!img.valid()) return false;
    const int comp = img.channels();
    const int stride = img.width() * comp;
    return stbi_write_png(path.c_str(), img.width(), img.height(), comp, img.data(), stride) != 0;
}

bool load_png(const std::string& path, Image& out, int want_channels) {
    if (want_channels != 1 && want_channels != 3) return false;

    int w = 0;
    int h = 0;
    int n = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &n, want_channels);
    if (!pixels) return false;

    Image result(w, h, want_channels, 0);
    if (!result.valid()) {
        stbi_image_free(pixels);
        return false;
    }
    result.bytes().assign(pixels, pixels + static_cast<size_t>(w) * h * want_channels);
    stbi_image_free(pixels);

    out = std::move(result);
    return true;
}

}  // namespace shadow
