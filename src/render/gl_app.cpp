#include "render/gl_app.h"

#include <GL/glew.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace shadow {
namespace {

void glfw_error_callback(int code, const char* description) {
    std::fprintf(stderr, "GLFW 错误 %d: %s\n", code, description ? description : "(无描述)");
}

void key_callback(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    }
}

unsigned int compile_shader(unsigned int type, const char* source, std::string* error) {
    const unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        int length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(static_cast<size_t>(length > 1 ? length : 1), '\0');
        glGetShaderInfoLog(shader, length, nullptr, log.data());
        if (error) *error = std::string("着色器编译失败: ") + log.data();
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

}  // namespace

// ---------------------------------------------------------------- FullscreenTriangle

FullscreenTriangle::~FullscreenTriangle() { destroy(); }

bool FullscreenTriangle::init(std::string* error) {
    // 三个顶点覆盖 [-1,1]^2，不需要索引
    const float vertices[] = {
        -1.0f, -1.0f,  //
        3.0f,  -1.0f,  //
        -1.0f, 3.0f,   //
    };

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    if (vao_ == 0 || vbo_ == 0) {
        if (error) *error = "创建 VAO/VBO 失败";
        return false;
    }

    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);

    return true;
}

void FullscreenTriangle::destroy() {
    if (vbo_ != 0) {
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }
    if (vao_ != 0) {
        glDeleteVertexArrays(1, &vao_);
        vao_ = 0;
    }
}

void FullscreenTriangle::draw() const {
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

// ---------------------------------------------------------------- ShaderProgram

ShaderProgram::~ShaderProgram() { destroy(); }

bool ShaderProgram::build(const char* vertex_source, const char* fragment_source,
                          std::string* error) {
    destroy();

    const unsigned int vs = compile_shader(GL_VERTEX_SHADER, vertex_source, error);
    if (vs == 0) return false;
    const unsigned int fs = compile_shader(GL_FRAGMENT_SHADER, fragment_source, error);
    if (fs == 0) {
        glDeleteShader(vs);
        return false;
    }

    id_ = glCreateProgram();
    glAttachShader(id_, vs);
    glAttachShader(id_, fs);
    glBindAttribLocation(id_, 0, "aPos");
    glLinkProgram(id_);

    glDeleteShader(vs);
    glDeleteShader(fs);

    int ok = 0;
    glGetProgramiv(id_, GL_LINK_STATUS, &ok);
    if (!ok) {
        int length = 0;
        glGetProgramiv(id_, GL_INFO_LOG_LENGTH, &length);
        std::vector<char> log(static_cast<size_t>(length > 1 ? length : 1), '\0');
        glGetProgramInfoLog(id_, length, nullptr, log.data());
        if (error) *error = std::string("着色器链接失败: ") + log.data();
        glDeleteProgram(id_);
        id_ = 0;
        return false;
    }
    return true;
}

void ShaderProgram::destroy() {
    if (id_ != 0) {
        glDeleteProgram(id_);
        id_ = 0;
    }
}

void ShaderProgram::use() const { glUseProgram(id_); }

int ShaderProgram::uniform(const char* name) const { return glGetUniformLocation(id_, name); }

// ---------------------------------------------------------------- Framebuffer

Framebuffer::~Framebuffer() { destroy(); }

bool Framebuffer::init(int width, int height, std::string* error) {
    destroy();
    if (width <= 0 || height <= 0) {
        if (error) *error = "FBO 尺寸非法";
        return false;
    }

    glGenFramebuffers(1, &fbo_);
    glGenTextures(1, &texture_);
    if (fbo_ == 0 || texture_ == 0) {
        if (error) *error = "创建 FBO/纹理失败";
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
        if (error) *error = "FBO 不完整，状态码 " + std::to_string(status);
        destroy();
        return false;
    }

    width_ = width;
    height_ = height;
    return true;
}

void Framebuffer::destroy() {
    if (fbo_ != 0) {
        glDeleteFramebuffers(1, &fbo_);
        fbo_ = 0;
    }
    if (texture_ != 0) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    width_ = 0;
    height_ = 0;
}

void Framebuffer::bind() const { glBindFramebuffer(GL_FRAMEBUFFER, fbo_); }

void Framebuffer::unbind() { glBindFramebuffer(GL_FRAMEBUFFER, 0); }

// ---------------------------------------------------------------- GlApp

GlApp::~GlApp() { shutdown(); }

bool GlApp::init(const Config& config, std::string* error) {
    glfwSetErrorCallback(glfw_error_callback);

    // WSLg 默认让 GLFW 走 Wayland 后端（EGL 上下文），而 GLEW 只支持 GLX，
    // 结果是 glewInit 返回 4。这里按环境变量强制切到 X11。
    const char* force_x11 = std::getenv("FORCE_X11");
    if (force_x11 != nullptr && force_x11[0] == '1') {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    }

    if (!glfwInit()) {
        if (error) *error = "glfwInit 失败";
        return false;
    }
    glfw_ready_ = true;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, config.visible ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_SAMPLES, 0);  // 我们自己做抗锯齿（时间累积）

    window_ = glfwCreateWindow(config.width, config.height, config.title, nullptr, nullptr);
    if (window_ == nullptr) {
        const char* description = nullptr;
        glfwGetError(&description);
        if (error) *error = std::string("创建窗口失败: ") + (description ? description : "");
        shutdown();
        return false;
    }

    glfwMakeContextCurrent(window_);
    glfwSwapInterval(config.swap_interval);
    glfwSetKeyCallback(window_, key_callback);

    glewExperimental = GL_TRUE;
    const GLenum status = glewInit();
    if (status != GLEW_OK) {
        if (error) {
            *error = std::string("GLEW 初始化失败（错误码 ") +
                     std::to_string(static_cast<int>(status)) +
                     "）：若是 4，说明 GLFW 走了 Wayland 后端，请设置 FORCE_X11=1";
        }
        shutdown();
        return false;
    }

    // GLEW 初始化过程中可能留下一个 INVALID_ENUM，清掉以免干扰后续错误检查
    while (glGetError() != GL_NO_ERROR) {
    }

    return true;
}

void GlApp::shutdown() {
    if (window_ != nullptr) {
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    if (glfw_ready_) {
        glfwTerminate();
        glfw_ready_ = false;
    }
}

bool GlApp::should_close() const {
    return window_ == nullptr || glfwWindowShouldClose(window_) != 0;
}

void GlApp::poll() { glfwPollEvents(); }

void GlApp::swap() {
    if (window_ != nullptr) glfwSwapBuffers(window_);
}

void GlApp::framebuffer_size(int& width, int& height) const {
    width = 0;
    height = 0;
    if (window_ != nullptr) glfwGetFramebufferSize(window_, &width, &height);
}

const char* GlApp::gl_version() const {
    const GLubyte* value = glGetString(GL_VERSION);
    return value != nullptr ? reinterpret_cast<const char*>(value) : "(未知)";
}

const char* GlApp::gl_renderer() const {
    const GLubyte* value = glGetString(GL_RENDERER);
    return value != nullptr ? reinterpret_cast<const char*>(value) : "(未知)";
}

}  // namespace shadow
