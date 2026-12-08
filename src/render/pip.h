// 画中画（视角④）：把三面墙的正视影子渲染成一张横向图集，
// 供 UI 在三个角落小窗里显示。
//
// 关键点：小窗内容与"切到视角②"看到的必须完全一致，所以两者调用的是
// 同一个 render_shadow()，只是渲染到的目标尺寸不同——图集里每格是 S×S，
// 视角② 也是 S×S 时逐像素相同（有 --verify-pip 专门验证这一点）。
#pragma once

#include "render/gl_app.h"

#include <string>

namespace shadow {

class VoxelRenderer;

class PictureInPicture {
public:
    PictureInPicture() = default;
    ~PictureInPicture();

    PictureInPicture(const PictureInPicture&) = delete;
    PictureInPicture& operator=(const PictureInPicture&) = delete;

    bool init(int thumb_size, std::string* error);
    void destroy();

    // 把 0/1/2 三个视图的影子渲染进图集（横向 3 格）
    void render(VoxelRenderer& renderer);

    unsigned int texture() const { return texture_; }
    unsigned int fbo() const { return fbo_; }
    int thumb_size() const { return thumb_size_; }

private:
    unsigned int fbo_ = 0;
    unsigned int texture_ = 0;
    int thumb_size_ = 0;
};

}  // namespace shadow
