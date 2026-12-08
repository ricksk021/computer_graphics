#include "app/ui_panel.h"

#include "imgui.h"

#include <cstdint>
#include <cstdio>

namespace shadow {
namespace {

// 一行视角按钮，点中哪个就把 view_mode 设成哪个
bool view_buttons(int& view_mode) {
    bool changed = false;
    const char* labels[5] = {"舞台全景", "正视图 X", "正视图 Y", "正视图 Z", "自由环绕"};
    for (int i = 0; i < 5; ++i) {
        if (i > 0 && i != 2) ImGui::SameLine();
        const bool active = (view_mode == i);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.26f, 0.45f, 0.75f, 1.0f));
        if (ImGui::Button(labels[i])) {
            view_mode = i;
            changed = true;
        }
        if (active) ImGui::PopStyleColor();
    }
    return changed;
}

// 一个角落小窗：无标题栏、不可移动、不可缩放
void corner_window(const char* name, ImVec2 pos, int thumb, unsigned int texture, int axis) {
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(static_cast<float>(thumb), static_cast<float>(thumb) + 4.0f),
                             ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2, 2));
    ImGui::Begin(name, nullptr, flags);
    // 图集是横向三格，用 UV 选出第 axis 格
    const float u0 = static_cast<float>(axis) / 3.0f;
    const float u1 = static_cast<float>(axis + 1) / 3.0f;
    ImGui::Image(reinterpret_cast<ImTextureID>(static_cast<intptr_t>(texture)),
                 ImVec2(static_cast<float>(thumb), static_cast<float>(thumb)),
                 ImVec2(u0, 0.0f), ImVec2(u1, 1.0f));
    ImGui::End();
    ImGui::PopStyleVar();
}

}  // namespace

