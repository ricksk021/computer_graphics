// ---------------------------------------------------------------------------
// GL 探针：用与正式程序完全相同的技术栈（GLFW + GLEW + 3D 纹理 + FBO + GLSL）
// 验证环境是否真的可用。之所以不直接用 glxinfo，是因为它走的是纯 GLX 路径，
// 测不出「GLFW 选了 Wayland 后端导致 GLEW 失败」这个真实故障。
//
// 输出为 key=value 形式，由 tools/verify_env.sh 解析。
// 退出码：0 全部通过；非 0 表示具体哪一环失败。
// ---------------------------------------------------------------------------
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const char* kVs = R"(#version 330 core
layout(location = 0) in vec2 aPos;
void main() { gl_Position = vec4(aPos, 0.0, 1.0); }
)";

static const char* kFs = R"(#version 330 core
out vec4 FragColor;
uniform sampler3D uGrid;
void main() { FragColor = vec4(texture(uGrid, vec3(0.5)).rrr, 1.0); }
)";

static GLuint compile(GLenum type, const char* src, GLint* okOut) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (okOut) *okOut = ok;
    if (!ok) {
        char log[2048] = {0};
        glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        std::fprintf(stderr, "shader: %s\n", log);
    }
    return s;
}

int main() {
    // FORCE_X11=1 时必须显式切 X11 后端，否则 WSLg 会选 Wayland -> GLEW 失败
    const char* fx = std::getenv("FORCE_X11");
    if (fx && fx[0] == '1') {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    }

    if (!glfwInit()) {
        std::fprintf(stderr, "glfwInit 失败\n");
        return 2;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

    GLFWwindow* win = glfwCreateWindow(320, 200, "gl_probe", nullptr, nullptr);
    if (!win) {
        const char* desc = nullptr;
        const int err = glfwGetError(&desc);
        std::fprintf(stderr, "glfwCreateWindow 失败 0x%x %s\n", err, desc ? desc : "");
        glfwTerminate();
        return 3;
    }
    glfwMakeContextCurrent(win);

    glewExperimental = GL_TRUE;
    const GLenum ge = glewInit();
    if (ge != GLEW_OK) {
        std::fprintf(stderr, "glewInit 失败: %d %s\n", (int)ge, glewGetErrorString(ge));
        glfwTerminate();
        return 4;
    }
    while (glGetError() != GL_NO_ERROR) {}

    const char* ver = (const char*)glGetString(GL_VERSION);
    const char* ren = (const char*)glGetString(GL_RENDERER);
    const char* ven = (const char*)glGetString(GL_VENDOR);
    const char* glsl = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    std::printf("GL_VERSION=%s\n", ver ? ver : "?");
    std::printf("GL_RENDERER=%s\n", ren ? ren : "?");
    std::printf("GL_VENDOR=%s\n", ven ? ven : "?");
    std::printf("GLSL_VERSION=%s\n", glsl ? glsl : "?");

    GLint max3d = 0;
    glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &max3d);
    std::printf("MAX_3D_TEXTURE_SIZE=%d\n", max3d);

    // 3D 纹理：正式程序的体素数据全靠它，必须能建
    std::vector<unsigned char> data(64 * 64 * 64, 0);
    data[0] = 255;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_3D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, 64, 64, 64, 0, GL_RED, GL_UNSIGNED_BYTE, data.data());
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    const GLenum e3d = glGetError();
    std::printf("TEXTURE_3D=%s\n", e3d == GL_NO_ERROR ? "ok" : "error");

    // FBO：渐进累积要用离屏渲染
    GLuint fbo = 0, color = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(1, &color);
    glBindTexture(GL_TEXTURE_2D, color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    const GLenum fboStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    std::printf("FBO=%s\n", fboStatus == GL_FRAMEBUFFER_COMPLETE ? "ok" : "incomplete");

    // GLSL 编译：d3d12 后端有自己的编译器，必须实测
    GLint okVs = 0, okFs = 0, okLink = 0;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, compile(GL_VERTEX_SHADER, kVs, &okVs));
    glAttachShader(prog, compile(GL_FRAGMENT_SHADER, kFs, &okFs));
    glBindAttribLocation(prog, 0, "aPos");
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &okLink);
    std::printf("SHADER=%s\n", (okVs && okFs && okLink) ? "ok" : "failed");

    const bool good = (e3d == GL_NO_ERROR) && (fboStatus == GL_FRAMEBUFFER_COMPLETE) &&
                      okVs && okFs && okLink && max3d >= 128;

    glfwDestroyWindow(win);
    glfwTerminate();
    return good ? 0 : 5;
}
