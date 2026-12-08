#include "render/post_process.h"

#include <GL/glew.h>

#include <algorithm>
#include <vector>

namespace shadow {
namespace {

// 全屏三角形 + 传递 UV（后处理需要按像素采样纹理）
constexpr const char* kVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPos;
out vec2 vUV;
void main() {
    vUV = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// 亮度提取：只留下比阈值亮的部分
constexpr const char* kBrightShader = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D uScene;
uniform float uThreshold;

void main() {
    vec3 c = texture(uScene, vUV).rgb;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    // smoothstep 而不是硬阈值，避免泛光的边界出现突变
    float w = smoothstep(uThreshold, uThreshold * 1.6 + 1e-4, l);
    FragColor = vec4(c * w, 1.0);
}
)";

// 可分离高斯模糊（9 抽头，两趟）
constexpr const char* kBlurShader = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D uSrc;
uniform vec2 uDir;     // (1,0) 或 (0,1)
uniform vec2 uTexel;   // 1/尺寸

void main() {
    vec3 sum = texture(uSrc, vUV).rgb * 0.2270270270;
    vec2 d1 = uDir * uTexel * 1.3846153846;
    vec2 d2 = uDir * uTexel * 3.2307692308;
    sum += (texture(uSrc, vUV + d1).rgb + texture(uSrc, vUV - d1).rgb) * 0.3162162162;
    sum += (texture(uSrc, vUV + d2).rgb + texture(uSrc, vUV - d2).rgb) * 0.0702702703;
    FragColor = vec4(sum, 1.0);
}
)";

// 合成：场景 + 泛光 → 色调映射 → 渐晕
constexpr const char* kCompositeShader = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform float uExposure;
uniform float uBloomStrength;
uniform float uVignette;
uniform int   uTonemap;

// ACES filmic 近似（Narkowicz 2015）：高光平滑滚降到 1，不会硬切成死白
vec3 aces_filmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 color = texture(uScene, vUV).rgb * uExposure;
    color += texture(uBloom, vUV).rgb * uBloomStrength;

    if (uTonemap == 1) {
        color = aces_filmic(color);
    } else {
        color = clamp(color, 0.0, 1.0);  // 关掉色调映射：直接截断，高光会过曝
    }

    // 渐晕：越靠画面边缘越暗
    vec2 d = vUV - 0.5;
    float vig = 1.0 - uVignette * dot(d, d) * 2.2;
    color *= clamp(vig, 0.0, 1.0);

    FragColor = vec4(color, 1.0);
}
)";

unsigned int create_color_target(int width, int height, unsigned int& fbo, std::string* error) {
    glGenFramebuffers(1, &fbo);
    unsigned int texture = 0;
    glGenTextures(1, &texture);
    if (fbo == 0 || texture == 0) {
        if (error) *error = "创建后处理帧缓冲失败";
        return 0;
    }

    glBindTexture(GL_TEXTURE_2D, texture);
    // RGBA16F：保留超过 1 的亮度，泛光才有东西可取
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    const unsigned int status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        if (error) *error = "后处理帧缓冲不完整";
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &texture);
        fbo = 0;
        return 0;
    }
    return texture;
}

}  // namespace

PostProcess::~PostProcess() { destroy(); }

bool PostProcess::init(int width, int height, std::string* error) {
    if (!triangle_.init(error)) return false;
    if (!bright_program_.build(kVertexShader, kBrightShader, error)) return false;
    if (!blur_program_.build(kVertexShader, kBlurShader, error)) return false;
    if (!composite_program_.build(kVertexShader, kCompositeShader, error)) return false;
    return create_targets(width, height, error);
}

bool PostProcess::create_targets(int width, int height, std::string* error) {
    if (scene_fbo_ != 0) {
        glDeleteFramebuffers(1, &scene_fbo_);
        scene_fbo_ = 0;
    }
    if (scene_texture_ != 0) {
        glDeleteTextures(1, &scene_texture_);
        scene_texture_ = 0;
    }
    if (bright_fbo_ != 0) {
        glDeleteFramebuffers(1, &bright_fbo_);
        bright_fbo_ = 0;
    }
    if (bright_texture_ != 0) {
        glDeleteTextures(1, &bright_texture_);
        bright_texture_ = 0;
    }
    for (int i = 0; i < 2; ++i) {
        if (blur_fbo_[i] != 0) {
            glDeleteFramebuffers(1, &blur_fbo_[i]);
            blur_fbo_[i] = 0;
        }
        if (blur_texture_[i] != 0) {
            glDeleteTextures(1, &blur_texture_[i]);
            blur_texture_[i] = 0;
        }
    }

    width_ = std::max(1, width);
    height_ = std::max(1, height);
    blur_width_ = std::max(1, width_ / 2);
    blur_height_ = std::max(1, height_ / 2);

    scene_texture_ = create_color_target(width_, height_, scene_fbo_, error);
    if (scene_texture_ == 0) return false;

    bright_texture_ = create_color_target(blur_width_, blur_height_, bright_fbo_, error);
    if (bright_texture_ == 0) return false;

    for (int i = 0; i < 2; ++i) {
        blur_texture_[i] = create_color_target(blur_width_, blur_height_, blur_fbo_[i], error);
        if (blur_texture_[i] == 0) return false;
    }
    return true;
}

