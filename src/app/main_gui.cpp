// 图形界面：实时体素渲染与交互。
//
// S2.1 阶段：只验证 GL 链路是否真的通了——窗口、上下文、全屏三角形、
// 着色器、离屏 FBO、以及 FBO → 屏幕的 blit。
// 体素渲染本身在 S2.2 接入。
#include <GL/glew.h>

#include "core/image.h"
#include "core/png.h"
#include "core/version.h"
#include "render/gl_app.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr const char* kVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPos;
out vec2 vUV;
void main() {
    vUV = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

constexpr const char* kFragmentShader = R"(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform vec2 uRes;

void main() {
    // 纵向渐变：底部冷色、顶部暖色（与后续的灯影戏美术方向一致）
    vec3 col = mix(vec3(0.045, 0.050, 0.075), vec3(0.32, 0.24, 0.15), vUV.y);

    // 中心亮斑：证明逐像素计算确实在执行，而不是一张贴图
    vec2 d = vUV - vec2(0.5, 0.45);
    col += 0.30 * exp(-9.0 * dot(d, d)) * vec3(1.0, 0.94, 0.80);

    // 细网格：便于肉眼确认分辨率
    vec2 grid = abs(fract(vUV * 16.0) - 0.5);
    float line = smoothstep(0.48, 0.50, max(grid.x, grid.y));
    col += 0.02 * line;

    FragColor = vec4(col, 1.0);
}
)";

void print_usage() {
    shadow::print_banner("shadow_studio", "实时体素渲染与交互（图形界面）");
    std::printf("用法:\n");
    std::printf("  shadow_studio [选项] [体素文件]\n\n");
    std::printf("选项:\n");
    std::printf("  --width <整数>   窗口宽度（默认 1280）\n");
    std::printf("  --height <整数>  窗口高度（默认 720）\n");
    std::printf("  --frames <整数>  渲染指定帧数后自动退出（用于自动化检查）\n");
    std::printf("  --screenshot <文件>  渲染 2 帧后从离屏缓冲读回像素存成 PNG\n");
    std::printf("  --direct         跳过离屏 FBO，直接画到窗口（排查呈现问题用）\n");
    std::printf("  -h, --help       显示本帮助\n");
    std::printf("  -v, --version    显示版本信息\n\n");
    std::printf("当前为 S2.1 骨架版本：全屏着色器 + 离屏 FBO，体素渲染在 S2.2 接入。\n");
    std::printf("按 ESC 或关闭窗口退出。\n");
}

