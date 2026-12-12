// 图形界面：实时体素渲染与交互。
//
// S2.2：体素网格上传为 3D 纹理，全屏着色器里做 DDA 光线步进。
// 除了交互模式，还提供 `--verify` 自动对拍模式：在多个方位角下把 GPU 结果
// 与 CPU 稠密采样参考实现逐像素比较，并检查轮廓内部有无空洞。
#include <GL/glew.h>

#include "app/ui_panel.h"
#include "core/image.h"
#include "core/io.h"
#include "core/png.h"
#include "core/version.h"
#include "core/voxel.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "render/accumulate.h"
#include "render/dda_reference.h"
#include "render/gl_app.h"
#include "render/pip.h"
#include "render/post_process.h"
#include "render/voxel_renderer.h"
#include "solver/conflict.h"
#include "solver/projector.h"
#include "solver/trace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr float kPi = 3.14159265358979323846f;

void print_usage() {
    shadow::print_banner("shadow_studio", "实时体素渲染与交互（图形界面）");
    std::printf("用法:\n");
    std::printf("  shadow_studio [选项]\n\n");

    std::printf("【最常用】不带参数即加载演示模型并显示舞台全景，推荐这样启动：\n");
    std::printf("  shadow_studio --room\n\n");

    std::printf("模型与场景:\n");
    std::printf("  --vox <文件>         载入体素模型。不给时优先加载 assets/models/torus128.vox\n");
    std::printf("                       （演示主模型），该文件不存在才退回 --builtin 的解析形体\n");
    std::printf("  --builtin <名称>     解析形体：sphere / cube / marker\n");
    std::printf("  --room               渲染三面墙与地面（默认关闭，只画雕塑）\n");
    std::printf("  --view <0..4>        初始视角（0 舞台 / 1-3 正视图 X,Y,Z / 4 自由环绕）\n\n");

    std::printf("相机:\n");
    std::printf("  --azimuth <度>       方位角（默认 35；带 --room 时为 225）\n");
    std::printf("  --elevation <度>     仰角（默认 22；带 --room 时为 16）\n");
    std::printf("  --distance <值>      到原点距离（默认 3.2；带 --room 时为 5.6）\n");
    std::printf("  --fov <度>           垂直视场角（默认 45）\n\n");

    std::printf("灯光与渲染质量（这几个默认值就是演示配置）:\n");
    std::printf("  --soft <样本数>      软阴影采样数（默认 12；0 = 硬阴影）\n");
    std::printf("  --light-radius <r>   光源圆盘半径（默认 0.25）\n");
    std::printf("  --ao <样本数>        AO 采样数（默认 8；0 = 关闭）\n");
    std::printf("  --ao-radius <r>      AO 短射线长度（默认 0.25）\n");
    std::printf("  --light-tilt <i> <a> <b>  把第 i 盏灯（0/1/2）偏转 (a,b) 弧度\n\n");

    std::printf("后处理:\n");
    std::printf("  --tonemap <0|1>      ACES 色调映射（默认 1）\n");
    std::printf("  --exposure <值>      曝光（默认 1.0）\n");
    std::printf("  --bloom <值>         泛光强度（默认 0.25）\n");
    std::printf("  --vignette <值>      渐晕强度（默认 0.30）\n\n");

    std::printf("窗口与输出:\n");
    std::printf("  --width/--height     窗口尺寸（默认 1280x720）\n");
    std::printf("  --frames <整数>      渲染指定帧数后退出\n");
    std::printf("  --screenshot <文件>  第 0 帧读回像素存 PNG\n");
    std::printf("  --shot-size <WxH>    离屏渲染尺寸与窗口解耦，用于高清截图（如 1920x1080）\n");
    std::printf("  --accum <样本数>     截图时累积多少个抖动样本（默认 1，越大越抗锯齿）\n");
    std::printf("  --direct             跳过离屏 FBO，直接画窗口\n");
    std::printf("  --no-ui              不显示参数面板\n\n");

    std::printf("演示动画:\n");
    std::printf("  --demo [秒数]        三盏灯依次亮起、三张图依次浮现（默认 8 秒），播完退出\n");
    std::printf("  --record <目录>      配合 --demo：逐帧离屏渲染落盘为 PNG 序列\n");
    std::printf("  --record-fps <n>     录制帧率（默认 30）\n\n");

    std::printf("优化过程回放:\n");
    std::printf("  --trace <文件>       读取求解时用 --trace 写出的翻转日志\n");
    std::printf("  --replay-progress <0..1>  初始回放进度（默认 1 = 终态）\n");
    std::printf("  --replay-play        启动即自动播放\n\n");

    std::printf("冲突分析:\n");
    std::printf("  --conflict <文件>    载入目标图并生成冲突图\n");
    std::printf("  --show-conflict      启动即打开冲突染色（蓝 = 多余影子，红 = 缺失影子）\n\n");

    std::printf("自检（打印结果后退出，返回码 0 = 通过）:\n");
    std::printf("  --verify             DDA 几何对拍（8 个方位角，内置球体）\n");
    std::printf("  --verify-shadow      影子图对拍：GPU 影子 vs CPU 投影器三视图\n");
    std::printf("  --verify-camera      相机朝向自检：标记体应出现在画面右上角\n");
    std::printf("  --verify-light       拖灯自检：连续偏转灯光，影子应连续变形\n");
    std::printf("  --verify-soft        软阴影自检：半影宽度应随光源半径单调变化\n");
    std::printf("  --verify-tonemap     色调映射自检：高光不过曝、有滚降、泛光可调\n");
    std::printf("  --verify-demo        演示自检：影子与目标图吻合度、灯偏转 30° 后溃散\n");
    std::printf("  --verify-ui          参数连通性：8 个参数逐个改动后画面应变化\n");
    std::printf("  --verify-pip         画中画一致性：小窗内容应等于单独正视图渲染\n");
    std::printf("  --verify-replay      回放一致性：末帧应等于直接加载的 .vox\n");
    std::printf("  --verify-accum       渐进累积：抖动噪声应随样本数单调下降\n");
    std::printf("  --verify-conflict    冲突分析（需配 --expect sat|unsat）\n\n");

    std::printf("自检用的其他参数:\n");
    std::printf("  --target <文件>      演示自检用的目标图（.tgt）\n");
    std::printf("  --expect <sat|unsat> 冲突分析的期望结论\n");
    std::printf("  --shadow-size <像素> 影子图对拍用的图像边长（默认 128）\n");
    std::printf("  --verify-samples <n> 对拍时每条光线的 CPU 采样点数（默认 2048，不得小于 512）\n");
    std::printf("  -h, --help / -v, --version\n\n");

    std::printf("界面操作:\n");
    std::printf("  左键拖动 = 转相机，右键拖动 = 偏转当前灯，滚轮 = 缩放\n");
    std::printf("  1/2/3 = 正视图 X/Y/Z，4 = 自由环绕，0 或 ESC = 回舞台，R = 复位，Tab = 换当前灯\n");
    std::printf("  ESC 在舞台视角下退出；其他视角先回舞台\n");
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

bool parse_float(const std::string& text, float& out) {
    try {
        size_t used = 0;
        const float value = std::stof(text, &used);
        if (used != text.size()) return false;
        out = value;
        return true;
    } catch (...) {
        return false;
    }
}

// 生成一个解析已知的球体：网格 [-1,1]³，球心在原点，半径 0.62
shadow::VoxelGrid make_sphere(int n, float radius_ratio = 0.31f) {
    shadow::VoxelGrid grid(n, n, n, 1, 0);
    const float center = (static_cast<float>(n) - 1.0f) * 0.5f;
    const float radius = static_cast<float>(n) * radius_ratio;
    const float r2 = radius * radius;
    for (int z = 0; z < n; ++z) {
        const float dz = static_cast<float>(z) - center;
        for (int y = 0; y < n; ++y) {
            const float dy = static_cast<float>(y) - center;
            for (int x = 0; x < n; ++x) {
                const float dx = static_cast<float>(x) - center;
                if (dx * dx + dy * dy + dz * dz <= r2) {
                    grid.set(x, y, z, 255);
                }
            }
        }
    }
    return grid;
}

// 标记体：一个偏在 (+x, +y) 的小方块。
// 用来验证相机基向量的朝向——从正前方看它必须出现在画面的右上角。
shadow::VoxelGrid make_marker(int n) {
    shadow::VoxelGrid grid(n, n, n, 1, 0);
    const float center = (static_cast<float>(n) - 1.0f) * 0.5f;
    const float half = static_cast<float>(n) * 0.06f;
    // 归一化坐标 (0.55, 0.42, 0) -> 体素坐标
    const float tx = 0.55f;
    const float ty = 0.42f;
    for (int z = 0; z < n; ++z) {
        const float pz = (static_cast<float>(z) - center) / center;
        if (std::fabs(pz) > 0.06f) continue;
        for (int y = 0; y < n; ++y) {
            const float py = (static_cast<float>(y) - center) / center;
            if (std::fabs(py - ty) > 0.06f) continue;
            for (int x = 0; x < n; ++x) {
                const float px = (static_cast<float>(x) - center) / center;
                if (std::fabs(px - tx) > 0.06f) continue;
                grid.set(x, y, z, 255);
            }
        }
    }
    (void)half;
    return grid;
}

// 轴对齐立方体：边长 0.9（世界坐标），用来验证棱边是否清晰
shadow::VoxelGrid make_cube(int n) {
    shadow::VoxelGrid grid(n, n, n, 1, 0);
    const float center = (static_cast<float>(n) - 1.0f) * 0.5f;
    const float half = static_cast<float>(n) * 0.225f;
    for (int z = 0; z < n; ++z) {
        const float dz = static_cast<float>(z) - center;
        if (std::fabs(dz) > half) continue;
        for (int y = 0; y < n; ++y) {
            const float dy = static_cast<float>(y) - center;
            if (std::fabs(dy) > half) continue;
            for (int x = 0; x < n; ++x) {
                const float dx = static_cast<float>(x) - center;
                if (std::fabs(dx) <= half) grid.set(x, y, z, 255);
            }
        }
    }
    return grid;
}

// 与着色器里完全相同的射线构造方式
shadow::CameraParams make_camera(float azimuth_deg, float elevation_deg, float distance,
                                 float fov_deg, float aspect) {
    shadow::CameraParams camera;

    const float az = azimuth_deg * kPi / 180.0f;
    // 仰角夹在 ±89°，避免与世界上方向平行导致基向量退化
    const float el = std::max(-89.0f, std::min(89.0f, elevation_deg)) * kPi / 180.0f;

    camera.position[0] = distance * std::cos(el) * std::sin(az);
    camera.position[1] = distance * std::sin(el);
    camera.position[2] = distance * std::cos(el) * std::cos(az);

    float forward[3] = {-camera.position[0], -camera.position[1], -camera.position[2]};
    const float length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
                                   forward[2] * forward[2]);
    for (float& v : forward) v /= length;

    // right = normalize(cross(forward, worldUp))，worldUp = (0,1,0)
    // cross((fx,fy,fz), (0,1,0)) = (fy*0 - fz*1, fz*0 - fx*0, fx*1 - fy*0) = (-fz, 0, fx)
    //
    // 注意符号：写成 (fz, 0, -fx) 会得到 cross 的相反数，整个画面随之旋转 180°
    // （水平与垂直同时翻转）。这个错误在对称物体上看不出来，必须用带了绝对
    // 真值的标记体才能发现——见 --builtin marker。
    float right[3] = {-forward[2], 0.0f, forward[0]};
    const float right_length =
        std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (right_length < 1e-6f) {
        right[0] = 1.0f;
        right[1] = 0.0f;
        right[2] = 0.0f;
    } else {
        for (float& v : right) v /= right_length;
    }

    // up = cross(right, forward)
    const float up[3] = {right[1] * forward[2] - right[2] * forward[1],
                         right[2] * forward[0] - right[0] * forward[2],
                         right[0] * forward[1] - right[1] * forward[0]};

    for (int i = 0; i < 3; ++i) {
        camera.forward[i] = forward[i];
        camera.right[i] = right[i];
        camera.up[i] = up[i];
    }
    camera.tan_half_fov = std::tan(fov_deg * 0.5f * kPi / 180.0f);
    camera.aspect = aspect;
    return camera;
}