void PostProcess::destroy() {
    triangle_.destroy();
    bright_program_.destroy();
    blur_program_.destroy();
    composite_program_.destroy();

    if (scene_fbo_ != 0) glDeleteFramebuffers(1, &scene_fbo_);
    if (scene_texture_ != 0) glDeleteTextures(1, &scene_texture_);
    if (bright_fbo_ != 0) glDeleteFramebuffers(1, &bright_fbo_);
    if (bright_texture_ != 0) glDeleteTextures(1, &bright_texture_);
    for (int i = 0; i < 2; ++i) {
        if (blur_fbo_[i] != 0) glDeleteFramebuffers(1, &blur_fbo_[i]);
        if (blur_texture_[i] != 0) glDeleteTextures(1, &blur_texture_[i]);
    }
    scene_fbo_ = scene_texture_ = 0;
    bright_fbo_ = bright_texture_ = 0;
    blur_fbo_[0] = blur_fbo_[1] = 0;
    blur_texture_[0] = blur_texture_[1] = 0;
    width_ = height_ = 0;
}

void PostProcess::bind_scene() {
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo_);
}

void PostProcess::prepare(int width, int height) {
    if (width != width_ || height != height_) {
        std::string error;
        create_targets(width, height, &error);
    }
}

void PostProcess::apply(int width, int height, const Settings& settings,
                        unsigned int source_texture) {
    if (width != width_ || height != height_) {
        std::string error;
        if (!create_targets(width, height, &error)) return;
    }

    const unsigned int scene_tex = (source_texture != 0) ? source_texture : scene_texture_;

    // 记住调用方绑定的帧缓冲：中间的提取与模糊会切换绑定，合成时必须还回去，
    // 否则结果会画进模糊缓冲里、屏幕一片漆黑。
    GLint caller_fbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &caller_fbo);

    // 1) 亮度提取（半分辨率）
    glBindFramebuffer(GL_FRAMEBUFFER, bright_fbo_);
    glViewport(0, 0, blur_width_, blur_height_);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    bright_program_.use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scene_tex);
    glUniform1i(bright_program_.uniform("uScene"), 0);
    glUniform1f(bright_program_.uniform("uThreshold"), settings.bloom_threshold);
    triangle_.draw();

    // 2) 两轮可分离模糊（水平 + 垂直）
    blur_program_.use();
    glUniform2f(blur_program_.uniform("uTexel"), 1.0f / static_cast<float>(blur_width_),
                1.0f / static_cast<float>(blur_height_));
    glUniform1i(blur_program_.uniform("uSrc"), 0);

    unsigned int src = bright_texture_;
    const int iterations = 2;
    for (int k = 0; k < iterations; ++k) {
        // 水平
        glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_[0]);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindTexture(GL_TEXTURE_2D, src);
        glUniform2f(blur_program_.uniform("uDir"), 1.0f, 0.0f);
        triangle_.draw();

        // 垂直
        glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_[1]);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindTexture(GL_TEXTURE_2D, blur_texture_[0]);
        glUniform2f(blur_program_.uniform("uDir"), 0.0f, 1.0f);
        triangle_.draw();

        src = blur_texture_[1];
    }

    // 3) 合成到调用方的帧缓冲
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned int>(caller_fbo));
    glViewport(0, 0, width, height);
    composite_program_.use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scene_tex);
    glUniform1i(composite_program_.uniform("uScene"), 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, src);
    glUniform1i(composite_program_.uniform("uBloom"), 1);
    glUniform1f(composite_program_.uniform("uExposure"), settings.exposure);
    glUniform1f(composite_program_.uniform("uBloomStrength"), settings.bloom_strength);
    glUniform1f(composite_program_.uniform("uVignette"), settings.vignette);
    glUniform1i(composite_program_.uniform("uTonemap"), settings.tonemap ? 1 : 0);
    triangle_.draw();
}

}  // namespace shadow
