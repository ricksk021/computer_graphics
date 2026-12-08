// OpenGL 基础设施封装：窗口/上下文、全屏三角形、着色器程序、离屏 FBO。
//
// 设计原则：这一层只负责"把 GL 跑起来"，不掺任何业务逻辑。
// 体素、相机、灯光都在上层，这样以后要换渲染策略时这一层不用动。
//
// 注意头文件里刻意不包含 GL 头文件（GLFW_INCLUDE_NONE），
// GL 函数由使用方先 include <GL/glew.h> 后再用，避免不同编译单元里
// glew.h 与 gl.h 的包含顺序问题。
#pragma once

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <string>

namespace shadow {

// 用一个覆盖整个视口的三角形代替四边形：少一个顶点、且不需要索引
class FullscreenTriangle {
public:
    FullscreenTriangle() = default;
    ~FullscreenTriangle();

    FullscreenTriangle(const FullscreenTriangle&) = delete;
    FullscreenTriangle& operator=(const FullscreenTriangle&) = delete;

    bool init(std::string* error);
    void destroy();
    void draw() const;

private:
    unsigned int vao_ = 0;
    unsigned int vbo_ = 0;
};

class ShaderProgram {
public:
    ShaderProgram() = default;
    ~ShaderProgram();

    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;

    bool build(const char* vertex_source, const char* fragment_source, std::string* error);
    void destroy();
    void use() const;

    // 返回 uniform 位置；不存在时返回 -1（调用方应容忍，便于逐级加功能）
    int uniform(const char* name) const;

    unsigned int id() const { return id_; }

private:
    unsigned int id_ = 0;
};

// 单颜色附件的离屏渲染目标。渐进累积（S4.3）会用到它的纹理。
class Framebuffer {
public:
    Framebuffer() = default;
    ~Framebuffer();

    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;

    bool init(int width, int height, std::string* error);
    void destroy();
    void bind() const;
    static void unbind();

    unsigned int id() const { return fbo_; }
    unsigned int texture() const { return texture_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    unsigned int fbo_ = 0;
    unsigned int texture_ = 0;
    int width_ = 0;
    int height_ = 0;
};

class GlApp {
public:
    struct Config {
        int width = 1280;
        int height = 720;
        const char* title = "光影雕塑";
        bool visible = true;
        int swap_interval = 1;  // 1 = 垂直同步
    };

    GlApp() = default;
    ~GlApp();

    GlApp(const GlApp&) = delete;
    GlApp& operator=(const GlApp&) = delete;

    // 创建窗口与 GL 3.3 Core 上下文，并初始化 GLEW。
    // 若环境变量 FORCE_X11=1，会强制切换 GLFW 到 X11 后端
    // （WSLg 默认走 Wayland，而 GLEW 只支持 GLX）。
    bool init(const Config& config, std::string* error);
    void shutdown();

    bool should_close() const;
    void poll();
    void swap();

    void framebuffer_size(int& width, int& height) const;

    const char* gl_version() const;
    const char* gl_renderer() const;

    // 供上层安装自己的输入回调（键盘/鼠标）
    GLFWwindow* window() const { return window_; }

private:
    GLFWwindow* window_ = nullptr;
    bool glfw_ready_ = false;
};

}  // namespace shadow