// 从离屏缓冲读回像素。
// flip_rows = true 时翻转成自上而下的行序（写 PNG 用）；
// 与 CPU 图像逐像素比对时必须传 false：CPU 图像的行 v 与 GL 的行 v 是一一对应的。
bool read_pixels(int width, int height, unsigned int fbo, std::vector<uint8_t>& rgb_out,
                 bool flip_rows = true) {
    std::vector<unsigned char> rgba(static_cast<size_t>(width) * height * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

    rgb_out.assign(static_cast<size_t>(width) * height * 3, 0);
    for (int y = 0; y < height; ++y) {
        const int src_row = flip_rows ? (height - 1 - y) : y;
        for (int x = 0; x < width; ++x) {
            const size_t si = (static_cast<size_t>(src_row) * width + x) * 4;
            const size_t di = (static_cast<size_t>(y) * width + x) * 3;
            rgb_out[di + 0] = rgba[si + 0];
            rgb_out[di + 1] = rgba[si + 1];
            rgb_out[di + 2] = rgba[si + 2];
        }
    }
    return true;
}

bool write_png(const std::string& path, int width, int height, const std::vector<uint8_t>& rgb) {
    shadow::Image image(width, height, 3, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t i = (static_cast<size_t>(y) * width + x) * 3;
            image.set(x, y, rgb[i + 0], 0);
            image.set(x, y, rgb[i + 1], 1);
            image.set(x, y, rgb[i + 2], 2);
        }
    }
    return shadow::save_png(path, image);
}

}  // namespace

// ---------------------------------------------------------------- 交互状态
// 视角模式：
//   0 = 视角① 舞台全景（三面墙 + 影子，鼠标左键轨道旋转）
//   1/2/3 = 视角② 正交正视图（分别对应 X / Y / Z 三块接影面）
//   4 = 视角③ 自由环绕（只看雕塑，没有房间）
// 鼠标：左键拖动 = 转相机，右键拖动 = 移动当前灯，滚轮 = 缩放
// 键盘：1/2/3 切正视图，4 自由环绕，0 或 ESC 回舞台；R 复位；Tab 切换当前灯
// 参数面板（ImGui）与鼠标键盘改的是同一份 UiState，不会出现两套状态打架。
struct Interaction {
    shadow::UiState ui;
    int active_light = 0;
    bool drag_camera = false;
    bool drag_light = false;
    double last_x = 0.0;
    double last_y = 0.0;
    shadow::VoxelRenderer* renderer = nullptr;
};

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 影响最终画面的状态快照。相机或任一参数变化时，渐进累积必须重置，
// 否则新画面会和旧样本混在一起，出现拖影。
struct RenderState {
    float azimuth = 0.0f;
    float elevation = 0.0f;
    float distance = 0.0f;
    float fov = 0.0f;
    int view_mode = 0;
    float tilt[3][2] = {};
    float light_power[3] = {};
    float light_radius = 0.0f;
    float ao_radius = 0.0f;
    int soft = 0;
    int ao = 0;
    float exposure = 0.0f;
    float bloom = 0.0f;
    float vignette = 0.0f;
    int tonemap = 0;
    int grid_version = 0;  // 回放进度变化也要重置
};

RenderState make_state(const shadow::UiState& ui, const shadow::PostProcess::Settings& post,
                       int grid_version) {
    RenderState s;
    s.azimuth = ui.azimuth;
    s.elevation = ui.elevation;
    s.distance = ui.distance;
    s.fov = ui.fov;
    s.view_mode = ui.view_mode;
    for (int k = 0; k < 3; ++k) {
        s.tilt[k][0] = ui.light_tilt[k][0];
        s.tilt[k][1] = ui.light_tilt[k][1];
        s.light_power[k] = ui.light_power[k];
    }
    s.light_radius = ui.light_radius;
    s.ao_radius = ui.ao_radius;
    s.soft = ui.soft_samples;
    s.ao = ui.ao_samples;
    s.exposure = post.exposure;
    s.bloom = post.bloom_strength;
    s.vignette = post.vignette;
    s.tonemap = post.tonemap ? 1 : 0;
    s.grid_version = grid_version;
    return s;
}

bool same_state(const RenderState& a, const RenderState& b) {
    auto eq = [](float x, float y) { return std::abs(x - y) < 1e-6f; };
    if (!eq(a.azimuth, b.azimuth) || !eq(a.elevation, b.elevation) ||
        !eq(a.distance, b.distance) || !eq(a.fov, b.fov)) {
        return false;
    }
    if (a.view_mode != b.view_mode || a.soft != b.soft || a.ao != b.ao ||
        a.tonemap != b.tonemap || a.grid_version != b.grid_version) {
        return false;
    }
    if (!eq(a.light_radius, b.light_radius) || !eq(a.ao_radius, b.ao_radius) ||
        !eq(a.exposure, b.exposure) || !eq(a.bloom, b.bloom) || !eq(a.vignette, b.vignette)) {
        return false;
    }
    for (int k = 0; k < 3; ++k) {
        if (!eq(a.tilt[k][0], b.tilt[k][0]) || !eq(a.tilt[k][1], b.tilt[k][1]) ||
            !eq(a.light_power[k], b.light_power[k])) {
            return false;
        }
    }
    return true;
}

void reset_interaction(Interaction& st) {
    st.ui.azimuth = 225.0f;
    st.ui.elevation = 16.0f;
    st.ui.distance = 5.6f;
    st.ui.fov = 45.0f;
    st.ui.view_mode = 0;
    for (int k = 0; k < 3; ++k) {
        st.ui.light_tilt[k][0] = 0.0f;
        st.ui.light_tilt[k][1] = 0.0f;
        st.ui.light_power[k] = 1.0f;
        if (st.renderer) st.renderer->set_light_tilt(k, 0.0f, 0.0f);
    }
    if (st.renderer) st.renderer->set_light_power(1.0f, 1.0f, 1.0f);
}

void on_mouse_button(GLFWwindow* window, int button, int action, int /*mods*/) {
    auto* st = static_cast<Interaction*>(glfwGetWindowUserPointer(window));
    if (st == nullptr) return;
    if (button == GLFW_MOUSE_BUTTON_LEFT) st->drag_camera = (action == GLFW_PRESS);
    if (button == GLFW_MOUSE_BUTTON_RIGHT) st->drag_light = (action == GLFW_PRESS);
    if (action == GLFW_PRESS) glfwGetCursorPos(window, &st->last_x, &st->last_y);
}

void on_cursor_pos(GLFWwindow* window, double x, double y) {
    auto* st = static_cast<Interaction*>(glfwGetWindowUserPointer(window));
    if (st == nullptr) return;

    const double dx = x - st->last_x;
    const double dy = y - st->last_y;
    st->last_x = x;
    st->last_y = y;

    if (st->drag_camera) {
        st->ui.azimuth -= static_cast<float>(dx) * 0.35f;
        st->ui.elevation = clampf(st->ui.elevation + static_cast<float>(dy) * 0.35f, -80.0f, 80.0f);
        // 方位角归一到 [0,360)，避免长时间拖动后数值过大
        while (st->ui.azimuth < 0.0f) st->ui.azimuth += 360.0f;
        while (st->ui.azimuth >= 360.0f) st->ui.azimuth -= 360.0f;
    } else if (st->drag_light) {
        const int k = st->active_light;
        st->ui.light_tilt[k][0] = clampf(st->ui.light_tilt[k][0] + static_cast<float>(dx) * 0.004f,
                                      -0.55f, 0.55f);
        st->ui.light_tilt[k][1] = clampf(st->ui.light_tilt[k][1] + static_cast<float>(dy) * 0.004f,
                                      -0.55f, 0.55f);
        if (st->renderer) {
            st->renderer->set_light_tilt(k, st->ui.light_tilt[k][0], st->ui.light_tilt[k][1]);
        }
    }
}

void on_scroll(GLFWwindow* window, double /*dx*/, double dy) {
    auto* st = static_cast<Interaction*>(glfwGetWindowUserPointer(window));
    if (st == nullptr) return;
    st->ui.distance = clampf(st->ui.distance * std::exp(static_cast<float>(-dy) * 0.10f), 1.6f, 14.0f);
}

void on_key(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    auto* st = static_cast<Interaction*>(glfwGetWindowUserPointer(window));
    if (st == nullptr) return;
    if (action != GLFW_PRESS) return;

    switch (key) {
        case GLFW_KEY_1:
            st->ui.view_mode = 1;
            std::printf("视角② 正视图：X 面（接收 X 方向光的影子）\n");
            break;
        case GLFW_KEY_2:
            st->ui.view_mode = 2;
            std::printf("视角② 正视图：Y 面（地面，接收竖直方向光的影子）\n");
            break;
        case GLFW_KEY_3:
            st->ui.view_mode = 3;
            std::printf("视角② 正视图：Z 面（接收 Z 方向光的影子）\n");
            break;
        case GLFW_KEY_4:
            st->ui.view_mode = 4;
            std::printf("视角③ 自由环绕\n");
            break;
        case GLFW_KEY_0:
            st->ui.view_mode = 0;
            std::printf("视角① 舞台全景\n");
            break;
        case GLFW_KEY_ESCAPE:
            // 非默认视角时先回默认，已经在默认再按才退出
            if (st->ui.view_mode != 0) {
                st->ui.view_mode = 0;
                std::printf("视角① 舞台全景\n");
            } else {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            }
            break;
        case GLFW_KEY_R:
            reset_interaction(*st);
            std::printf("已复位：相机回到默认，灯光回到轴向\n");
            break;
        case GLFW_KEY_TAB:
            st->active_light = (st->active_light + 1) % 3;
            std::printf("当前灯：%d（右键拖动可偏转）\n", st->active_light);
            break;
        default:
            break;
    }
}

