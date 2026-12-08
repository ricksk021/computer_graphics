// ImGui 参数面板 + 画中画小窗（视角④）。
//
// 设计上刻意把"状态"和"绘制"分开：
//   UiState 是纯数据，main_gui 持有它并每帧同步给渲染器；
//   draw_ui() 只负责画控件、收集改动，不碰 GL 状态。
// 这样 Phase 5 若要换布局或加控件，不需要动渲染代码。
#pragma once

#include <string>

namespace shadow {

struct UiState {
    // 视角
    int view_mode = 0;  // 0 舞台 / 1-3 正视图 / 4 自由环绕

    // 相机
    float azimuth = 225.0f;
    float elevation = 16.0f;
    float distance = 5.6f;
    float fov = 45.0f;

    // 灯光
    float light_tilt[3][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}};
    float light_power[3] = {1.0f, 1.0f, 1.0f};
    float light_radius = 0.25f;

    // 渲染质量。默认开软阴影与 AO：演示用的就是这套（S4.1 调定）
    int soft_samples = 12;
    int ao_samples = 8;
    float ao_radius = 0.25f;

    // 后处理
    bool tonemap = true;
    float exposure = 1.0f;
    // 泛光默认压到 0.25：默认值 0.55 时墙面的光晕会把影子边缘"糊"掉
    float bloom = 0.25f;
    float vignette = 0.3f;

    // 画中画
    bool show_pip = true;
    bool show_panel = true;

    // 渐进累积（S4.3）：相机静止时逐帧抖动累积抗锯齿
    bool accumulate = true;
    int accum_now = 0;  // 当前已累积的样本数（主程序每帧写入，仅供显示）

    // 冲突分析（S4.4）
    bool show_conflict = false;
    bool has_conflict = false;
    int conflict_missing = 0;  // 该亮却暗（红）
    int conflict_extra = 0;    // 该暗却亮（蓝）

    // 优化过程回放（S4.2）。has_trace 由主程序在加载日志后置位。
    bool has_trace = false;
    int trace_flips = 0;
    bool replay_playing = false;
    float replay_progress = 1.0f;  // 0..1，1 = 最终状态
};

// 画整个界面。返回 true 表示本帧有任何参数被改动。
// pip_texture 是三格横向图集，pip_thumb 是每格边长。
bool draw_ui(UiState& state, unsigned int pip_texture, int pip_thumb, int screen_width,
             int screen_height, float fps);

// 加载中文字体。ImGui 自带字体只有拉丁字形，不加载的话界面里的中文全是"?"。
// 按候选路径依次尝试（WSL 下可直接读 Windows 字体）；全部失败时返回 false，
// 调用方应提示用户——此时界面仍可用，但中文会显示为问号。
bool load_cjk_font(float size_px = 16.0f);

}  // namespace shadow
