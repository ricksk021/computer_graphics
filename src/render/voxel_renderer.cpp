#include "render/voxel_renderer.h"

#include <GL/glew.h>

#include <vector>

namespace shadow {
namespace {

constexpr const char* kVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPos;
void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// Amanatides–Woo 体素遍历（3D DDA）。
// 在 [0,1]³ 的归一化空间里步进，tMax 记录"到下一个格子边界还有多远"，
// 每步选 tMax 最小的轴前进一格——这样不会漏格，也不会重复访问。
constexpr const char* kFragmentShader = R"(#version 330 core
out vec4 FragColor;

uniform sampler3D uVoxels;
uniform vec3  uGridRes;
uniform vec2  uRes;
uniform vec3  uCamPos;
uniform vec3  uCamForward;
uniform vec3  uCamRight;
uniform vec3  uCamUp;
uniform float uTanHalfFov;
uniform float uAspect;

// 除零保护：分量为 0 时返回一个极大的值，保证该轴永远不会被选中
vec3 safe_div(vec3 a, vec3 b) {
    return vec3(
        abs(b.x) < 1e-9 ? 1e30 : a.x / b.x,
        abs(b.y) < 1e-9 ? 1e30 : a.y / b.y,
        abs(b.z) < 1e-9 ? 1e30 : a.z / b.z);
}

void main() {
    vec2 ndc = (gl_FragCoord.xy / uRes) * 2.0 - 1.0;
    vec3 rd = normalize(uCamForward +
                        uTanHalfFov * (ndc.x * uAspect * uCamRight + ndc.y * uCamUp));
    vec3 ro = uCamPos;

    // 背景：很暗的渐变，与物体的暖亮色拉开一个数量级的亮度差
    vec3 background = vec3(0.02, 0.024, 0.036) +
                      vec3(0.025, 0.018, 0.010) * (gl_FragCoord.y / uRes.y);

    // 与 [-1,1]³ 求交（slab 法）
    vec3 inv = safe_div(vec3(1.0), rd);
    vec3 ta = (-1.0 - ro) * inv;
    vec3 tb = ( 1.0 - ro) * inv;
    vec3 tmin = min(ta, tb);
    vec3 tmax = max(ta, tb);
    float tEnter = max(max(tmin.x, tmin.y), tmin.z);
    float tExit  = min(min(tmax.x, tmax.y), tmax.z);

    if (tExit <= max(tEnter, 0.0)) {
        FragColor = vec4(background, 1.0);
        return;
    }
    tEnter = max(tEnter, 0.0);

    // 进入点：世界 -> [0,1]
    vec3 p = (ro + rd * tEnter + 1.0) * 0.5;
    vec3 dir01 = rd * 0.5;

    ivec3 N = ivec3(uGridRes);
    ivec3 cell = clamp(ivec3(floor(p * uGridRes)), ivec3(0), N - 1);

    ivec3 stp = ivec3(sign(dir01));
    vec3 tDelta = safe_div(vec3(1.0), abs(dir01));
    vec3 nextBoundary = (vec3(cell) + max(vec3(stp), vec3(0.0))) / uGridRes;
    vec3 tMax = safe_div(nextBoundary - p, dir01);

    bool hit = false;
    const int MAX_STEPS = 768;  // 覆盖到 256³ 网格的对角线
    for (int i = 0; i < MAX_STEPS; ++i) {
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, N))) break;
        if (texelFetch(uVoxels, cell, 0).r > 0.5) { hit = true; break; }

        if (tMax.x < tMax.y && tMax.x < tMax.z) {
            cell.x += stp.x;
            tMax.x += tDelta.x;
        } else if (tMax.y < tMax.z) {
            cell.y += stp.y;
            tMax.y += tDelta.y;
        } else {
            cell.z += stp.z;
            tMax.z += tDelta.z;
        }
    }

    if (!hit) {
        FragColor = vec4(background, 1.0);
        return;
    }

    // S2.2 阶段只做深度色调，法线与光照在 S2.3 接入
    float tint = 0.78 + 0.22 * exp(-tEnter * 0.35);
    FragColor = vec4(vec3(0.95, 0.72, 0.45) * tint, 1.0);
}
)";

}  // namespace

VoxelRenderer::~VoxelRenderer() { destroy(); }

bool VoxelRenderer::init(std::string* error) {
    if (!triangle_.init(error)) return false;
    if (!program_.build(kVertexShader, kFragmentShader, error)) return false;
    return true;
}

void VoxelRenderer::destroy() {
    triangle_.destroy();
    program_.destroy();
    if (texture_ != 0) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    grid_res_[0] = grid_res_[1] = grid_res_[2] = 0;
}

bool VoxelRenderer::set_grid(const VoxelGrid& grid, std::string* error) {
    if (!grid.valid()) {
        if (error) *error = "体素网格无效";
        return false;
    }
    if (grid.channels() != 1) {
        if (error) *error = "渲染器当前只支持单通道体素网格";
        return false;
    }

    if (texture_ == 0) {
        glGenTextures(1, &texture_);
        if (texture_ == 0) {
            if (error) *error = "创建 3D 纹理失败";
            return false;
        }
    }

    glBindTexture(GL_TEXTURE_3D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, grid.nx(), grid.ny(), grid.nz(), 0, GL_RED,
                 GL_UNSIGNED_BYTE, grid.data());
    // 体素要显示为硬边方块，必须用最近邻采样
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    const GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        if (error) *error = "上传 3D 纹理时出错，GL 错误码 " + std::to_string(err);
        return false;
    }

    grid_res_[0] = grid.nx();
    grid_res_[1] = grid.ny();
    grid_res_[2] = grid.nz();
    return true;
}

void VoxelRenderer::render(const CameraParams& camera, int width, int height) {
    if (!ready() || width <= 0 || height <= 0) return;

    program_.use();

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_3D, texture_);
    glUniform1i(program_.uniform("uVoxels"), 0);

    glUniform3f(program_.uniform("uGridRes"), static_cast<float>(grid_res_[0]),
                static_cast<float>(grid_res_[1]), static_cast<float>(grid_res_[2]));
    glUniform2f(program_.uniform("uRes"), static_cast<float>(width), static_cast<float>(height));
    glUniform3f(program_.uniform("uCamPos"), camera.position[0], camera.position[1],
                camera.position[2]);
    glUniform3f(program_.uniform("uCamForward"), camera.forward[0], camera.forward[1],
                camera.forward[2]);
    glUniform3f(program_.uniform("uCamRight"), camera.right[0], camera.right[1], camera.right[2]);
    glUniform3f(program_.uniform("uCamUp"), camera.up[0], camera.up[1], camera.up[2]);
    glUniform1f(program_.uniform("uTanHalfFov"), camera.tan_half_fov);
    glUniform1f(program_.uniform("uAspect"), camera.aspect);

    triangle_.draw();
}

}  // namespace shadow
