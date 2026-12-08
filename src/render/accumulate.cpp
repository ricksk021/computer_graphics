#include "render/accumulate.h"

#include <GL/glew.h>

#include <cstdio>

namespace shadow {
namespace {

constexpr const char* kVertex = R"(#version 330 core
out vec2 vUV;
void main() {
    // 用 gl_VertexID 生成全屏三角形，不需要顶点缓冲
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kFragment = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uPrev;
uniform sampler2D uCur;
uniform float uWeight;   // 新样本权重 = 1/(n+1)

void main() {
    vec3 prev = texture(uPrev, vUV).rgb;
    vec3 cur  = texture(uCur,  vUV).rgb;
    FragColor = vec4(mix(prev, cur, uWeight), 1.0);
}
)";

unsigned int compile(unsigned int type, const char* src, std::string* error) {
    const unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[1024] = {0};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        if (error) *error = std::string("累积着色器编译失败: ") + log;
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

}  // namespace

Accumulator::~Accumulator() { destroy(); }

bool Accumulator::init(int width, int height, std::string* error) {
    destroy();
    if (width <= 0 || height <= 0) {
        if (error) *error = "累积缓冲尺寸非法";
        return false;
    }
    width_ = width;
    height_ = height;

    glGenTextures(2, textures_);
    glGenFramebuffers(2, fbos_);
    for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, textures_[i]);
        // 必须用浮点：8 位缓冲在多次平均时会因量化产生漂移
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        glBindFramebuffer(GL_FRAMEBUFFER, fbos_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures_[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            if (error) *error = "累积缓冲帧缓冲不完整";
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            destroy();
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    const unsigned int vs = compile(GL_VERTEX_SHADER, kVertex, error);
    if (vs == 0) {
        destroy();
        return false;
    }
    const unsigned int fs = compile(GL_FRAGMENT_SHADER, kFragment, error);
    if (fs == 0) {
        glDeleteShader(vs);
        destroy();
        return false;
    }
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    int linked = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (linked == 0) {
        char log[1024] = {0};
        glGetProgramInfoLog(program_, sizeof(log), nullptr, log);
        if (error) *error = std::string("累积着色器链接失败: ") + log;
        destroy();
        return false;
    }

    glGenVertexArrays(1, &vao_);
    samples_ = 0;
    current_ = 0;
    return true;
}

void Accumulator::destroy() {
    if (vao_ != 0) {
        glDeleteVertexArrays(1, &vao_);
        vao_ = 0;
    }
    if (program_ != 0) {
        glDeleteProgram(program_);
        program_ = 0;
    }
    if (fbos_[0] != 0 || fbos_[1] != 0) {
        glDeleteFramebuffers(2, fbos_);
        fbos_[0] = fbos_[1] = 0;
    }
    if (textures_[0] != 0 || textures_[1] != 0) {
        glDeleteTextures(2, textures_);
        textures_[0] = textures_[1] = 0;
    }
    width_ = height_ = 0;
    samples_ = 0;
    current_ = 0;
}

void Accumulator::add(unsigned int source_texture, int width, int height) {
    if (program_ == 0 || source_texture == 0) return;
    if (width != width_ || height != height_) return;

    const int dst = 1 - current_;

    if (samples_ == 0) {
        // 第一个样本：直接拷贝，避免和上一轮的残留混合
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);  // 由调用方保证源是纹理，走 blit 不方便
        glBindFramebuffer(GL_FRAMEBUFFER, fbos_[dst]);
        glViewport(0, 0, width_, height_);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(program_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, source_texture);
        glUniform1i(glGetUniformLocation(program_, "uCur"), 0);
        glActiveTexture(GL_TEXTURE1);
        // 第一个样本让 prev 等于 cur，权重取 1 得到 cur 本身
        glBindTexture(GL_TEXTURE_2D, source_texture);
        glUniform1i(glGetUniformLocation(program_, "uPrev"), 1);
        glUniform1f(glGetUniformLocation(program_, "uWeight"), 1.0f);
        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glActiveTexture(GL_TEXTURE0);
        glUseProgram(0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        samples_ = 1;
        current_ = dst;
        return;
    }

    const float weight = 1.0f / static_cast<float>(samples_ + 1);
    glBindFramebuffer(GL_FRAMEBUFFER, fbos_[dst]);
    glViewport(0, 0, width_, height_);
    glUseProgram(program_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures_[current_]);
    glUniform1i(glGetUniformLocation(program_, "uPrev"), 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, source_texture);
    glUniform1i(glGetUniformLocation(program_, "uCur"), 1);
    glUniform1f(glGetUniformLocation(program_, "uWeight"), weight);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    ++samples_;
    current_ = dst;
}

}  // namespace shadow
