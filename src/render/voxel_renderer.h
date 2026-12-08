// 体素渲染器：把体素网格上传成 3D 纹理，用全屏着色器做 DDA 光线步进。
//
// 为什么用光线步进而不是三角网格 + 光栅化：
//   * 几何本身就是体素，步进是它的"原生"表示，没有离散化误差；
//   * 阴影天然正确——不需要阴影贴图的分辨率、偏移、漏光那一堆问题；
//   * 代码量极小：没有顶点缓冲、没有场景图、没有索引。
#pragma once

#include "core/voxel.h"
#include "render/dda_reference.h"  // CameraParams
#include "render/gl_app.h"

#include <string>

namespace shadow {

class VoxelRenderer {
public:
    VoxelRenderer() = default;
    ~VoxelRenderer();

    VoxelRenderer(const VoxelRenderer&) = delete;
    VoxelRenderer& operator=(const VoxelRenderer&) = delete;

    bool init(std::string* error);
    void destroy();

    // 上传体素网格（只支持单通道）。重复调用会重建纹理。
    bool set_grid(const VoxelGrid& grid, std::string* error);

    // 着色模式：0 = 法线光照；1 = 纯色（几何对拍用）；2 = 法线可视化；3 = 表面点可视化
    // show_room = true 时额外渲染三面墙与地面（墙上有对应轴向光的影子）
    // jitter_x/jitter_y 是亚像素偏移（像素单位），渐进累积抗锯齿用；默认 0 不影响其他调用。
    void render(const CameraParams& camera, int width, int height, int shade_mode = 0,
                bool show_room = false, float room_half = 2.4f, float jitter_x = 0.0f,
                float jitter_y = 0.0f);

    // 灯光的横向偏转（弧度）。索引 0/1/2 对应 +x 墙 / 地面 / +z 墙，
    // 每项是 (切向1, 切向2) 的偏移量。全 0 时严格轴向，与求解器的投影一致。
    void set_light_tilt(int index, float t1, float t2);
    float light_tilt(int index, int component) const {
        return light_tilt_[index & 3][component & 1];
    }

    // 软阴影与 AO 参数。soft_samples <= 0 时是硬阴影（等价于 S2.4），ao_samples <= 0 时关闭 AO。
    void set_soft(float light_radius, int samples);
    void set_ao(float radius, int samples);
    int soft_samples() const { return soft_samples_; }
    float light_radius() const { return light_radius_; }

    // 三盏灯的强度（0..1）。演示时逐个点亮：灯关着时墙面只剩环境光、影子不可见。
    void set_light_power(float x, float y, float z);

    // 冲突分析（S4.4）：atlas 是三张视图横向拼接的图，宽 3*w、高 h，
    // 像素值 0 = 正确，1 = 该暗却亮（多余影子），2 = 该亮却暗（缺失影子）。
    // 打开后墙面会按冲突类型染成蓝/红。
    void set_conflict_map(const std::vector<uint8_t>& atlas, int w, int h);
    void set_show_conflict(bool on) { show_conflict_ = on; }
    bool has_conflict_map() const { return conflict_texture_ != 0; }

    // 正交影子图：渲染"视图 axis 上的影子"到当前帧缓冲（不经过相机）。
    // 像素 (i,j) 与 CPU 投影器的采样规则严格一致：像素中心映射回体素索引后沿轴查找。
    // 这是 S2.4 交叉验证的核心——GPU 结果必须与 CPU 求解器的三视图逐像素相同。
    bool init_shadow_pass(std::string* error);
    // binary = true 输出纯黑白（对拍用），false 按墙面配色（显示用）。
    // direction 非空时按该光方向做三维遍历（灯被偏转时用）；为空则走轴向查表，
    // 后者与 CPU 投影器逐像素等价，是 S2.4 的对拍基准。
    // origin_x/origin_y：视口在帧缓冲中的偏移（画中画把它渲染到横向图集的某一格时用）。
    void render_shadow(int axis, int width, int height, bool binary = true,
                       const float* direction = nullptr, int origin_x = 0, int origin_y = 0);

    bool ready() const { return program_.id() != 0 && texture_ != 0; }

private:
    FullscreenTriangle triangle_;
    ShaderProgram program_;

    // 正交影子图用的独立着色器（不含相机，纯粹按像素索引查占据场）
    ShaderProgram shadow_program_;

    // 精确占据场：DDA 用它做命中判定（texelFetch 不受过滤影响）
    unsigned int texture_ = 0;

    // 预平滑的密度场：用于确认表面位置
    unsigned int density_texture_ = 0;

    // 预计算的法线场（RGB，编码为 0.5 + 0.5 * n）。
    // 在 CPU 上对模糊密度做中心差分再归一化，着色器只需一次 LINEAR 采样；
    // 这样法线的平滑性由纹理插值保证，不依赖片元着色器里逐像素求梯度的数值细节。
    unsigned int normal_texture_ = 0;

    int grid_res_[3] = {0, 0, 0};

    // 三盏灯的横向偏转
    float light_tilt_[3][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}};

    // 软阴影 / AO
    float light_radius_ = 0.25f;
    int soft_samples_ = 12;  // 默认开软阴影（演示配置）
    float ao_radius_ = 0.25f;
    int ao_samples_ = 8;     // 默认开 AO

    float light_power_[3] = {1.0f, 1.0f, 1.0f};

    unsigned int conflict_texture_ = 0;
    int conflict_w_ = 0;
    int conflict_h_ = 0;
    bool show_conflict_ = false;
};

}  // namespace shadow