bool load_cjk_font(float size_px) {
    // 依次尝试：Windows 字体（WSL 下可直读）→ 常见 Linux 中文字体
    const char* candidates[] = {
        "/mnt/c/Windows/Fonts/simhei.ttf",
        "/mnt/c/Windows/Fonts/simkai.ttf",
        "/mnt/c/Windows/Fonts/Deng.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/arphic/uming.ttc",
    };

    ImGuiIO& io = ImGui::GetIO();
    for (const char* path : candidates) {
        std::FILE* probe = std::fopen(path, "rb");
        if (probe == nullptr) continue;
        std::fclose(probe);

        ImFontConfig config;
        config.OversampleH = 2;
        config.OversampleV = 2;
        ImFont* font = io.Fonts->AddFontFromFileTTF(path, size_px, &config,
                                                    io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        if (font != nullptr) {
            std::printf("界面字体: %s（%.0fpx）\n", path, size_px);
            return true;
        }
    }
    std::printf("警告: 没找到中文字体，界面里的中文会显示成问号\n");
    std::printf("      可安装 fonts-wqy-zenhei，或确保 /mnt/c/Windows/Fonts/simhei.ttf 可读\n");
    return false;
}

bool draw_ui(UiState& state, unsigned int pip_texture, int pip_thumb, int screen_width,
             int screen_height, float fps) {    bool changed = false;

    // ---- 主面板 ----
    if (state.show_panel) {
        // 用 Always 而不是 FirstUseEver：第一帧的 DisplaySize 可能还没就绪，
        // FirstUseEver 会把窗口定位到屏幕外，之后就再也不出现了。
        ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(320, 560), ImGuiCond_Always);
        ImGui::Begin("光影雕塑 · 控制面板", &state.show_panel);

        // 注意别用生僻字："帧"不在 ImGui 的常用字库里，会显示成问号
        ImGui::Text("%.1f FPS（%dx%d）", fps, screen_width, screen_height);
        ImGui::Separator();

        if (ImGui::CollapsingHeader("视角", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (view_buttons(state.view_mode)) changed = true;
            ImGui::Checkbox("画中画（三个角落小窗）", &state.show_pip);
            ImGui::TextDisabled("键 1/2/3 正视图，0 或 ESC 回舞台");
        }

        if (ImGui::CollapsingHeader("相机", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::SliderFloat("方位角", &state.azimuth, 0.0f, 360.0f, "%.0f°");
            changed |= ImGui::SliderFloat("仰角", &state.elevation, -80.0f, 80.0f, "%.0f°");
            changed |= ImGui::SliderFloat("距离", &state.distance, 1.6f, 14.0f, "%.2f");
            changed |= ImGui::SliderFloat("视场角", &state.fov, 20.0f, 90.0f, "%.0f°");
        }

        if (ImGui::CollapsingHeader("灯光", ImGuiTreeNodeFlags_DefaultOpen)) {
            const char* names[3] = {"X 灯（左墙）", "地面灯", "Z 灯（右墙）"};
            for (int k = 0; k < 3; ++k) {
                ImGui::PushID(k);
                ImGui::TextUnformatted(names[k]);
                changed |= ImGui::SliderFloat("偏转 A", &state.light_tilt[k][0], -0.55f, 0.55f,
                                              "%.2f");
                changed |= ImGui::SliderFloat("偏转 B", &state.light_tilt[k][1], -0.55f, 0.55f,
                                              "%.2f");
                changed |= ImGui::SliderFloat("亮度", &state.light_power[k], 0.0f, 1.0f, "%.2f");
                ImGui::PopID();
            }
            if (ImGui::Button("灯光复位")) {
                for (int k = 0; k < 3; ++k) {
                    state.light_tilt[k][0] = 0.0f;
                    state.light_tilt[k][1] = 0.0f;
                    state.light_power[k] = 1.0f;
                }
                changed = true;
            }
        }

        if (ImGui::CollapsingHeader("渲染质量", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::SliderInt("软阴影样本", &state.soft_samples, 0, 32);
            changed |= ImGui::SliderFloat("光源半径", &state.light_radius, 0.0f, 1.0f, "%.2f");
            changed |= ImGui::SliderInt("AO 样本", &state.ao_samples, 0, 16);
            changed |= ImGui::SliderFloat("AO 半径", &state.ao_radius, 0.05f, 1.0f, "%.2f");
            ImGui::TextDisabled("样本 0 = 关闭");
        }

        if (ImGui::CollapsingHeader("冲突分析", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (!state.has_conflict) {
                ImGui::TextDisabled("未加载目标图（用 --conflict <tgt>）");
            } else {
                changed |= ImGui::Checkbox("在墙面上标出冲突", &state.show_conflict);
                ImGui::Text("该亮却暗 %d 像素", state.conflict_missing);
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.3f, 1.0f), "红");
                ImGui::Text("该暗却亮 %d 像素", state.conflict_extra);
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.4f, 0.55f, 0.95f, 1.0f), "蓝");
            }
        }

        if (ImGui::CollapsingHeader("渐进累积", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::Checkbox("静止时累积抗锯齿", &state.accumulate);
            if (state.accumulate) {
                ImGui::Text("当前样本数 %d", state.accum_now);
            } else {
                ImGui::TextDisabled("已关闭（每帧单样本）");
            }
            ImGui::TextDisabled("相机一移动就自动重置");
        }

        if (ImGui::CollapsingHeader("优化过程回放", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (!state.has_trace) {
                ImGui::TextDisabled("未加载翻转日志（用 --trace 生成）");
            } else {
                ImGui::Text("共 %d 次翻转，当前 %.1f%%", state.trace_flips,
                            state.replay_progress * 100.0f);
                if (ImGui::Button(state.replay_playing ? "暂停" : "播放")) {
                    state.replay_playing = !state.replay_playing;
                }
                ImGui::SameLine();
                if (ImGui::Button("回到开始")) {
                    state.replay_playing = false;
                    state.replay_progress = 0.0f;
                    changed = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("跳到结束")) {
                    state.replay_playing = false;
                    state.replay_progress = 1.0f;
                    changed = true;
                }
                if (ImGui::SliderFloat("进度", &state.replay_progress, 0.0f, 1.0f, "%.3f")) {
                    state.replay_playing = false;  // 手动拖动时暂停，避免打架
                    changed = true;
                }
            }
        }

        if (ImGui::CollapsingHeader("后处理", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::Checkbox("ACES 色调映射", &state.tonemap);
            changed |= ImGui::SliderFloat("曝光", &state.exposure, 0.2f, 2.5f, "%.2f");
            changed |= ImGui::SliderFloat("泛光", &state.bloom, 0.0f, 2.0f, "%.2f");
            changed |= ImGui::SliderFloat("渐晕", &state.vignette, 0.0f, 1.0f, "%.2f");
        }

        ImGui::Separator();
        if (ImGui::Button("全部复位")) {
            state = UiState{};
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("R 键同样可复位");

        ImGui::End();
    }

    // ---- 三个角落小窗 ----
    if (state.show_pip && pip_thumb > 0) {
        const float t = static_cast<float>(pip_thumb);
        const float margin = 10.0f;
        const float right = static_cast<float>(screen_width) - t - margin;
        const float bottom = static_cast<float>(screen_height) - t - margin;
        corner_window("##pip_x", ImVec2(right, margin), pip_thumb, pip_texture, 0);
        corner_window("##pip_y", ImVec2(right, margin + t + 6.0f), pip_thumb, pip_texture, 1);
        corner_window("##pip_z", ImVec2(right, margin + 2.0f * (t + 6.0f)), pip_thumb, pip_texture,
                      2);
        (void)bottom;
    }

    return changed;
}

}  // namespace shadow
