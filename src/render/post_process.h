// 后处理：HDR 场景 → 亮度提取 → 模糊 → 合成（ACES 色调映射 + 泛光 + 渐晕）。
//
// 为什么场景要先渲到浮点缓冲：泛光需要"比 1 更亮"的信息。如果场景直接渲到
// 8 位缓冲，超过 1 的亮度在写入时就被截断，之后再提亮部就只剩纯白，泛光会
// 变成一层均匀的灰雾。
#pragma once

#include "render/gl_app.h"

#include <string>

namespace shadow {

class PostProcess {
public:
    struct Settings {
        float exposure = 1.0f;
        float bloom_strength = 0.55f;
        // 阈值要贴着场景的实际亮度范围：本场景墙面在 0.88 左右，取 0.85 的话
        // smoothstep 权重只有 0.01，几乎提取不到东西，泛光看起来像没开。
        float bloom_threshold = 0.55f;
        bool tonemap = true;
        float vignette = 0.35f;
    };

    PostProcess() = default;
    ~PostProcess();

    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    bool init(int width, int height, std::string* error);
    void destroy();

    // 场景应当渲染到这个缓冲里（它保存的是 HDR 结果）
    void bind_scene();
    // 在渲染场景**之前**调用，保证内部缓冲已是目标尺寸。
    // apply() 内部也会检查并重建，但那是渲染之后——若尺寸刚变过，
    // 场景纹理会被销毁重建，刚渲染的内容就丢了（表现为全黑）。
    void prepare(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }

    // 把 HDR 场景 + 泛光合成后，输出到**当前绑定的帧缓冲**
    // source_texture = 0 时用内部的场景纹理；传入渐进累积的结果时走它
    void apply(int width, int height, const Settings& settings, unsigned int source_texture = 0);

    // 场景（HDR）纹理，供渐进累积读取
    unsigned int scene_texture() const { return scene_texture_; }

private:
    bool create_targets(int width, int height, std::string* error);

    FullscreenTriangle triangle_;

    ShaderProgram bright_program_;
    ShaderProgram blur_program_;
    ShaderProgram composite_program_;

    unsigned int scene_fbo_ = 0;
    unsigned int scene_texture_ = 0;

    unsigned int bright_fbo_ = 0;
    unsigned int bright_texture_ = 0;

    // 模糊用的乒乓缓冲（半分辨率）
    unsigned int blur_fbo_[2] = {0, 0};
    unsigned int blur_texture_[2] = {0, 0};

    int width_ = 0;
    int height_ = 0;
    int blur_width_ = 0;
    int blur_height_ = 0;
};

}  // namespace shadow
