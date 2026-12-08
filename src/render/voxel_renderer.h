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

    // 在已绑定的帧缓冲上渲染一帧。体素网格映射到世界坐标 [-1,1]³。
    void render(const CameraParams& camera, int width, int height);

    bool ready() const { return program_.id() != 0 && texture_ != 0; }

private:
    FullscreenTriangle triangle_;
    ShaderProgram program_;
    unsigned int texture_ = 0;
    int grid_res_[3] = {0, 0, 0};
};

}  // namespace shadow
