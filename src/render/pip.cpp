#include "render/pip.h"

#include <GL/glew.h>

#include "render/voxel_renderer.h"

namespace shadow {

PictureInPicture::~PictureInPicture() { destroy(); }

bool PictureInPicture::init(int thumb_size, std::string* error) {
    destroy();
    if (thumb_size <= 0) {
        if (error) *error = "画中画尺寸非法";
        return false;
    }

    thumb_size_ = thumb_size;
    const int width = thumb_size_ * 3;
    const int height = thumb_size_;

    glGenFramebuffers(1, &fbo_);
    glGenTextures(1, &texture_);
    if (fbo_ == 0 || texture_ == 0) {
        if (error) *error = "创建画中画帧缓冲失败";
        return false;
    }

    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
    const unsigned int status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        if (error) *error = "画中画帧缓冲不完整";
        destroy();
        return false;
    }
    return true;
}

void PictureInPicture::destroy() {
    if (fbo_ != 0) {
        glDeleteFramebuffers(1, &fbo_);
        fbo_ = 0;
    }
    if (texture_ != 0) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    thumb_size_ = 0;
}

void PictureInPicture::render(VoxelRenderer& renderer) {
    if (fbo_ == 0 || thumb_size_ <= 0) return;

    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    for (int axis = 0; axis < 3; ++axis) {
        // 每格独立视口；render_shadow 会减去视口原点，所以每格内部的像素中心
        // 与"视角②"在 S×S 下渲染时完全一致。
        glViewport(axis * thumb_size_, 0, thumb_size_, thumb_size_);
        renderer.render_shadow(axis, thumb_size_, thumb_size_, /*binary=*/false, nullptr,
                               axis * thumb_size_, 0);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

}  // namespace shadow