int main(int argc, char** argv) {
    int width = 1280;
    int height = 720;
    int frames = 0;
    bool direct_mode = false;
    bool verify_mode = false;
    std::string screenshot_path;
    std::string vox_path;
    std::string builtin = "sphere";
    float azimuth = 35.0f;
    float elevation = 22.0f;
    float distance = 3.2f;
    bool distance_given = false;
    bool azimuth_given = false;
    bool elevation_given = false;
    float fov = 45.0f;
    int verify_samples = 2048;
    int shadow_size = 128;
    bool verify_shadow = false;
    bool verify_camera = false;
    bool verify_light = false;
    bool verify_soft = false;
    bool verify_tonemap = false;
    bool verify_demo = false;
    bool verify_pip = false;
    bool verify_ui = false;
    bool verify_replay = false;
    bool verify_accum = false;
    int shot_width = 0;
    int shot_height = 0;
    int accum_samples = 1;
    float replay_progress_initial = 1.0f;
    bool replay_play_initial = false;
    std::string conflict_path;
    bool verify_conflict = false;
    bool show_conflict_initial = false;
    std::string expect_mode;
    std::string trace_path;
    bool demo_mode = false;
    double demo_seconds = 8.0;
    bool no_ui = false;
    std::string record_dir;
    int record_fps = 30;
    std::string target_path;
    int tonemap_on = 1;
    float exposure = 1.0f;
    // 默认值 = 演示配置（软阴影 12 + AO 8 + 泛光 0.25）
    float bloom_strength = 0.25f;
    float vignette = 0.3f;
    int soft_samples = 12;
    float light_radius = 0.25f;
    int ao_samples = 8;
    float ao_radius = 0.25f;
    int initial_view = 0;
    int cli_light_index = -1;
    float cli_light_tilt[2] = {0.0f, 0.0f};
    bool cli_light_set = false;
    bool show_room = false;
    float room_half = 2.4f;
    int shade_mode = 0;  // 0 = 光照，1 = 纯色，2 = 法线，3 = 梯度模长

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
        if (arg == "--direct") {
            direct_mode = true;
            continue;
        }
        if (arg == "--verify") {
            verify_mode = true;
            continue;
        }
        if (arg == "--verify-shadow") {
            verify_shadow = true;
            continue;
        }
        if (arg == "--verify-camera") {
            verify_camera = true;
            continue;
        }
        if (arg == "--verify-light") {
            verify_light = true;
            continue;
        }
        if (arg == "--verify-soft") {
            verify_soft = true;
            continue;
        }
        if (arg == "--verify-tonemap") {
            verify_tonemap = true;
            continue;
        }
        if (arg == "--verify-demo") {
            verify_demo = true;
            continue;
        }
        if (arg == "--verify-pip") {
            verify_pip = true;
            continue;
        }
        if (arg == "--verify-ui") {
            verify_ui = true;
            continue;
        }
        if (arg == "--trace") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --trace 缺少文件\n");
                return 2;
            }
            trace_path = argv[++i];
            continue;
        }
        if (arg == "--verify-replay") {
            verify_replay = true;
            continue;
        }
        if (arg == "--shot-size") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --shot-size 缺少取值（形如 1920x1080）\n");
                return 2;
            }
            const std::string spec = argv[++i];
            const size_t x = spec.find('x');
            int w = 0;
            int h = 0;
            if (x == std::string::npos || !parse_int(spec.substr(0, x), w) ||
                !parse_int(spec.substr(x + 1), h) || w < 64 || h < 64 || w > 8192 || h > 8192) {
                std::fprintf(stderr, "错误: --shot-size 取值非法（形如 1920x1080）\n");
                return 2;
            }
            shot_width = w;
            shot_height = h;
            continue;
        }
        if (arg == "--accum") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --accum 缺少取值\n");
                return 2;
            }
            if (!parse_int(argv[++i], accum_samples) || accum_samples < 1 ||
                accum_samples > 1024) {
                std::fprintf(stderr, "错误: --accum 取值非法（1..1024）\n");
                return 2;
            }
            continue;
        }
        if (arg == "--verify-accum") {
            verify_accum = true;
            continue;
        }
        if (arg == "--conflict") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --conflict 缺少目标图文件\n");
                return 2;
            }
            conflict_path = argv[++i];
            continue;
        }
        if (arg == "--verify-conflict") {
            verify_conflict = true;
            continue;
        }
        if (arg == "--show-conflict") {
            show_conflict_initial = true;
            continue;
        }
        if (arg == "--expect") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --expect 缺少取值（sat / unsat）\n");
                return 2;
            }
            expect_mode = argv[++i];
            if (expect_mode != "sat" && expect_mode != "unsat") {
                std::fprintf(stderr, "错误: --expect 只能是 sat 或 unsat\n");
                return 2;
            }
            continue;
        }
        if (arg == "--replay-progress") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --replay-progress 缺少取值\n");
                return 2;
            }
            float value = 0.0f;
            if (!parse_float(argv[++i], value) || value < 0.0f || value > 1.0f) {
                std::fprintf(stderr, "错误: --replay-progress 取值非法（0..1）\n");
                return 2;
            }
            replay_progress_initial = value;
            continue;
        }
        if (arg == "--replay-play") {
            replay_play_initial = true;
            if (replay_progress_initial > 0.999f) replay_progress_initial = 0.0f;
            continue;
        }
        if (arg == "--demo") {
            demo_mode = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                float seconds = 0.0f;
                if (parse_float(argv[++i], seconds) && seconds > 0.5f && seconds <= 60.0f) {
                    demo_seconds = seconds;
                } else {
                    std::fprintf(stderr, "错误: --demo 的秒数取值非法\n");
                    return 2;
                }
            }
            continue;
        }
        if (arg == "--record") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --record 缺少目录\n");
                return 2;
            }
            record_dir = argv[++i];
            continue;
        }
        if (arg == "--no-ui") {
            no_ui = true;
            continue;
        }
        if (arg == "--record-fps") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --record-fps 缺少取值\n");
                return 2;
            }
            if (!parse_int(argv[++i], record_fps) || record_fps < 5 || record_fps > 120) {
                std::fprintf(stderr, "错误: --record-fps 取值非法（5..120）\n");
                return 2;
            }
            continue;
        }
        if (arg == "--target") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --target 缺少取值\n");
                return 2;
            }
            target_path = argv[++i];
            continue;
        }
        if (arg == "--tonemap") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: --tonemap 缺少取值\n");
                return 2;
            }
            if (!parse_int(argv[++i], tonemap_on) || (tonemap_on != 0 && tonemap_on != 1)) {
                std::fprintf(stderr, "错误: --tonemap 只接受 0 或 1\n");
                return 2;
            }
            continue;
        }
        if (arg == "--exposure" || arg == "--bloom" || arg == "--vignette") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            float value = 0.0f;
            if (!parse_float(argv[++i], value) || value < 0.0f || value > 8.0f) {
                std::fprintf(stderr, "错误: %s 取值非法（0..8）\n", arg.c_str());
                return 2;
            }
            if (arg == "--exposure") exposure = value;
            else if (arg == "--bloom") bloom_strength = value;
            else vignette = value;
            continue;
        }
        if (arg == "--soft" || arg == "--ao") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            int value = 0;
            if (!parse_int(argv[++i], value) || value < 0 || value > 64) {
                std::fprintf(stderr, "错误: %s 取值非法（0..64）\n", arg.c_str());
                return 2;
            }
            if (arg == "--soft") soft_samples = value;
            else ao_samples = value;
            continue;
        }
        if (arg == "--light-radius" || arg == "--ao-radius") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            float value = 0.0f;
            if (!parse_float(argv[++i], value) || value < 0.0f || value > 2.0f) {
                std::fprintf(stderr, "错误: %s 取值非法（0..2）\n", arg.c_str());
                return 2;
            }
            if (arg == "--light-radius") light_radius = value;
            else ao_radius = value;
            continue;
        }
        if (arg == "--view" || arg == "--light-tilt") {
            if (arg == "--view") {
                if (i + 1 >= argc) {
                    std::fprintf(stderr, "错误: --view 缺少取值\n");
                    return 2;
                }
                if (!parse_int(argv[++i], initial_view) || initial_view < 0 || initial_view > 4) {
                    std::fprintf(stderr, "错误: --view 取值非法（0..4）\n");
                    return 2;
                }
            } else {
                if (i + 3 >= argc) {
                    std::fprintf(stderr, "错误: --light-tilt 需要 3 个取值\n");
                    return 2;
                }
                int index = 0;
                float a = 0.0f, b = 0.0f;
                if (!parse_int(argv[++i], index) || index < 0 || index > 2 ||
                    !parse_float(argv[++i], a) || !parse_float(argv[++i], b)) {
                    std::fprintf(stderr, "错误: --light-tilt 取值非法\n");
                    return 2;
                }
                cli_light_index = index;
                cli_light_tilt[0] = a;
                cli_light_tilt[1] = b;
                cli_light_set = true;
            }
            continue;
        }
        if (arg == "--room") {
            show_room = true;
            continue;
        }
        if (arg == "--vox" || arg == "--screenshot" || arg == "--builtin") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            if (arg == "--vox") {
                vox_path = argv[++i];
            } else if (arg == "--builtin") {
                builtin = argv[++i];
            } else {
                screenshot_path = argv[++i];
                // 截图模式下渲染两帧即可，否则会一直挂在交互循环里
                if (frames <= 0) frames = 2;
            }
            continue;
        }
        if (arg == "--azimuth" || arg == "--elevation" || arg == "--distance" || arg == "--fov") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            float value = 0.0f;
            if (!parse_float(argv[++i], value)) {
                std::fprintf(stderr, "错误: %s 取值非法\n", arg.c_str());
                return 2;
            }
            if (arg == "--azimuth") {
                azimuth = value;
                azimuth_given = true;
            } else if (arg == "--elevation") {
                elevation = value;
                elevation_given = true;
            } else if (arg == "--distance") {
                distance = value;
                distance_given = true;
            } else {
                fov = value;
            }
            continue;
        }
        if (arg == "--width" || arg == "--height" || arg == "--frames" ||
            arg == "--verify-samples" || arg == "--debug-shade" || arg == "--shadow-size") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "错误: %s 缺少取值\n", arg.c_str());
                return 2;
            }
            int value = 0;
            if (!parse_int(argv[++i], value) || value < 0) {
                std::fprintf(stderr, "错误: %s 取值非法\n", arg.c_str());
                return 2;
            }
            if (arg == "--width") width = value;
            else if (arg == "--height") height = value;
            else if (arg == "--frames") frames = value;
            else if (arg == "--debug-shade") shade_mode = value;
            else if (arg == "--shadow-size") shadow_size = value;
            else verify_samples = value;
            continue;
        }
        std::fprintf(stderr, "错误: 未知参数 %s（试试 --help）\n", arg.c_str());
        return 2;
    }

    if (width <= 0 || height <= 0) {
        std::fprintf(stderr, "错误: 窗口尺寸必须为正\n");
        return 2;
    }
    // 视角 0（舞台全景）**总是**渲染房间，所以相机必须用能看全房间的默认值。
    // 早先这里只判 --room：不带参数启动时视角仍是 0、房间照样画，但相机停在
    // 只适合看雕塑的 3.2/35°——结果站在房间内部，看到的是贴脸的一面墙。
    // 几何对拍（--verify）的参考是解析球体、并按 distance 换算半径，
    // 不能跟着舞台默认值走，否则基准数字会变。
    if (initial_view == 0 && !demo_mode && !verify_mode) {
        if (!distance_given) distance = 5.6f;
        if (!azimuth_given) azimuth = 225.0f;
        if (!elevation_given) elevation = 16.0f;
    }
    if (distance <= 0.1f || fov <= 1.0f || fov >= 179.0f) {
        std::fprintf(stderr, "错误: --distance / --fov 取值不合理\n");
        return 2;
    }
    // 采样数太小的话 CPU 参考实现本身就不可靠，会让对拍假性失败。
    // 实测 2048 已经收敛（提到 32768 结果只差 8 个像素），下限取 512 留足余量。
    if (verify_samples < 512) {
        std::fprintf(stderr, "错误: --verify-samples 至少为 512（当前 %d）\n", verify_samples);
        return 2;
    }

    // ---- 准备体素数据 ----
    shadow::VoxelGrid grid;
    if (!vox_path.empty()) {
        const shadow::io::Result loaded = shadow::io::load_vox(vox_path, grid);
        if (!loaded.ok()) {
            std::fprintf(stderr, "读取体素文件失败: %s\n", loaded.message.c_str());
            return 1;
        }
        if (grid.channels() != 1) {
            std::fprintf(stderr, "错误: 只支持单通道体素文件，当前 %d 通道\n", grid.channels());
            return 1;
        }
    } else {
        // 没有指定 --vox 时优先加载演示主模型（自洽 torus、128³、误差 1.52%），
        // 这样 `./shadow_studio` 直接跑起来看到的就是答辩用的那一版。
        //
        // 但几何对拍（--verify）的参考是**解析球体**，必须用内置球体：
        // 早先默认形体就是球体，改成加载 torus 之后对拍数字会凭空变差——
        // 换掉验证对象而不是代码出错，属于"测量工具被悄悄改掉"的典型情况。
        const std::string demo_model = "assets/models/torus128.vox";
        std::FILE* probe = verify_mode ? nullptr : std::fopen(demo_model.c_str(), "rb");
        if (probe != nullptr) {
            std::fclose(probe);
            const shadow::io::Result loaded = shadow::io::load_vox(demo_model, grid);
            if (loaded.ok() && grid.channels() == 1) {
                std::printf("已加载演示模型: %s\n", demo_model.c_str());
                vox_path = demo_model;  // 供后续提示使用
            } else {
                std::fprintf(stderr, "演示模型读取失败，改用内置形体\n");
            }
        }
    }
    if (grid.voxel_count() == 0) {
        if (builtin == "cube") {
            grid = make_cube(48);
        } else if (builtin == "marker") {
            grid = make_marker(48);
        } else if (builtin == "sphere") {
            grid = make_sphere(48);
        } else {
            std::fprintf(stderr, "错误: 未知形体 %s（可用 sphere / cube / marker）\n",
                         builtin.c_str());
            return 2;
        }
    }

    shadow::print_banner("shadow_studio", "实时体素渲染与交互（图形界面）");

    shadow::GlApp app;
    shadow::GlApp::Config config;
    config.width = width;
    config.height = height;
    // 标题只用 ASCII：WSLg 的窗口管理器读取的是 Latin-1 的 WM_NAME，中文会乱码
    config.title = "Shadow Sculpture";

    std::string error;
    if (!app.init(config, &error)) {
        std::fprintf(stderr, "初始化失败: %s\n", error.c_str());
        return 1;
    }

    std::printf("GL_VERSION  : %s\n", app.gl_version());
    std::printf("GL_RENDERER : %s\n", app.gl_renderer());
    std::printf("体素网格    : %dx%dx%d\n", grid.nx(), grid.ny(), grid.nz());

    shadow::VoxelRenderer renderer;
    if (!renderer.init(&error)) {
        std::fprintf(stderr, "渲染器初始化失败: %s\n", error.c_str());
        app.shutdown();
        return 1;
    }
    if (!renderer.set_grid(grid, &error)) {
        std::fprintf(stderr, "上传体素失败: %s\n", error.c_str());
        app.shutdown();
        return 1;
    }
    renderer.set_soft(light_radius, soft_samples);
    renderer.set_ao(ao_radius, ao_samples);

    // ---- 翻转日志（S4.2 回放）----
    shadow::FlipTrace replay_trace;
    bool replay_loaded = false;
    if (!trace_path.empty()) {
        std::string terr;
        if (!replay_trace.load(trace_path, &terr)) {
            std::fprintf(stderr, "读取翻转日志失败: %s\n", terr.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        if (replay_trace.nx() != grid.nx() || replay_trace.ny() != grid.ny() ||
            replay_trace.nz() != grid.nz()) {
            std::fprintf(stderr, "翻转日志的网格 %d³ 与体素文件的 %d³ 不一致\n", replay_trace.nx(),
                         grid.nx());
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        replay_loaded = true;
        std::printf("翻转日志: %s（%zu 条翻转，%d³）\n", trace_path.c_str(), replay_trace.size(),
                    replay_trace.nx());
    }

    int fb_width = 0;
    int fb_height = 0;
    app.framebuffer_size(fb_width, fb_height);
    if (fb_width <= 0 || fb_height <= 0) fb_width = width, fb_height = height;

    shadow::Framebuffer offscreen;
    if (!offscreen.init(fb_width, fb_height, &error)) {
        std::fprintf(stderr, "离屏帧缓冲初始化失败: %s\n", error.c_str());
        app.shutdown();
        return 1;
    }

    // ---- 相机朝向自检 ----
    // 标记体放在 (+x, +y)。从 +z 沿 -z 看过去，它必须出现在画面右上角。
    // 这条检查带绝对真值，能抓住"左右/上下翻转"这类基向量符号错误——
    // 而 DDA 对拍抓不到，因为它的 CPU 参考实现用的是同一个相机函数。
    if (verify_camera) {
        const int size = 256;
        std::printf("\n===== 相机朝向自检 =====\n");
        std::printf("标记体位于 (+x, +y)，相机在 +z 处朝 -z 看，期望出现在画面右上角\n\n");

        shadow::VoxelGrid marker = make_marker(48);
        shadow::VoxelRenderer marker_renderer;
        std::string merr;
        bool ok = marker_renderer.init(&merr) && marker_renderer.set_grid(marker, &merr);
        if (!ok) {
            std::fprintf(stderr, "标记体渲染器初始化失败: %s\n", merr.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        shadow::Framebuffer fbo;
        if (!fbo.init(size, size, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            marker_renderer.destroy();
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const shadow::CameraParams camera = make_camera(0.0f, 0.0f, 3.2f, 45.0f, 1.0f);
        fbo.bind();
        glViewport(0, 0, size, size);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        marker_renderer.render(camera, size, size, 1);  // 纯色模式，便于按亮度找像素

        std::vector<uint8_t> rgb;
        read_pixels(size, size, fbo.id(), rgb);  // 翻转成自上而下，便于判断上下

        double sum_x = 0.0, sum_y = 0.0;
        size_t count = 0;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const size_t i = (static_cast<size_t>(y) * size + x) * 3;
                const int lum = rgb[i] * 30 + rgb[i + 1] * 59 + rgb[i + 2] * 11;
                if (lum > 60 * 100) {
                    sum_x += x;
                    sum_y += y;
                    ++count;
                }
            }
        }

        const double cx = count > 0 ? sum_x / static_cast<double>(count) : 0.0;
        const double cy = count > 0 ? sum_y / static_cast<double>(count) : 0.0;
        const bool in_right = cx > size / 2.0;
        const bool in_upper = cy < size / 2.0;  // 图像行号向下增大

        std::printf("  标记体质心 (%.1f, %.1f)，画面中心 (%.0f, %.0f)\n", cx, cy, size / 2.0,
                    size / 2.0);
        std::printf("  水平: %s\n", in_right ? "右侧 ✓" : "左侧 ✗（左右翻转了）");
        std::printf("  垂直: %s\n", in_upper ? "上方 ✓" : "下方 ✗（上下翻转了）");

        const bool passed = count > 0 && in_right && in_upper;
        std::printf("\n%s\n", passed ? "相机朝向正确" : "相机朝向错误");

        fbo.destroy();
        marker_renderer.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 冲突分析（S4.4）----
    shadow::ConflictStats conflict_stats;
    std::vector<uint8_t> conflict_atlas;
    bool conflict_loaded = false;
    if (!conflict_path.empty()) {
        shadow::TargetSet ctg;
        const shadow::io::Result r = shadow::io::load_tgt(conflict_path, ctg);
        if (!r.ok()) {
            std::fprintf(stderr, "读取冲突分析用的目标图失败: %s\n", r.message.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        conflict_atlas = shadow::build_conflict_atlas(grid, ctg, &conflict_stats);
        if (conflict_atlas.empty()) {
            std::fprintf(stderr, "冲突图生成失败（目标图尺寸与网格不匹配？）\n");
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        renderer.set_conflict_map(conflict_atlas, ctg.width(), ctg.height());
        conflict_loaded = true;
        std::printf("冲突分析: %s\n", conflict_path.c_str());
        for (int k = 0; k < 3; ++k) {
            const char* names[3] = {"X 面", "Y 面", "Z 面"};
            std::printf("  %s：一致 %6zu，该亮却暗 %5zu，该暗却亮 %5zu\n", names[k],
                        conflict_stats.correct[k], conflict_stats.missing[k],
                        conflict_stats.extra[k]);
        }
        std::printf("  合计冲突 %zu 像素（该亮却暗 %zu + 该暗却亮 %zu）\n",
                    conflict_stats.total_conflict(), conflict_stats.total_missing(),
                    conflict_stats.total_extra());
    }

    // ---- 冲突分析自检 ----
    // 判据：给一组**故意不可满足**的目标（X 面全要影子 + Y 面全不要影子），
    // 两类冲突必须**同时出现**且方向正确；给可满足的目标时冲突应接近 0。
    if (verify_conflict) {
        std::printf("\n===== 冲突分析自检 =====\n");
        if (!conflict_loaded) {
            std::fprintf(stderr, "错误: --verify-conflict 需要 --conflict 指定目标图\n");
            renderer.destroy();
            app.shutdown();
            return 2;
        }

        const size_t missing = conflict_stats.total_missing();
        const size_t extra = conflict_stats.total_extra();
        const size_t total =
            missing + extra + conflict_stats.correct[0] + conflict_stats.correct[1] +
            conflict_stats.correct[2];
        const double ratio = total > 0 ? 100.0 * static_cast<double>(missing + extra) /
                                             static_cast<double>(total)
                                       : 0.0;

        // X 面全要影子、Y 面全不要影子：X 面只可能"该亮却暗"，Y 面只可能"该暗却亮"
        std::printf("\n  冲突像素占比 %.3f%%（%zu / %zu）\n", ratio, missing + extra, total);

        bool passed = false;
        if (expect_mode == "unsat") {
            // 不可满足：X 面必须出现"该亮却暗"（补不出影子），Y 面必须出现"该暗却亮"
            const bool x_missing = conflict_stats.missing[0] > 0;
            const bool y_extra = conflict_stats.extra[1] > 0;
            std::printf("  X 面「该亮却暗」%zu 像素  %s\n", conflict_stats.missing[0],
                        x_missing ? "✓" : "✗");
            std::printf("  Y 面「该暗却亮」%zu 像素  %s\n", conflict_stats.extra[1],
                        y_extra ? "✓" : "✗");
            passed = x_missing && y_extra;
            std::printf("\n  判据：不可满足的目标必须两类冲突同时出现\n");
        } else if (expect_mode == "sat") {
            // 可满足：冲突应很小（求解器本身有残差，给 2% 余量）
            passed = ratio < 2.0;
            std::printf("  判据：可满足的目标冲突应 < 2%%\n");
        } else {
            std::fprintf(stderr, "错误: --verify-conflict 需要 --expect sat 或 unsat\n");
            renderer.destroy();
            app.shutdown();
            return 2;
        }

        std::printf("%s\n", passed ? "冲突分析自检通过" : "冲突分析自检未通过");
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 渐进累积自检 ----
    // 判据用"抖动噪声"：同一个画面，换一个抖动相位再渲一次，两帧的差异就是锯齿闪烁。
    // 累积样本越多，这个差异应该越小（收敛到真值）。
    if (verify_accum) {
        const int w = 320;
        const int h = 240;
        std::printf("\n===== 渐进累积自检 =====\n");
        std::printf("分辨率 %dx%d，比较不同抖动相位的两帧差异（= 锯齿闪烁量）\n\n", w, h);

        shadow::Framebuffer ldr;
        if (!ldr.init(w, h, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        shadow::PostProcess acc_post;
        if (!acc_post.init(w, h, &error)) {
            std::fprintf(stderr, "后处理初始化失败: %s\n", error.c_str());
            ldr.destroy();
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        shadow::Accumulator acc;

        const shadow::CameraParams camera =
            make_camera(225.0f, 16.0f, 5.6f, 45.0f, static_cast<float>(w) / h);

        auto halton_pub = [](int index, int base) {
            float f = 1.0f;
            float r = 0.0f;
            int i = index;
            while (i > 0) {
                f /= static_cast<float>(base);
                r += f * static_cast<float>(i % base);
                i /= base;
            }
            return r;
        };

        // 从第 offset 个抖动相位开始累积 samples 个样本
        auto render_n = [&](int samples, int offset, std::vector<uint8_t>& out) -> bool {
            if (!acc.init(w, h, &error)) return false;
            acc.reset();
            for (int s = 0; s < samples; ++s) {
                const int idx = offset + s + 1;
                const float jx = halton_pub(idx, 2) - 0.5f;
                const float jy = halton_pub(idx, 3) - 0.5f;
                acc_post.prepare(w, h);
                acc_post.bind_scene();
                glViewport(0, 0, w, h);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                renderer.render(camera, w, h, 0, /*show_room=*/true, room_half, jx, jy);
                acc.add(acc_post.scene_texture(), w, h);
            }
            ldr.bind();
            glViewport(0, 0, w, h);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            shadow::PostProcess::Settings s;
            s.exposure = 1.0f;
            s.bloom_strength = 0.25f;
            s.vignette = 0.3f;
            s.tonemap = true;
            acc_post.apply(w, h, s, acc.texture());
            read_pixels(w, h, ldr.id(), out);
            return true;
        };

        auto mean_abs_diff = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
            double sum = 0.0;
            for (size_t i = 0; i < a.size(); ++i) {
                sum += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
            }
            return sum / static_cast<double>(a.size());
        };

        std::vector<uint8_t> s1a, s1b, s16a, s16b, s64a, s64b;
        bool ok = render_n(1, 0, s1a) && render_n(1, 1, s1b) && render_n(16, 0, s16a) &&
                  render_n(16, 1, s16b) && render_n(64, 0, s64a) && render_n(64, 1, s64b);

        if (!ok) {
            std::fprintf(stderr, "累积渲染失败: %s\n", error.c_str());
            acc.destroy();
            acc_post.destroy();
            ldr.destroy();
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const double d1 = mean_abs_diff(s1a, s1b);
        const double d16 = mean_abs_diff(s16a, s16b);
        const double d64 = mean_abs_diff(s64a, s64b);
        std::printf("  1  个样本：两相位差异 %6.3f 级\n", d1);
        std::printf("  16 个样本：两相位差异 %6.3f 级\n", d16);
        std::printf("  64 个样本：两相位差异 %6.3f 级\n", d64);
        std::printf("  相对 1 样本：16 样本 %.1f%%，64 样本 %.1f%%\n", 100.0 * d16 / (d1 > 1e-9 ? d1 : 1.0),
                    100.0 * d64 / (d1 > 1e-9 ? d1 : 1.0));

        const bool monotone = (d1 > d16) && (d16 > d64);
        const bool much_cleaner = (d64 < d1 * 0.35);
        std::printf("  随样本数单调下降：%s\n", monotone ? "是 ✓" : "否 ✗");
        std::printf("  64 样本明显更干净（< 1 样本的 35%%）：%s\n", much_cleaner ? "是 ✓" : "否 ✗");

        const bool passed = monotone && much_cleaner;
        std::printf("\n%s\n", passed ? "渐进累积自检通过" : "渐进累积自检未通过");

        acc.destroy();
        acc_post.destroy();
        ldr.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 回放一致性自检 ----
    // 要求：回放到最后一帧必须与直接加载最终 .vox 完全一致。
    if (verify_replay) {
        std::printf("\n===== 回放一致性自检 =====\n");
        if (!replay_loaded) {
            std::fprintf(stderr, "错误: --verify-replay 需要 --trace 指定翻转日志\n");
            renderer.destroy();
            app.shutdown();
            return 2;
        }

        std::printf("日志: %s，%zu 条翻转，网格 %d³\n", trace_path.c_str(), replay_trace.size(),
                    replay_trace.nx());

        // 从起始状态 + 全部翻转重建
        std::vector<uint8_t> replayed;
        replay_trace.apply_to(replayed, replay_trace.size());

        // 与直接加载的 .vox 比较
        size_t mismatch = 0;
        size_t replayed_on = 0;
        size_t loaded_on = 0;
        for (size_t i = 0; i < replayed.size(); ++i) {
            const int a = replayed[i] != 0 ? 1 : 0;
            const int b = grid.bytes()[i] != 0 ? 1 : 0;
            replayed_on += static_cast<size_t>(a);
            loaded_on += static_cast<size_t>(b);
            if (a != b) ++mismatch;
        }

        // 顺便看一眼中间状态：优化是"先加后删"的（贪心先铺满、再剪枝精修），
        // 所以 25% 时的体素数不一定比终态少——只要与终态不同，就说明回放是在放过程。
        std::vector<uint8_t> quarter;
        replay_trace.apply_to(quarter, replay_trace.size() / 4);
        size_t quarter_on = 0;
        size_t quarter_diff = 0;
        for (size_t i = 0; i < quarter.size(); ++i) {
            const int a = quarter[i] != 0 ? 1 : 0;
            if (a) ++quarter_on;
            if (a != (replayed[i] != 0 ? 1 : 0)) ++quarter_diff;
        }

        std::printf("  回放重建占据 %zu 个体素，直接加载 %zu 个，不一致 %zu 个\n", replayed_on,
                    loaded_on, mismatch);
        std::printf("  回放到 25%% 时占据 %zu 个体素，与终态相差 %zu 个\n", quarter_on,
                    quarter_diff);

        const bool same = (mismatch == 0);
        const bool evolving = (quarter_diff > 0);
        std::printf("  末帧一致：%s\n", same ? "是 ✓" : "否 ✗");
        std::printf("  过程在变化：%s\n", evolving ? "是 ✓" : "否 ✗（中间帧与终态相同）");

        const bool passed = same && evolving;
        std::printf("\n%s\n", passed ? "回放一致性通过" : "回放一致性未通过");

        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 参数连通性自检 ----
    // UI 代码最常见的问题是"滑块连着一个没人读的变量"。这里逐个参数改动后重渲染，
    // 确认画面真的变了——也就验证了"改动在同一帧内生效"这条路径是通的。
    if (verify_ui) {
        const int vw = 320;
        const int vh = 240;
        std::printf("\n===== 参数连通性自检 =====\n");
        std::printf("逐个参数改动后重渲染，统计与基准画面的差异像素\n\n");

        shadow::Framebuffer ldr;
        if (!ldr.init(vw, vh, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }
        shadow::PostProcess post;
        if (!post.init(vw, vh, &error)) {
            std::fprintf(stderr, "后处理初始化失败: %s\n", error.c_str());
            ldr.destroy();
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const shadow::CameraParams camera =
            make_camera(225.0f, 16.0f, 5.6f, 45.0f, static_cast<float>(vw) / vh);

        // 把一个 UiState 完整应用到渲染器并画一帧（与主循环里的顺序一致）
        auto render_state = [&](const shadow::UiState& ui, std::vector<uint8_t>& out) {
            for (int k = 0; k < 3; ++k) {
                renderer.set_light_tilt(k, ui.light_tilt[k][0], ui.light_tilt[k][1]);
            }
            renderer.set_light_power(ui.light_power[0], ui.light_power[1], ui.light_power[2]);
            renderer.set_soft(ui.light_radius, ui.soft_samples);
            renderer.set_ao(ui.ao_radius, ui.ao_samples);

            post.bind_scene();
            glViewport(0, 0, vw, vh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render(camera, vw, vh, 0, ui.view_mode == 0, room_half);

            ldr.bind();
            glViewport(0, 0, vw, vh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            shadow::PostProcess::Settings s;
            s.exposure = ui.exposure;
            s.bloom_strength = ui.bloom;
            s.vignette = ui.vignette;
            s.tonemap = ui.tonemap;
            post.apply(vw, vh, s);
            read_pixels(vw, vh, ldr.id(), out);
        };

        auto diff_pixels = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
            int diff = 0;
            for (int p = 0; p < vw * vh; ++p) {
                if (std::abs(static_cast<int>(a[p * 3]) - static_cast<int>(b[p * 3])) > 4) ++diff;
            }
            return diff;
        };

        shadow::UiState base_ui;
        base_ui.show_pip = false;
        std::vector<uint8_t> base_rgb;
        render_state(base_ui, base_rgb);

        struct Case {
            const char* name;
            shadow::UiState ui;
        };
        std::vector<Case> cases;
        {
            shadow::UiState u = base_ui;
            u.exposure = 0.45f;
            cases.push_back({"曝光", u});
        }
        {
            shadow::UiState u = base_ui;
            u.bloom = 1.6f;
            cases.push_back({"泛光", u});
        }
        {
            shadow::UiState u = base_ui;
            u.vignette = 0.95f;
            cases.push_back({"渐晕", u});
        }
        {
            shadow::UiState u = base_ui;
            u.soft_samples = 16;
            u.light_radius = 0.35f;
            cases.push_back({"软阴影", u});
        }
        {
            shadow::UiState u = base_ui;
            u.ao_samples = 10;
            u.ao_radius = 0.4f;
            cases.push_back({"AO", u});
        }
        {
            shadow::UiState u = base_ui;
            u.light_tilt[0][0] = 0.35f;
            cases.push_back({"灯光偏转", u});
        }
        {
            shadow::UiState u = base_ui;
            u.light_power[0] = 0.0f;
            cases.push_back({"灯光亮度", u});
        }
        {
            shadow::UiState u = base_ui;
            u.view_mode = 4;  // 去掉房间
            cases.push_back({"视角切换", u});
        }

        int dead = 0;
        for (const auto& c : cases) {
            std::vector<uint8_t> rgb;
            render_state(c.ui, rgb);
            const int diff = diff_pixels(base_rgb, rgb);
            const bool alive = diff > 0;
            if (!alive) ++dead;
            std::printf("  %-10s 改动后差异 %6d 像素  %s\n", c.name, diff,
                        alive ? "生效 ✓" : "无变化 ✗");
        }

        std::printf("\n%d 个参数中，%d 个无效\n", static_cast<int>(cases.size()), dead);
        const bool passed = (dead == 0);
        std::printf("%s\n", passed ? "参数连通性通过" : "参数连通性未通过");

        post.destroy();
        ldr.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 画中画一致性自检 ----
    // 要求：三个小窗的内容必须与"切到视角②"看到的完全一致。
    // 做法：把小窗图集里第 k 格读回来，与单独按视角② 渲染的 S×S 逐像素比较。
    if (verify_pip) {
        const int S = 128;
        std::printf("\n===== 画中画一致性自检 =====\n");
        std::printf("小窗尺寸 %dx%d，逐像素比较图集与单独正视图渲染\n\n", S, S);

        shadow::PictureInPicture pip;
        if (!pip.init(S, &error)) {
            std::fprintf(stderr, "画中画初始化失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        shadow::Framebuffer standalone;
        if (!standalone.init(S, S, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            pip.destroy();
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        // 先渲染图集
        pip.render(renderer);

        int total_mismatch = 0;
        for (int axis = 0; axis < 3; ++axis) {
            // 单独渲染视角②
            standalone.bind();
            glViewport(0, 0, S, S);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render_shadow(axis, S, S, /*binary=*/false);
            std::vector<uint8_t> solo;
            read_pixels(S, S, standalone.id(), solo, /*flip_rows=*/false);

            // 图集里对应那一格
            std::vector<uint8_t> cell(static_cast<size_t>(S) * S * 3, 0);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, pip.fbo());
            std::vector<uint8_t> whole(static_cast<size_t>(S * 3) * S * 4, 0);
            glReadPixels(0, 0, S * 3, S, GL_RGBA, GL_UNSIGNED_BYTE, whole.data());
            for (int y = 0; y < S; ++y) {
                for (int x = 0; x < S; ++x) {
                    const size_t si =
                        (static_cast<size_t>(y) * S * 3 + (axis * S + x)) * 4;
                    const size_t di = (static_cast<size_t>(y) * S + x) * 3;
                    cell[di + 0] = whole[si + 0];
                    cell[di + 1] = whole[si + 1];
                    cell[di + 2] = whole[si + 2];
                }
            }

            int mismatch = 0;
            for (size_t i = 0; i < solo.size(); ++i) {
                if (solo[i] != cell[i]) ++mismatch;
            }
            const char* names[3] = {"X 面", "Y 面", "Z 面"};
            std::printf("  %s：图集与小窗差异字节 %d  %s\n", names[axis], mismatch,
                        mismatch == 0 ? "一致 ✓" : "不一致 ✗");
            total_mismatch += mismatch;
        }

        std::printf("\n合计差异 %d 字节\n", total_mismatch);
        const bool passed = (total_mismatch == 0);
        std::printf("%s\n", passed ? "画中画一致性通过" : "画中画一致性未通过");

        standalone.destroy();
        pip.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 演示自检：影子与目标图的吻合度，以及灯偏转 30° 之后是否溃散 ----
    // 用 IoU（交并比）度量：影子像素集与目标图白色像素集的交集 / 并集。
    if (verify_demo) {
        std::printf("\n===== 演示自检 =====\n");
        if (target_path.empty()) {
            std::fprintf(stderr, "错误: --verify-demo 需要 --target 指定目标图\n");
            renderer.destroy();
            app.shutdown();
            return 2;
        }

        shadow::TargetSet targets;
        const shadow::io::Result loaded = shadow::io::load_tgt(target_path, targets);
        if (!loaded.ok()) {
            std::fprintf(stderr, "读取目标图失败: %s\n", loaded.message.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const int size = targets.width();
        std::printf("目标图 %s，%zu 个视图，%dx%d\n\n", target_path.c_str(), targets.count(), size,
                    targets.height());

        shadow::Framebuffer fbo;
        if (!fbo.init(size, size, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        auto render_bits = [&](int axis, const float* dir, std::vector<uint8_t>& bits) {
            fbo.bind();
            glViewport(0, 0, size, size);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render_shadow(axis, size, size, /*binary=*/true, dir);

            std::vector<uint8_t> rgb;
            read_pixels(size, size, fbo.id(), rgb, /*flip_rows=*/false);
            bits.assign(static_cast<size_t>(size) * size, 0);
            for (int p = 0; p < size * size; ++p) {
                bits[static_cast<size_t>(p)] = rgb[static_cast<size_t>(p) * 3] > 128 ? 1 : 0;
            }
        };

        auto iou_of = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
            size_t inter = 0;
            size_t uni = 0;
            for (size_t p = 0; p < a.size(); ++p) {
                if (a[p] && b[p]) ++inter;
                if (a[p] || b[p]) ++uni;
            }
            return uni > 0 ? static_cast<double>(inter) / static_cast<double>(uni) : 1.0;
        };

        // 三盏灯的基准方向（从接影面指向光源）
        const float bases[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}};
        // 各轴用来做偏转的切向
        const float tangents[3][3] = {{0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}};

        const char* names[3] = {"X 面", "Y 面", "Z 面"};
        double iou_axis[3] = {0.0, 0.0, 0.0};
        double iou_tilt[3] = {0.0, 0.0, 0.0};
        int dda_zero_mismatch = 0;

        for (int axis = 0; axis < 3; ++axis) {
            std::vector<uint8_t> axial_bits;
            render_bits(axis, nullptr, axial_bits);

            // 先验证"偏转路径"本身：用 DDA 走一遍 0°（基准方向），
            // 结果必须与轴向查表一致，否则后面"偏转后溃散"的数字毫无意义。
            std::vector<uint8_t> dda_bits;
            render_bits(axis, bases[axis], dda_bits);
            for (size_t p = 0; p < axial_bits.size(); ++p) {
                if (axial_bits[p] != dda_bits[p]) ++dda_zero_mismatch;
            }

            const shadow::Image& target = targets.view(static_cast<size_t>(axis));
            std::vector<uint8_t> tbits(static_cast<size_t>(size) * size, 0);
            for (int p = 0; p < size * size; ++p) {
                tbits[static_cast<size_t>(p)] = target.bytes()[static_cast<size_t>(p)] != 0 ? 1 : 0;
            }
            iou_axis[axis] = iou_of(axial_bits, tbits);

            // 沿切向偏转 30°（tan30 ≈ 0.5774）
            float tilted[3];
            for (int c = 0; c < 3; ++c) {
                tilted[c] = bases[axis][c] + tangents[axis][c] * 0.5774f;
            }
            std::vector<uint8_t> tilt_bits;
            render_bits(axis, tilted, tilt_bits);
            iou_tilt[axis] = iou_of(tilt_bits, tbits);

            std::printf("  %s：正对光 IoU %5.3f   |   灯偏转 30° IoU %5.3f   （下降 %.3f）\n",
                        names[axis], iou_axis[axis], iou_tilt[axis],
                        iou_axis[axis] - iou_tilt[axis]);
        }

        std::printf("\n  偏转路径自校验：DDA 走 0° 与轴向查表的差异像素 %d 个  %s\n",
                    dda_zero_mismatch,
                    dda_zero_mismatch == 0 ? "✓ 两条路径在 0° 完全一致" : "✗ 偏转路径有误");

        double sum_axis = 0.0;
        double sum_tilt = 0.0;
        for (int k = 0; k < 3; ++k) {
            sum_axis += iou_axis[k];
            sum_tilt += iou_tilt[k];
        }
        const double mean_axis = sum_axis / 3.0;
        const double mean_tilt = sum_tilt / 3.0;
        std::printf("\n  平均 IoU：正对光 %.3f，偏转 30° 后 %.3f\n", mean_axis, mean_tilt);

        // 判据：正对光时必须明显吻合（> 0.75），偏转后必须明显变差（下降 > 0.15），
        //       且偏转路径在 0° 时必须与轴向查表完全一致（否则数字不可信）。
        const bool recognizable = mean_axis > 0.75;
        const bool collapses = (mean_axis - mean_tilt) > 0.15;
        const bool path_ok = (dda_zero_mismatch == 0);
        std::printf("  影子可辨认：%s\n", recognizable ? "是 ✓" : "否 ✗");
        std::printf("  偏转后溃散：%s\n", collapses ? "是 ✓" : "否 ✗");
        std::printf("  偏转路径可信：%s\n", path_ok ? "是 ✓" : "否 ✗");

        const bool passed = recognizable && collapses && path_ok;
        std::printf("\n%s\n", passed ? "演示自检通过" : "演示自检未通过");

        fbo.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 色调映射自检 ----
    // 判据：① 开色调映射后纯白像素明显减少、且出现大量中间亮度（滚降）；
    //       ② 泛光强度增大时整帧平均亮度单调上升。
    if (verify_tonemap) {
        const int vw = 320;
        const int vh = 240;
        std::printf("\n===== 色调映射自检 =====\n");
        std::printf("用 2.0 的曝光把画面推过曝，对比开/关色调映射的削顶程度\n\n");

        shadow::Framebuffer ldr;
        if (!ldr.init(vw, vh, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        shadow::PostProcess post;
        if (!post.init(vw, vh, &error)) {
            std::fprintf(stderr, "后处理初始化失败: %s\n", error.c_str());
            ldr.destroy();
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const shadow::CameraParams camera =
            make_camera(225.0f, 16.0f, 5.6f, 45.0f, static_cast<float>(vw) / vh);

        auto render_once = [&](bool tonemap, float bloom, float exposure_value,
                               std::vector<uint8_t>& out) {
            post.bind_scene();
            glViewport(0, 0, vw, vh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render(camera, vw, vh, 0, /*show_room=*/true, 2.4f);

            ldr.bind();
            glViewport(0, 0, vw, vh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            shadow::PostProcess::Settings s;
            s.exposure = exposure_value;
            s.bloom_strength = bloom;
            s.vignette = 0.0f;  // 关掉渐晕，避免干扰亮度统计
            s.tonemap = tonemap;
            post.apply(vw, vh, s);

            read_pixels(vw, vh, ldr.id(), out);
        };

        auto count_white = [&](const std::vector<uint8_t>& rgb) {
            int white = 0;
            for (int p = 0; p < vw * vh; ++p) {
                if (rgb[p * 3] == 255 && rgb[p * 3 + 1] == 255 && rgb[p * 3 + 2] == 255) ++white;
            }
            return white;
        };
        auto count_rolloff = [&](const std::vector<uint8_t>& rgb) {
            int mid = 0;
            for (int p = 0; p < vw * vh; ++p) {
                const int r = rgb[p * 3];
                if (r > 200 && r < 255) ++mid;
            }
            return mid;
        };
        auto mean_luma = [&](const std::vector<uint8_t>& rgb) {
            double sum = 0.0;
            for (int p = 0; p < vw * vh; ++p) {
                sum += 0.299 * rgb[p * 3] + 0.587 * rgb[p * 3 + 1] + 0.114 * rgb[p * 3 + 2];
            }
            return sum / (vw * vh);
        };

        std::vector<uint8_t> on_rgb, off_rgb;
        render_once(true, 0.0f, 2.0f, on_rgb);    // 2.0 曝光：故意推过曝，比较削顶
        render_once(false, 0.0f, 2.0f, off_rgb);

        const int white_on = count_white(on_rgb);
        const int white_off = count_white(off_rgb);
        const int roll_on = count_rolloff(on_rgb);
        const int roll_off = count_rolloff(off_rgb);

        std::printf("  色调映射 开：死白 %5d 像素，滚降区间(200,255) %5d 像素\n", white_on, roll_on);
        std::printf("  色调映射 关：死白 %5d 像素，滚降区间(200,255) %5d 像素\n", white_off,
                    roll_off);

        std::printf("\n  泛光强度对整帧亮度的影响（曝光降到 0.6，留出让泛光体现的余量）：\n");
        const float strengths[3] = {0.0f, 0.8f, 1.6f};
        double means[3] = {0.0, 0.0, 0.0};
        for (int i = 0; i < 3; ++i) {
            std::vector<uint8_t> rgb;
            render_once(true, strengths[i], 0.6f, rgb);
            means[i] = mean_luma(rgb);
            std::printf("    强度 %.1f -> 平均亮度 %.2f\n", strengths[i], means[i]);
        }

        const bool clip_reduced = (white_on < white_off) && (roll_on > roll_off);
        const bool bloom_monotonic = (means[1] > means[0]) && (means[2] > means[1]);
        std::printf("\n  过曝差异：%s\n", clip_reduced ? "开色调映射后死白明显减少 ✓" : "没有明显区别 ✗");
        std::printf("  泛光可调：%s\n", bloom_monotonic ? "亮度随强度单调上升 ✓" : "不单调 ✗");

        const bool passed = clip_reduced && bloom_monotonic;
        std::printf("\n%s\n", passed ? "色调映射自检通过" : "色调映射自检未通过");

        post.destroy();
        ldr.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 软阴影自检：半影宽度必须随光源半径单调变化 ----
    // 用"影子因子"视图（模式 5）测量：统计既不是全亮也不是全暗的灰色像素数，
    // 那就是半影面积。硬阴影下该数字必须为 0。
    if (verify_soft) {
        const int vw = 320;
        const int vh = 240;
        std::printf("\n===== 软阴影自检 =====\n");
        std::printf("用影子因子视图统计半影像素（既非全亮也非全暗的灰色像素）\n\n");

        shadow::Framebuffer fbo;
        if (!fbo.init(vw, vh, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const shadow::CameraParams camera =
            make_camera(225.0f, 16.0f, 5.6f, 45.0f, static_cast<float>(vw) / vh);

        auto measure = [&](float radius, int samples) -> int {
            renderer.set_soft(radius, samples);
            fbo.bind();
            glViewport(0, 0, vw, vh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render(camera, vw, vh, 5, /*show_room=*/true, 2.4f);

            std::vector<uint8_t> rgb;
            read_pixels(vw, vh, fbo.id(), rgb);

            int penumbra = 0;
            for (int p = 0; p < vw * vh; ++p) {
                const int r = rgb[p * 3];
                const int g = rgb[p * 3 + 1];
                const int b = rgb[p * 3 + 2];
                // 模式 5 对墙面输出 vec3(1-s)，三通道严格相等。
                // 用精确相等而不是容差：雕塑边缘的轮廓光近似中性灰（如 79,74,78），
                // 容差稍大就会把它误判成半影。
                if (r != g || g != b) continue;
                if (r > 30 && r < 225) ++penumbra;
            }
            return penumbra;
        };

        const int hard = measure(light_radius, 0);
        std::printf("  硬阴影（样本 0）          半影像素 %5d   %s\n", hard,
                    hard == 0 ? "✓ 无中间灰度" : "✗ 不该有渐变");

        const float radii[5] = {0.05f, 0.10f, 0.20f, 0.35f, 0.50f};
        int counts[5] = {0, 0, 0, 0, 0};
        for (int i = 0; i < 5; ++i) {
            counts[i] = measure(radii[i], 16);
            std::printf("  软阴影 半径 %.2f（16 样本）  半影像素 %5d\n", radii[i], counts[i]);
        }

        bool monotonic = true;
        for (int i = 1; i < 5; ++i) {
            if (counts[i] < counts[i - 1]) monotonic = false;
        }

        std::printf("\n  单调性：%s\n", monotonic ? "半影随半径单调不减 ✓" : "不单调 ✗");
        const bool passed = (hard == 0) && monotonic && counts[4] > counts[0];

        renderer.set_soft(light_radius, soft_samples);
        fbo.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 拖灯自检：连续偏转灯光，影子必须连续变形 ----
    // 判据：相邻两帧的差异不能出现"跳变"（远大于平均水平），
    //       且任何一帧都不能整片发黑（NaN 或着色出错的表现）。
    if (verify_light) {
        const int vw = 320;
        const int vh = 240;
        std::printf("\n===== 拖灯自检 =====\n");
        std::printf("把 +x 墙那盏灯从轴向连续偏转到 0.5 弧度，共 24 步\n\n");

        shadow::Framebuffer fbo;
        if (!fbo.init(vw, vh, &error)) {
            std::fprintf(stderr, "帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        const int steps = 24;
        std::vector<uint8_t> prev_rgb;
        double max_diff_ratio = 0.0;
        double sum_diff_ratio = 0.0;
        int compared = 0;
        bool black_frame = false;

        for (int s = 0; s <= steps; ++s) {
            const float tilt = 0.5f * static_cast<float>(s) / static_cast<float>(steps);
            renderer.set_light_tilt(0, tilt, 0.0f);

            fbo.bind();
            glViewport(0, 0, vw, vh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            const shadow::CameraParams camera = make_camera(225.0f, 16.0f, 5.6f, 45.0f,
                                                            static_cast<float>(vw) / vh);
            renderer.render(camera, vw, vh, 0, /*show_room=*/true, 2.4f);

            std::vector<uint8_t> rgb;
            read_pixels(vw, vh, fbo.id(), rgb);

            size_t bright = 0;
            for (int p = 0; p < vw * vh; ++p) {
                const int lum = rgb[p * 3] * 30 + rgb[p * 3 + 1] * 59 + rgb[p * 3 + 2] * 11;
                if (lum > 20 * 100) ++bright;
            }
            if (bright < 100) black_frame = true;

            if (!prev_rgb.empty()) {
                size_t diff = 0;
                for (int p = 0; p < vw * vh; ++p) {
                    const int d = std::abs(static_cast<int>(rgb[p * 3]) -
                                           static_cast<int>(prev_rgb[p * 3]));
                    if (d > 12) ++diff;
                }
                const double ratio = static_cast<double>(diff) / (vw * vh) * 100.0;
                sum_diff_ratio += ratio;
                ++compared;
                if (ratio > max_diff_ratio) max_diff_ratio = ratio;
                if (s % 4 == 0 || s == steps) {
                    std::printf("  步 %2d  偏转 %.3f 弧度  与上一帧差异 %5.2f%%\n", s, tilt, ratio);
                }
            }
            prev_rgb = rgb;
        }

        const double mean_diff = compared > 0 ? sum_diff_ratio / compared : 0.0;
        std::printf("\n  相邻帧平均差异 %.2f%%，最大 %.2f%%\n", mean_diff, max_diff_ratio);
        std::printf("  黑屏检查：%s\n", black_frame ? "存在黑屏 ✗" : "无黑屏 ✓");

        // 允许个别帧差异大一些（影子边缘扫过），但不能离谱到整屏跳变
        const bool smooth = !black_frame && max_diff_ratio < 25.0;
        std::printf("\n%s\n", smooth ? "拖灯自检通过（影子连续变形）" : "拖灯自检未通过");

        renderer.set_light_tilt(0, 0.0f, 0.0f);
        fbo.destroy();
        renderer.destroy();
        app.shutdown();
        return smooth ? 0 : 1;
    }

    // ---- 影子图对拍：GPU 影子 vs CPU 投影器 ----
    // 这是 S2.4 的核心验证：两套投影实现（求解器的足迹表 / 渲染器的轴向查找）
    // 必须对同一体素网格给出逐像素完全相同的影子。
    if (verify_shadow) {
        const int size = shadow_size;
        std::printf("\n===== 影子图对拍（GPU 正交影子 vs CPU 投影器）=====\n");
        std::printf("图像 %dx%d，网格 %dx%dx%d\n\n", size, size, grid.nx(), grid.ny(), grid.nz());

        const std::vector<shadow::ViewSpec> views = {{shadow::Axis::X, size, size},
                                                     {shadow::Axis::Y, size, size},
                                                     {shadow::Axis::Z, size, size}};
        shadow::Projector projector;
        std::string perr;
        if (!projector.build(grid.nx(), grid.ny(), grid.nz(), views, &perr)) {
            std::fprintf(stderr, "投影表构建失败: %s\n", perr.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        shadow::Framebuffer fbo;
        if (!fbo.init(size, size, &error)) {
            std::fprintf(stderr, "对拍帧缓冲创建失败: %s\n", error.c_str());
            renderer.destroy();
            app.shutdown();
            return 1;
        }

        int total_mismatch = 0;
        for (int axis = 0; axis < 3; ++axis) {
            // CPU 侧：用真实的 Projector 足迹表生成影子图
            shadow::Image cpu_image(size, size, 1, 0);
            for (int z = 0; z < grid.nz(); ++z) {
                for (int y = 0; y < grid.ny(); ++y) {
                    for (int x = 0; x < grid.nx(); ++x) {
                        if (grid.get(x, y, z) == 0) continue;
                        const size_t v = projector.voxel_index(x, y, z);
                        for (size_t i = projector.begin(axis, v); i < projector.end(axis, v); ++i) {
                            cpu_image.bytes()[projector.pixels()[i]] = 255;
                        }
                    }
                }
            }

            // GPU 侧：正交影子图
            fbo.bind();
            glViewport(0, 0, size, size);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render_shadow(axis, size, size);

            std::vector<uint8_t> rgb;
            read_pixels(size, size, fbo.id(), rgb, /*flip_rows=*/false);

            int mismatch = 0;
            int cpu_on = 0;
            int gpu_on = 0;
            for (int i = 0; i < size * size; ++i) {
                const bool c = cpu_image.bytes()[i] != 0;
                const bool g = rgb[static_cast<size_t>(i) * 3] > 128;
                if (c) ++cpu_on;
                if (g) ++gpu_on;
                if (c != g) ++mismatch;
            }

            const char* names[3] = {"X 视图", "Y 视图", "Z 视图"};
            std::printf("  %s: CPU 影子 %6d 像素 / GPU 影子 %6d 像素 / 不一致 %d  %s\n",
                        names[axis], cpu_on, gpu_on, mismatch, mismatch == 0 ? "通过" : "失败");
            total_mismatch += mismatch;
        }

        std::printf("\n合计不一致 %d 像素\n", total_mismatch);
        const bool passed = total_mismatch == 0;
        std::printf("%s\n", passed ? "影子图对拍通过（两套投影实现完全一致）"
                                   : "影子图对拍未通过");

        fbo.destroy();
        renderer.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 验证模式：多方位角对拍，验完即退出 ----
    if (verify_mode) {
        const int size = 256;
        if (!offscreen.init(size, size, &error)) {
            std::fprintf(stderr, "验证用帧缓冲创建失败: %s\n", error.c_str());
            app.shutdown();
            return 1;
        }

        std::printf("\n===== DDA 自动对拍（GPU vs CPU 稠密采样）=====\n");
        std::printf("分辨率 %dx%d，网格 %d³，每光线 %d 采样点\n\n", size, size, grid.nx(),
                    verify_samples);

        // 解析球体的投影半径：sin(θ)=R/d，NDC 半径 = tan(θ)/tan(fov/2)
        const double sphere_radius = 0.62;
        const double sin_theta = sphere_radius / static_cast<double>(distance);
        const double tan_theta = sin_theta / std::sqrt(std::max(1e-9, 1.0 - sin_theta * sin_theta));
        const double ndc_radius = tan_theta / static_cast<double>(std::tan(fov * 0.5 * kPi / 180.0));
        const double analytic_radius_px = ndc_radius * (size / 2.0);
        std::printf("解析球体投影半径 %.1f 像素（用于对照，体素化本身有约 %.1f 像素的量化误差）\n\n",
                    analytic_radius_px,
                    (2.0 / grid.nx()) / (distance * std::tan(fov * 0.5 * kPi / 180.0)) * (size / 2.0));

        int total_mismatch = 0;
        int total_max_distance = 0;
        int total_isolated = 0;
        int total_holes = 0;
        size_t total_pixels = 0;

        for (int step = 0; step < 8; ++step) {
            const float az = static_cast<float>(step) * 45.0f;
            const shadow::CameraParams camera =
                make_camera(az, elevation, distance, fov, 1.0f);

            offscreen.bind();
            glViewport(0, 0, size, size);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.render(camera, size, size, 1);  // 几何对拍用纯色，不受光照影响

            std::vector<uint8_t> rgb;
            read_pixels(size, size, offscreen.id(), rgb);
            const shadow::CompareResult result =
                shadow::compare_with_reference(grid, camera, size, size, rgb, verify_samples);

            const double mismatch_ratio =
                result.total > 0
                    ? 100.0 * static_cast<double>(result.mismatched) / static_cast<double>(result.total)
                    : 0.0;
            std::printf(
                "  方位角 %5.1f°  命中 GPU %6zu / CPU %6zu  半径 %5.1f  不一致 %4zu (%5.2f%%)  "
                "离轮廓最远 %zu 像素  孤立 %zu  空洞 %2zu  %s\n",
                az, result.gpu_hits, result.cpu_hits, result.measured_radius, result.mismatched,
                mismatch_ratio, result.max_boundary_distance, result.isolated, result.holes,
                (result.holes == 0 && result.isolated == 0) ? "通过" : "失败");

            total_mismatch += static_cast<int>(result.mismatched);
            total_max_distance =
                std::max(total_max_distance, static_cast<int>(result.max_boundary_distance));
            total_isolated += static_cast<int>(result.isolated);
            total_holes += static_cast<int>(result.holes);
            total_pixels += result.total;
        }

        const double total_ratio = total_pixels > 0
                                       ? 100.0 * static_cast<double>(total_mismatch) /
                                             static_cast<double>(total_pixels)
                                       : 0.0;
        std::printf("\n合计: 不一致 %d 像素 (%.3f%%)，离轮廓最远 %d 像素，孤立不一致 %d，空洞 %d\n",
                    total_mismatch, total_ratio, total_max_distance, total_isolated, total_holes);
        const bool passed = total_holes == 0 && total_isolated == 0;
        std::printf("%s\n", passed ? "DDA 对拍通过" : "DDA 对拍未通过");

        renderer.destroy();
        offscreen.destroy();
        app.shutdown();
        return passed ? 0 : 1;
    }

    // ---- 交互模式 ----
    // 命令行给的 azimuth/elevation/distance 作为初始值，之后由鼠标改动
    shadow::PostProcess post;
    if (!post.init(fb_width, fb_height, &error)) {
        std::fprintf(stderr, "后处理初始化失败: %s\n", error.c_str());
        renderer.destroy();
        offscreen.destroy();
        app.shutdown();
        return 1;
    }
    shadow::PostProcess::Settings post_settings;
    post_settings.exposure = exposure;
    post_settings.bloom_strength = bloom_strength;
    post_settings.vignette = vignette;
    post_settings.tonemap = (tonemap_on == 1);
    std::printf("后处理: 色调映射 %s，曝光 %.2f，泛光 %.2f，渐晕 %.2f\n",
                post_settings.tonemap ? "开" : "关", exposure, bloom_strength, vignette);

    Interaction interaction;
    interaction.ui.azimuth = azimuth;
    interaction.ui.elevation = elevation;
    interaction.ui.distance = distance;
    interaction.ui.fov = fov;
    interaction.ui.soft_samples = soft_samples;
    interaction.ui.ao_samples = ao_samples;
    interaction.ui.ao_radius = ao_radius;
    interaction.ui.light_radius = light_radius;
    interaction.ui.tonemap = (tonemap_on == 1);
    interaction.ui.exposure = exposure;
    interaction.ui.bloom = bloom_strength;
    interaction.ui.vignette = vignette;
    interaction.renderer = &renderer;
    interaction.ui.view_mode = initial_view;
    interaction.ui.has_trace = replay_loaded;
    interaction.ui.trace_flips = static_cast<int>(replay_trace.size());
    interaction.ui.replay_progress = replay_progress_initial;
    interaction.ui.replay_playing = replay_play_initial;
    interaction.ui.has_conflict = conflict_loaded;
    interaction.ui.show_conflict = show_conflict_initial;
    interaction.ui.conflict_missing = static_cast<int>(conflict_stats.total_missing());
    interaction.ui.conflict_extra = static_cast<int>(conflict_stats.total_extra());
    // 即使不开 UI（--no-ui）也要能显示冲突染色
    if (conflict_loaded && show_conflict_initial) renderer.set_show_conflict(true);
    if (cli_light_set) {
        interaction.ui.light_tilt[cli_light_index][0] = cli_light_tilt[0];
        interaction.ui.light_tilt[cli_light_index][1] = cli_light_tilt[1];
        renderer.set_light_tilt(cli_light_index, cli_light_tilt[0], cli_light_tilt[1]);
    }
    if (show_room && initial_view == 0) interaction.ui.view_mode = 0;
    glfwSetWindowUserPointer(app.window(), &interaction);
    glfwSetMouseButtonCallback(app.window(), on_mouse_button);
    glfwSetCursorPosCallback(app.window(), on_cursor_pos);
    glfwSetScrollCallback(app.window(), on_scroll);
    glfwSetKeyCallback(app.window(), on_key);

    std::printf("\n交互：左键拖动转相机 / 右键拖动移动当前灯 / 滚轮缩放\n");
    std::printf("      1/2/3 = 正视图(X/Y/Z)，4 = 自由环绕，0 或 ESC = 舞台，R 复位，Tab 换灯\n");

    // ---- ImGui ----
    const bool ui_enabled = !no_ui && !demo_mode && record_dir.empty();
    shadow::PictureInPicture pip;
    if (ui_enabled) {
        if (!pip.init(160, &error)) {
            std::fprintf(stderr, "画中画初始化失败: %s\n", error.c_str());
            post.destroy();
            renderer.destroy();
            offscreen.destroy();
            app.shutdown();
            return 1;
        }
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::StyleColorsDark();
        shadow::load_cjk_font(16.0f);
        ImGui_ImplGlfw_InitForOpenGL(app.window(), true);
        ImGui_ImplOpenGL3_Init("#version 330");
        std::printf("参数面板已启用（--no-ui 可关闭）\n");
    }

    // 演示动画：三盏灯依次亮起，三张图依次浮现
    const auto demo_begin = std::chrono::steady_clock::now();
    auto ramp = [](double t, double t0, double t1) -> float {
        if (t <= t0) return 0.0f;
        if (t >= t1) return 1.0f;
        const double u = (t - t0) / (t1 - t0);
        return static_cast<float>(u * u * (3.0 - 2.0 * u));  // smoothstep
    };
    if (demo_mode) {
        std::printf("\n演示动画开始：%.1f 秒，三盏灯依次点亮\n", demo_seconds);
        interaction.ui.view_mode = 0;
    }
    if (!record_dir.empty()) {
        if (!demo_mode) {
            std::fprintf(stderr, "错误: --record 需要配合 --demo 使用\n");
            post.destroy();
            renderer.destroy();
            offscreen.destroy();
            app.shutdown();
            return 2;
        }
        std::error_code ec;
        fs::create_directories(record_dir, ec);
        if (!fs::exists(record_dir)) {
            std::fprintf(stderr, "错误: 无法创建录制目录 %s\n", record_dir.c_str());
            post.destroy();
            renderer.destroy();
            offscreen.destroy();
            app.shutdown();
            return 1;
        }
        std::printf("逐帧录制到 %s，%d FPS，共约 %d 帧\n", record_dir.c_str(), record_fps,
                    static_cast<int>(demo_seconds * record_fps));
    }

    // 回放状态
    int applied_flips = static_cast<int>(replay_trace.size());
    auto replay_begin = std::chrono::steady_clock::now();
    double replay_last = 0.0;

    // 起始进度若不是 100%，先把状态调过去，避免第一帧显示终态
    if (replay_loaded && replay_progress_initial < 0.999f) {
        applied_flips = -1;  // 强制在首帧按进度重建
    }

    int frame = 0;
    // 渐进累积器：按渲染尺寸（可能是 --shot-size 指定的高清尺寸）初始化
    shadow::Accumulator accumulator;
    bool accum_ready = false;
    RenderState last_state;
    auto accum_reset = [&]() {
        if (accumulator.samples() != 0) accumulator.reset();
    };
    // Halton(2,3) 低差异序列：比随机抖动分布更均匀，收敛更快
    auto halton = [](int index, int base) {
        float f = 1.0f;
        float r = 0.0f;
        int i = index;
        while (i > 0) {
            f /= static_cast<float>(base);
            r += f * static_cast<float>(i % base);
            i /= base;
        }
        return r;
    };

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

        // 渲染尺寸：截图时可以指定比窗口更大的分辨率
        const int rw = shot_width > 0 ? shot_width : current_width;
        const int rh = shot_height > 0 ? shot_height : current_height;
        if (rw != offscreen.width() || rh != offscreen.height()) {
            if (!offscreen.init(rw, rh, &error)) {
                std::fprintf(stderr, "重建离屏缓冲失败: %s\n", error.c_str());
                break;
            }
        }

        const int mode = interaction.ui.view_mode;
        const bool ortho_view = (mode >= 1 && mode <= 3);

        // ---- 回放：按进度重建占据状态并重新上传 ----
        if (replay_loaded) {
            const double now =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - replay_begin)
                    .count();
            const double dt = std::clamp(now - replay_last, 0.0, 0.2);
            replay_last = now;

            if (interaction.ui.replay_playing) {
                interaction.ui.replay_progress += static_cast<float>(dt) * 0.18f;
                if (interaction.ui.replay_progress >= 1.0f) {
                    interaction.ui.replay_progress = 1.0f;
                    interaction.ui.replay_playing = false;
                }
            }

            const int want =
                static_cast<int>(interaction.ui.replay_progress *
                                     static_cast<float>(replay_trace.size()) +
                                 0.5f);
            // 重建占据状态要重算法线纹理并整块上传，成本不低。
            // 因此把状态更新限到 30Hz，渲染本身仍跑满帧率——两者解耦。
            static double last_grid_update = 0.0;
            const bool time_ok = (now - last_grid_update) >= (1.0 / 30.0);
            if (want != applied_flips && (time_ok || want == 0 || want == static_cast<int>(replay_trace.size()))) {
                std::vector<uint8_t> occ;
                replay_trace.apply_to(occ, static_cast<size_t>(want));
                shadow::VoxelGrid g(grid.nx(), grid.ny(), grid.nz(), 1, 0);
                for (size_t i = 0; i < occ.size(); ++i) {
                    g.bytes()[i] = occ[i] != 0 ? 255 : 0;
                }
                std::string gerr;
                if (renderer.set_grid(g, &gerr)) {
                    applied_flips = want;
                    last_grid_update = now;
                } else {
                    std::fprintf(stderr, "回放上传失败: %s\n", gerr.c_str());
                }
            }
        }

        // ---- 参数面板：每帧先把 UI 上的改动同步给渲染器，保证"改完下一帧就生效" ----
        if (ui_enabled) {
            // 画中画先渲染（它绑定自己的帧缓冲，必须在主场景之前或之后都行，
            // 这里放前面，避免污染后面主场景的绑定状态）
            if (interaction.ui.show_pip) pip.render(renderer);

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();

            const float frame_time = ImGui::GetIO().DeltaTime;
            const float fps_now = frame_time > 1e-6f ? 1.0f / frame_time : 0.0f;
            shadow::draw_ui(interaction.ui, pip.texture(), pip.thumb_size(), current_width,
                            current_height, fps_now);

            renderer.set_soft(interaction.ui.light_radius, interaction.ui.soft_samples);
            renderer.set_ao(interaction.ui.ao_radius, interaction.ui.ao_samples);
            for (int k = 0; k < 3; ++k) {
                renderer.set_light_tilt(k, interaction.ui.light_tilt[k][0],
                                        interaction.ui.light_tilt[k][1]);
            }
            if (!demo_mode) {
                renderer.set_light_power(interaction.ui.light_power[0],
                                         interaction.ui.light_power[1],
                                         interaction.ui.light_power[2]);
            }
            post_settings.tonemap = interaction.ui.tonemap;
            post_settings.exposure = interaction.ui.exposure;
            post_settings.bloom_strength = interaction.ui.bloom;
            post_settings.vignette = interaction.ui.vignette;
            renderer.set_show_conflict(interaction.ui.show_conflict && conflict_loaded);
        }

        if (demo_mode) {
            // 时间轴：0.6s 前全暗 → X 灯 2.0s 亮起 → Z 灯 3.4s → 地面灯 4.8s → 之后缓慢环绕
            // 录制时用帧号驱动时间（而不是墙钟），保证逐帧确定、不受掉帧影响
            double elapsed = 0.0;
            if (!record_dir.empty()) {
                elapsed = static_cast<double>(frame) / static_cast<double>(record_fps);
            } else {
                elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                                        demo_begin)
                              .count();
            }
            const float px = ramp(elapsed, 0.6, 2.0);
            const float pz = ramp(elapsed, 2.0, 3.4);
            const float py = ramp(elapsed, 3.4, 4.8);
            renderer.set_light_power(px, py, pz);
            // 全部点亮后相机缓慢环绕，给镜头一点呼吸感
            const double drift = std::clamp((elapsed - 4.8) / 3.2, 0.0, 1.0);
            interaction.ui.azimuth = 225.0f + static_cast<float>(drift) * 10.0f;

            if (elapsed >= demo_seconds) {
                std::printf("演示动画结束\n");
                break;
            }
        }

        if (direct_mode) {
            shadow::Framebuffer::unbind();
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        } else if (ortho_view) {
            // 正视图不做后处理：它的用途是和 CPU 三视图逐像素对照
            offscreen.bind();
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }

        if (ortho_view) {
            // 视角②：正交正视图。用居中的正方形视口，避免图像被拉伸
            const int side = std::min(rw, rh);
            glViewport((rw - side) / 2, (rh - side) / 2, side, side);
            renderer.render_shadow(mode - 1, side, side, /*binary=*/false);
        } else if (!direct_mode) {
            // 3D 场景：HDR -> 亚像素抖动 -> 渐进累积 -> 后处理
            if (!accum_ready || accumulator.width() != rw || accumulator.height() != rh) {
                if (!accumulator.init(rw, rh, &error)) {
                    std::fprintf(stderr, "累积缓冲初始化失败: %s\n", error.c_str());
                    break;
                }
                accum_ready = true;
            }

            // 相机或参数一动就重新开始累积，否则会拖着旧样本造成拖影
            const RenderState cur_state = make_state(interaction.ui, post_settings, applied_flips);
            const bool state_changed = !same_state(last_state, cur_state);
            if (state_changed) accum_reset();
            last_state = cur_state;

            // 截图时一次累积多个样本；交互时每帧一个
            const bool shooting = (!screenshot_path.empty() && frame == 0);
            const int want = shooting ? std::max(1, accum_samples) : 1;
            const int cap = shooting ? want : 256;  // 交互时累积到 256 个样本就停

            const shadow::CameraParams camera =
                make_camera(interaction.ui.azimuth, interaction.ui.elevation,
                            interaction.ui.distance, interaction.ui.fov,
                            static_cast<float>(rw) / static_cast<float>(rh));
            const bool room = (mode == 0);

            unsigned int source_texture = post.scene_texture();
            if ((state_changed && !shooting) || !interaction.ui.accumulate) {
                // 相机正在动：累积每帧都会被重置，索性不累积、也不经过累积缓冲，
                // 直接把场景纹理交给后处理——交互帧率与 S4.3 之前持平。
                post.prepare(rw, rh);
                post.bind_scene();
                glViewport(0, 0, rw, rh);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                renderer.render(camera, rw, rh, shade_mode, room, room_half, 0.0f, 0.0f);
            } else {
                for (int s = 0; s < want; ++s) {
                    if (!shooting && accumulator.samples() >= cap) break;
                    const int idx = accumulator.samples() + 1;
                    // Halton(2,3) 抖动：一个像素内的低差异分布
                    const float jx = halton(idx, 2) - 0.5f;
                    const float jy = halton(idx, 3) - 0.5f;

                    post.prepare(rw, rh);  // 必须先对齐尺寸，否则场景纹理会在渲染后被重建
                    post.bind_scene();
                    glViewport(0, 0, rw, rh);
                    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                    glClear(GL_COLOR_BUFFER_BIT);
                    renderer.render(camera, rw, rh, shade_mode, room, room_half, jx, jy);
                    accumulator.add(post.scene_texture(), rw, rh);
                }
                source_texture = accumulator.texture();
            }

            // 合成到 LDR 缓冲（色调映射 + 泛光 + 渐晕）
            offscreen.bind();
            glViewport(0, 0, rw, rh);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            post.apply(rw, rh, post_settings, source_texture);
            if (accum_ready) interaction.ui.accum_now = accumulator.samples();
        }

        if (!direct_mode) {
            // UI 也画进离屏缓冲：这样 --screenshot 截出来的图会带上界面。
            // 高分辨率截图时不画 UI：ImGui 的坐标系跟着窗口走，画进更大的缓冲会错位。
            if (ui_enabled && rw == current_width && rh == current_height) {
                ImGui::Render();
                offscreen.bind();
                glViewport(0, 0, rw, rh);
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            }

            std::vector<uint8_t> rgb;
            if ((!screenshot_path.empty() && frame == 0) || !record_dir.empty()) {
                read_pixels(rw, rh, offscreen.id(), rgb);
            }
            if (!screenshot_path.empty() && frame == 0) {
                if (write_png(screenshot_path, rw, rh, rgb)) {
                    std::printf("已写出截图: %s（%dx%d，%d 个累积样本）\n", screenshot_path.c_str(), rw,
                                rh, accumulator.samples());
                } else {
                    std::fprintf(stderr, "警告: 截图写入失败 %s\n", screenshot_path.c_str());
                }
            }
            if (!record_dir.empty()) {
                char name[512];
                std::snprintf(name, sizeof(name), "%s/frame_%04d.png", record_dir.c_str(), frame);
                if (!write_png(name, rw, rh, rgb)) {
                    std::fprintf(stderr, "警告: 录制帧写入失败 %s\n", name);
                }
            }
            // 渲染分辨率与窗口一致时才 blit 到屏幕；高分辨率截图不闪屏
            if (rw == current_width && rh == current_height) {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, offscreen.id());
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glBlitFramebuffer(0, 0, rw, rh, 0, 0, current_width, current_height,
                                  GL_COLOR_BUFFER_BIT, GL_NEAREST);
            }
        }

        // ---- direct 模式下 UI 直接画到默认帧缓冲 ----
        if (ui_enabled && direct_mode) {
            ImGui::Render();
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, current_width, current_height);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        }

        app.swap();
        ++frame;

        if (frames > 0 && frame >= frames) break;
    }

    const unsigned int gl_error = glGetError();
    if (gl_error != GL_NO_ERROR) {
        std::fprintf(stderr, "警告: 存在未处理的 GL 错误 0x%x\n", gl_error);
    }

    if ((demo_mode || replay_loaded || frames > 0) && frame > 0) {
        const double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - demo_begin).count();
        std::printf("共渲染 %d 帧，用时 %.2f 秒，平均帧率 %.1f FPS\n", frame, elapsed,
                    frame / (elapsed > 1e-6 ? elapsed : 1.0));
    }

    if (ui_enabled) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        pip.destroy();
    }

    renderer.destroy();
    offscreen.destroy();
    app.shutdown();

    std::printf("已渲染 %d 帧，正常退出\n", frame);
    return 0;
}