bool parse_int(const std::string& text, int& out) {
    try {
        size_t used = 0;
        const int value = std::stoi(text, &used);
        if (used != text.size()) return false;
        out = value;
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace

int main(int argc, char** argv) {
    int width = 1280;
    int height = 720;
    int frames = 0;  // 0 = 一直跑到用户关闭
    bool direct_mode = false;
    std::string screenshot_path;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::printf("shadow_studio %s (%s)\n", shadow::version(), shadow::build_info().c_str());
            return 0;
        }
        if (arg == "--screenshot") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --screenshot 缺少文件路径\n");
                return 2;
            }
            screenshot_path = argv[++i];
            if (frames <= 0) frames = 2;  // 截图模式下渲染两帧即可
            continue;
        }
        if (arg == "--direct") {
            direct_mode = true;
            continue;
        }
        if (arg == "--width" || arg == "--height" || arg == "--frames") {            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            int value = 0;
            if (!parse_int(argv[++i], value) || value < 0) {
                std::fprintf(stderr, "错误: %s 取值非法\n", arg.c_str());
                return 2;
            }
            if (arg == "--width") {
                width = value;
            } else if (arg == "--height") {
                height = value;
            } else {
                frames = value;
            }
            continue;
        }
        std::fprintf(stderr, "错误: 未知参数 %s（试试 --help）\n", arg.c_str());
        return 2;
    }

    if (width <= 0 || height <= 0) {
        std::fprintf(stderr, "错误: 窗口尺寸必须为正\n");
        return 2;
    }

    shadow::print_banner("shadow_studio", "实时体素渲染与交互（图形界面）");

    shadow::GlApp app;
    shadow::GlApp::Config config;
    config.width = width;
    config.height = height;
    // 标题只用 ASCII：WSLg 的窗口管理器读取的是 Latin-1 的 WM_NAME，
    // 中文会显示成乱码（实测变成"囧囧囧囧"）。中文信息放在终端输出里。
    config.title = "Shadow Sculpture";

    std::string error;
    if (!app.init(config, &error)) {
        std::fprintf(stderr, "初始化失败: %s\n", error.c_str());
        return 1;
    }

    std::printf("GL_VERSION  : %s\n", app.gl_version());
    std::printf("GL_RENDERER : %s\n", app.gl_renderer());

    shadow::FullscreenTriangle triangle;
    if (!triangle.init(&error)) {
        std::fprintf(stderr, "全屏三角形初始化失败: %s\n", error.c_str());
        app.shutdown();
        return 1;
    }

    shadow::ShaderProgram program;
    if (!program.build(kVertexShader, kFragmentShader, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        app.shutdown();
        return 1;
    }
    const int u_resolution = program.uniform("uRes");

    int fb_width = 0;
    int fb_height = 0;
    app.framebuffer_size(fb_width, fb_height);

    shadow::Framebuffer offscreen;
    if (fb_width <= 0 || fb_height <= 0 ||
        !offscreen.init(fb_width, fb_height, &error)) {
        std::fprintf(stderr, "离屏帧缓冲初始化失败: %s\n", error.c_str());
        app.shutdown();
        return 1;
    }
    std::printf("离屏缓冲    : %dx%d\n", fb_width, fb_height);

    int frame = 0;
    while (!app.should_close()) {
        app.poll();

        int current_width = 0;
        int current_height = 0;
        app.framebuffer_size(current_width, current_height);
        if (current_width <= 0 || current_height <= 0) break;
        if (current_width != offscreen.width() || current_height != offscreen.height()) {
            if (!offscreen.init(current_width, current_height, &error)) {
                std::fprintf(stderr, "重建离屏缓冲失败: %s\n", error.c_str());
                break;
            }
        }

        // 1) 渲染（默认先到离屏 FBO；--direct 时直接画到窗口）
        if (direct_mode) {
            shadow::Framebuffer::unbind();
        } else {
            offscreen.bind();
        }
        glViewport(0, 0, current_width, current_height);
        glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        program.use();
        if (u_resolution >= 0) {
            glUniform2f(u_resolution, static_cast<float>(current_width),
                        static_cast<float>(current_height));
        }
        triangle.draw();

        // 2) 把 FBO 拷到屏幕（证明 FBO 与纹理链路都正常）
        if (!direct_mode) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, offscreen.id());
            if (!screenshot_path.empty() && frame == 0) {
                // 从离屏缓冲读回像素并翻转行序（GL 原点在左下，PNG 在左上）
                std::vector<unsigned char> rgba(static_cast<size_t>(current_width) *
                                                static_cast<size_t>(current_height) * 4);
                glReadPixels(0, 0, current_width, current_height, GL_RGBA, GL_UNSIGNED_BYTE,
                             rgba.data());

                shadow::Image shot(current_width, current_height, 3, 0);
                for (int y = 0; y < current_height; ++y) {
                    const int src_row = current_height - 1 - y;
                    for (int x = 0; x < current_width; ++x) {
                        const size_t si = (static_cast<size_t>(src_row) * current_width + x) * 4;
                        shot.set(x, y, rgba[si + 0], 0);
                        shot.set(x, y, rgba[si + 1], 1);
                        shot.set(x, y, rgba[si + 2], 2);
                    }
                }
                if (shadow::save_png(screenshot_path, shot)) {
                    std::printf("已写出截图: %s（%dx%d）\n", screenshot_path.c_str(),
                                current_width, current_height);
                } else {
                    std::fprintf(stderr, "警告: 截图写入失败 %s\n", screenshot_path.c_str());
                }
            }
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            glBlitFramebuffer(0, 0, current_width, current_height, 0, 0, current_width,
                              current_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }

        app.swap();
        ++frame;

        if (frames > 0 && frame >= frames) break;
    }

    const unsigned int gl_error = glGetError();
    if (gl_error != GL_NO_ERROR) {
        std::fprintf(stderr, "警告: 存在未处理的 GL 错误 0x%x\n", gl_error);
    }

    triangle.destroy();
    program.destroy();
    offscreen.destroy();
    app.shutdown();

    std::printf("已渲染 %d 帧，正常退出\n", frame);
    return 0;
}
