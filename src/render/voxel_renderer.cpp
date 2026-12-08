#include "render/voxel_renderer.h"

#include <GL/glew.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace shadow {
namespace {

// 可分离盒式模糊，重复几次近似高斯。
// 只用于求法线的密度场——DDA 的命中判定仍用精确的 0/1 占据场。
std::vector<uint8_t> blur_density(const VoxelGrid& grid, int radius, int passes) {
    const int nx = grid.nx();
    const int ny = grid.ny();
    const int nz = grid.nz();
    const size_t total = static_cast<size_t>(nx) * ny * nz;

    std::vector<float> a(total, 0.0f);
    std::vector<float> b(total, 0.0f);
    for (size_t i = 0; i < total; ++i) {
        a[i] = grid.data()[i] != 0 ? 1.0f : 0.0f;
    }

    auto index = [&](int x, int y, int z) {
        return (static_cast<size_t>(z) * ny + static_cast<size_t>(y)) * nx + static_cast<size_t>(x);
    };
    auto clamp_i = [](int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); };

    for (int pass = 0; pass < passes; ++pass) {
        // X 方向
        for (int z = 0; z < nz; ++z) {
            for (int y = 0; y < ny; ++y) {
                for (int x = 0; x < nx; ++x) {
                    float sum = 0.0f;
                    for (int d = -radius; d <= radius; ++d) {
                        sum += a[index(clamp_i(x + d, 0, nx - 1), y, z)];
                    }
                    b[index(x, y, z)] = sum / static_cast<float>(2 * radius + 1);
                }
            }
        }
        // Y 方向
        for (int z = 0; z < nz; ++z) {
            for (int y = 0; y < ny; ++y) {
                for (int x = 0; x < nx; ++x) {
                    float sum = 0.0f;
                    for (int d = -radius; d <= radius; ++d) {
                        sum += b[index(x, clamp_i(y + d, 0, ny - 1), z)];
                    }
                    a[index(x, y, z)] = sum / static_cast<float>(2 * radius + 1);
                }
            }
        }
        // Z 方向
        for (int z = 0; z < nz; ++z) {
            for (int y = 0; y < ny; ++y) {
                for (int x = 0; x < nx; ++x) {
                    float sum = 0.0f;
                    for (int d = -radius; d <= radius; ++d) {
                        sum += a[index(x, y, clamp_i(z + d, 0, nz - 1))];
                    }
                    b[index(x, y, z)] = sum / static_cast<float>(2 * radius + 1);
                }
            }
        }
        std::swap(a, b);
    }

    std::vector<uint8_t> out(total, 0);
    for (size_t i = 0; i < total; ++i) {
        const float v = a[i] * 255.0f;
        out[i] = static_cast<uint8_t>(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v));
    }
    return out;
}


// 在 CPU 上由平滑密度场计算每体素的法线（中心差分 + 归一化，编码成 0.5 + 0.5*n）。
std::vector<uint8_t> compute_normals(const std::vector<uint8_t>& density, int nx, int ny, int nz) {
    std::vector<uint8_t> out(static_cast<size_t>(nx) * ny * nz * 3, 128);

    auto at = [&](int x, int y, int z) -> float {
        const int cx = x < 0 ? 0 : (x >= nx ? nx - 1 : x);
        const int cy = y < 0 ? 0 : (y >= ny ? ny - 1 : y);
        const int cz = z < 0 ? 0 : (z >= nz ? nz - 1 : z);
        const size_t i =
            (static_cast<size_t>(cz) * ny + static_cast<size_t>(cy)) * nx + static_cast<size_t>(cx);
        return static_cast<float>(density[i]) * (1.0f / 255.0f);
    };

    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                // 密度内部为 1、外部为 0，梯度指向内侧，所以法线取负梯度
                const float gx = at(x - 1, y, z) - at(x + 1, y, z);
                const float gy = at(x, y - 1, z) - at(x, y + 1, z);
                const float gz = at(x, y, z - 1) - at(x, y, z + 1);
                const float len = std::sqrt(gx * gx + gy * gy + gz * gz);

                float n0 = 0.0f, n1 = 0.0f, n2 = 0.0f;
                if (len > 1e-6f) {
                    n0 = gx / len;
                    n1 = gy / len;
                    n2 = gz / len;
                }

                const size_t i = (static_cast<size_t>(z) * ny + static_cast<size_t>(y)) * nx + x;
                out[i * 3 + 0] = static_cast<uint8_t>((n0 * 0.5f + 0.5f) * 255.0f + 0.5f);
                out[i * 3 + 1] = static_cast<uint8_t>((n1 * 0.5f + 0.5f) * 255.0f + 0.5f);
                out[i * 3 + 2] = static_cast<uint8_t>((n2 * 0.5f + 0.5f) * 255.0f + 0.5f);
            }
        }
    }
    return out;
}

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
uniform sampler3D uDensity;
uniform sampler3D uNormals;
uniform vec3  uGridRes;
uniform vec2  uRes;
uniform vec3  uCamPos;
uniform vec3  uCamForward;
uniform vec3  uCamRight;
uniform vec3  uCamUp;
uniform float uTanHalfFov;
uniform float uAspect;
uniform vec2  uJitter;      // 亚像素抖动（像素单位），渐进累积用
uniform int   uShadeMode;   // 0 = 光照，1 = 纯色，2 = 法线可视化，3 = 表面点
uniform int   uShowRoom;    // 1 = 显示三面墙与地面
uniform float uRoomHalf;    // 房间半尺寸
uniform vec3  uLight0;      // 三盏灯的方向（从墙指向光源，已归一化）
uniform vec3  uLight1;
uniform vec3  uLight2;
uniform int   uSoftSamples;  // 软阴影样本数；<= 0 表示硬阴影
uniform float uLightRadius;  // 光源圆盘半径
uniform int   uAoSamples;    // AO 采样数；<= 0 表示关闭
uniform float uAoRadius;     // AO 短射线长度
uniform vec3  uLightPower;   // 三盏灯的强度（0..1），演示时逐个点亮
uniform sampler2D uConflict;  // 冲突图：三视图横向拼接，0=正确 1=该暗却亮 2=该亮却暗
uniform int   uShowConflict;  // 1 = 打开冲突染色

// 前向声明：定义在 safe_div 之后（GLSL 330 支持函数原型）
bool occluded(vec3 ro, vec3 rd, ivec3 n, float max_t);

// 构造与给定方向垂直的两个切向
void basis(vec3 dir, out vec3 t1, out vec3 t2) {
    vec3 up = abs(dir.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    t1 = normalize(cross(up, dir));
    t2 = cross(dir, t1);
}

// 软阴影：把光源当成一个半径 uLightRadius 的圆盘，在盘上取 uSoftSamples 个
// 低差异样本，统计被挡的比例。样本数 <= 0 时退化为硬阴影（与 S2.4 完全一致）。
float wall_shadow(vec3 p, vec3 light_dir, ivec3 n) {
    if (uSoftSamples <= 0) {
        return occluded(p + light_dir * 0.002, light_dir, n, 0.0) ? 1.0 : 0.0;
    }

    vec3 t1, t2;
    basis(light_dir, t1, t2);

    const float light_dist = 4.0;  // 光源到墙的名义距离，只影响角尺寸
    const int MAXS = 32;
    int count = uSoftSamples > MAXS ? MAXS : uSoftSamples;

    float blocked = 0.0;
    for (int i = 0; i < MAXS; ++i) {
        if (i >= count) break;
        // 黄金角螺旋：低差异、不需要随机数，结果稳定不闪烁
        float fi = float(i) + 0.5;
        float r = sqrt(fi / float(count)) * uLightRadius;
        float theta = fi * 2.39996323;
        vec3 offset = (t1 * cos(theta) + t2 * sin(theta)) * r;
        vec3 dir = normalize(light_dir * light_dist + offset);
        if (occluded(p + dir * 0.002, dir, n, 0.0)) blocked += 1.0;
    }
    return blocked / float(count);
}

// 环境光遮蔽：法线半球上取短射线，被挡的比例越高说明越"凹"
float ambient_occlusion(vec3 p, vec3 n, ivec3 grid) {
    if (uAoSamples <= 0) return 0.0;

    vec3 t1, t2;
    basis(n, t1, t2);

    const int MAXS = 16;
    int count = uAoSamples > MAXS ? MAXS : uAoSamples;

    float occ = 0.0;
    for (int i = 0; i < MAXS; ++i) {
        if (i >= count) break;
        float fi = float(i) + 0.5;
        // 余弦加权的半球采样（重要性采样，更符合 AO 的积分）
        float r = sqrt(fi / float(count));
        float theta = fi * 2.39996323;
        vec2 disk = vec2(cos(theta), sin(theta)) * r;
        vec3 dir = normalize(t1 * disk.x + t2 * disk.y + n * (0.35 + 0.65 * r));

        if (occluded(p + n * 0.004, dir, grid, uAoRadius)) occ += 1.0;
    }
    return occ / float(count);
}

// 墙面着色：axis 指明这面墙接收哪个轴向光的影子
// axis 0 -> +x 墙，axis 2 -> +z 墙，axis 1 -> 地面（竖直方向的灯）
vec3 shade_wall(int axis, vec3 p) {
    ivec3 n3 = ivec3(uGridRes);
    vec3 light_dir = (axis == 0) ? uLight0 : ((axis == 1) ? uLight1 : uLight2);
    light_dir = normalize(light_dir);

    // shadowed: 0 = 全亮，1 = 全暗；软阴影下是中间值，半影因此是渐变的
    float shadowed = wall_shadow(p, light_dir, n3);
    float lit = 1.0 - shadowed;

    // 灯的强度：0 时墙面只剩环境光，影子也就看不出来（演示里"灯亮起、图浮现"就靠它）
    float power = (axis == 0) ? uLightPower.x : ((axis == 1) ? uLightPower.y : uLightPower.z);

    // 墙面/地面的微弱纵向明暗，给房间一点体积感
    float ambient = 0.26 + 0.14 * clamp(p.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 base = (axis == 1) ? vec3(0.72, 0.70, 0.66) : vec3(0.86, 0.84, 0.80);
    vec3 color = base * (ambient * 0.42 + power * lit * (ambient * 0.58 + 0.55));

    // 冲突分析：把墙面点映射回该视图的目标图像像素，按冲突类型染色。
    // 映射约定与投影器一致：X 视图 u<-y v<-z；Y 视图 u<-x v<-z；Z 视图 u<-x v<-y。
    if (uShowConflict == 1) {
        vec2 uv;
        if (axis == 0) {
            uv = vec2(p.y, p.z) * 0.5 + 0.5;
        } else if (axis == 1) {
            uv = vec2(p.x, p.z) * 0.5 + 0.5;
        } else {
            uv = vec2(p.x, p.y) * 0.5 + 0.5;
        }
        // 三张视图横向拼在一张纹理里
        // 图集里存的是字节值 0/1/2，采样后会被归一化成 0..1，
        // 所以必须乘回 255 才能和阈值比较（否则 1/255 永远小于 0.5）。
        // 用 textureLod 而不是 texture：这个函数里有多处提前 return，
        // 采样点处在发散控制流中，texture() 依赖的隐式导数是未定义的。
        float code = textureLod(uConflict, vec2((float(axis) + clamp(uv.x, 0.0, 1.0)) / 3.0,
                                                clamp(uv.y, 0.0, 1.0)), 0.0).r * 255.0;
        if (code > 0.5 && code < 1.5) {
            // 该暗却亮：多出来的影子
            color = mix(color, vec3(0.15, 0.35, 0.95), 0.75);
        } else if (code >= 1.5) {
            // 该亮却暗：缺失的影子
            color = mix(color, vec3(0.95, 0.18, 0.15), 0.75);
        }
    }

    return color;
}

// 除零保护：分量为 0 时返回一个极大的值，保证该轴永远不会被选中
vec3 safe_div(vec3 a, vec3 b) {
    return vec3(
        abs(b.x) < 1e-9 ? 1e30 : a.x / b.x,
        abs(b.y) < 1e-9 ? 1e30 : a.y / b.y,
        abs(b.z) < 1e-9 ? 1e30 : a.z / b.z);
}

// 沿任意方向做体素遍历，判断该点是否被挡住。
// max_t > 0 时只走这么远（AO 的短射线用）；<= 0 表示走到底。
bool occluded(vec3 ro, vec3 rd, ivec3 n, float max_t) {
    vec3 inv = safe_div(vec3(1.0), rd);
    vec3 ta = (-1.0 - ro) * inv;
    vec3 tb = (1.0 - ro) * inv;
    float tEnter = max(max(min(ta.x, tb.x), min(ta.y, tb.y)), min(ta.z, tb.z));
    float tExit = min(min(max(ta.x, tb.x), max(ta.y, tb.y)), max(ta.z, tb.z));
    if (max_t > 0.0) tExit = min(tExit, max_t);
    if (tExit <= max(tEnter, 0.0)) return false;
    tEnter = max(tEnter, 0.0);

    vec3 p = (ro + rd * tEnter + 1.0) * 0.5;
    vec3 d01 = rd * 0.5;
    ivec3 cell = clamp(ivec3(floor(p * uGridRes)), ivec3(0), n - 1);
    ivec3 stp = ivec3(sign(d01));
    vec3 tDelta = safe_div(vec3(1.0) / uGridRes, abs(d01));
    vec3 nextB = (vec3(cell) + max(vec3(stp), vec3(0.0))) / uGridRes;
    vec3 tMax = safe_div(nextB - p, d01);

    for (int i = 0; i < 768; ++i) {
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, n))) return false;
        if (texelFetch(uVoxels, cell, 0).r > 0.5) return true;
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
    return false;
}


void main() {
    // uJitter 是亚像素偏移（单位：像素），渐进累积时逐帧换一个位置，
    // 累积多帧就等价于在一个像素内多点采样 -> 抗锯齿。
    vec2 ndc = ((gl_FragCoord.xy + uJitter) / uRes) * 2.0 - 1.0;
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

    bool box_valid = (tExit > max(tEnter, 0.0));
    tEnter = max(tEnter, 0.0);

    bool hit = false;
    float tHit = 0.0;

    if (box_valid) {
    // 进入点：世界 -> [0,1]
    vec3 p = (ro + rd * tEnter + 1.0) * 0.5;
    vec3 dir01 = rd * 0.5;

    ivec3 N = ivec3(uGridRes);
    ivec3 cell = clamp(ivec3(floor(p * uGridRes)), ivec3(0), N - 1);

    ivec3 stp = ivec3(sign(dir01));
    // 坐标空间是 [0,1]，跨一个体素的距离是 1/N，因此相邻边界的时间差是 (1/N)/|dir01|。
    // 注意这里必须带 1/N：漏掉它会让 tMax 每次跳 N 个体素的距离，
    // 虽然格子仍然逐格前进（命中判定不受影响），但累计出的 tHit 会完全错误。
    vec3 tDelta = safe_div(vec3(1.0) / uGridRes, abs(dir01));
    vec3 nextBoundary = (vec3(cell) + max(vec3(stp), vec3(0.0))) / uGridRes;
    vec3 tMax = safe_div(nextBoundary - p, dir01);

    const int MAX_STEPS = 768;  // 覆盖到 256³ 网格的对角线
    for (int i = 0; i < MAX_STEPS; ++i) {
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, N))) break;
        if (texelFetch(uVoxels, cell, 0).r > 0.5) { hit = true; break; }

        if (tMax.x < tMax.y && tMax.x < tMax.z) {
            tHit = tMax.x;
            cell.x += stp.x;
            tMax.x += tDelta.x;
        } else if (tMax.y < tMax.z) {
            tHit = tMax.y;
            cell.y += stp.y;
            tMax.y += tDelta.y;
        } else {
            tHit = tMax.z;
            cell.z += stp.z;
            tMax.z += tDelta.z;
        }
    }

    }  // if (box_valid)

    // ---- 房间：三面墙 + 地面（解析平面）----
    // 正交光下影子形状与墙的距离无关，所以墙放远一点只是为了视觉上不贴着雕塑；
    // 但影子的查表必须仍用 [-1,1]³ 的归一化坐标，才能和 CPU 投影器的结果一致。
    float tWall = 1e30;
    int wall_axis = -2;  // -1 = 地面，0/1/2 = 对应轴向的墙
    if (uShowRoom == 1) {
        float R = uRoomHalf;
        float floor_y = -1.35;

        if (abs(rd.x) > 1e-6) {
            float t = (R - ro.x) / rd.x;
            if (t > 0.0 && t < tWall) {
                vec3 q = ro + rd * t;
                if (q.y >= floor_y && q.y <= R && abs(q.z) <= R) { tWall = t; wall_axis = 0; }
            }
        }
        // 三块接影面：+x 墙、+z 墙、地面（地面接收竖直方向的灯）
        // 不用天花板：从开放角看进去时它挡光且看不见，三面"墙"里换成立面更实用
        if (abs(rd.z) > 1e-6) {
            float t = (R - ro.z) / rd.z;
            if (t > 0.0 && t < tWall) {
                vec3 q = ro + rd * t;
                if (q.y >= floor_y && q.y <= R && abs(q.x) <= R) { tWall = t; wall_axis = 2; }
            }
        }
        if (abs(rd.y) > 1e-6) {
            float t = (floor_y - ro.y) / rd.y;
            if (t > 0.0 && t < tWall) {
                vec3 q = ro + rd * t;
                if (abs(q.x) <= R && abs(q.z) <= R) { tWall = t; wall_axis = 1; }
            }
        }
    }

    float tVox = hit ? (tEnter + tHit) : 1e30;

    if (tWall < tVox) {
        vec3 wall_p = ro + rd * tWall;
        if (uShadeMode == 5) {
            // 诊断：影子因子（白 = 被照到，黑 = 全暗）。半影呈现为中间灰度。
            vec3 ldir = (wall_axis == 0) ? uLight0 : ((wall_axis == 1) ? uLight1 : uLight2);
            float s = wall_shadow(wall_p, normalize(ldir), ivec3(uGridRes));
            FragColor = vec4(vec3(1.0 - s), 1.0);
        } else {
            FragColor = vec4(shade_wall(wall_axis, wall_p), 1.0);
        }
        return;
    }

    if (!hit) {
        FragColor = vec4(background, 1.0);
        return;
    }

    if (uShadeMode == 1) {
        // 几何对拍专用：与 S2.2 完全一致的纯色，保证命中判定阈值仍然有效
        float tint = 0.78 + 0.22 * exp(-tEnter * 0.35);
        FragColor = vec4(vec3(0.95, 0.72, 0.45) * tint, 1.0);
        return;
    }

    // ---- 表面点 ----
    // 注意：循环里累计的 tHit 是**相对进入点**的偏移量（tMax 由进入点起算），
    // 绝对时间要加上 tEnter。漏掉 tEnter 会把采样点推到盒子外面去。
    float tAbs = tEnter + tHit;
    vec3 surf01 = ((ro + rd * tAbs) + 1.0) * 0.5;

    // 沿射线二分求"平滑密度 = 0.5"的等值面：落在等值面上采法线既平滑又准确
    float voxel_t = 2.0 / uGridRes.x;  // 一个体素对应的世界 t
    float tLo = tAbs - 2.0 * voxel_t;  // 外面
    float tHi = tAbs + 1.0 * voxel_t;  // 里面
    for (int i = 0; i < 8; ++i) {
        float tMid = 0.5 * (tLo + tHi);
        vec3 q01 = ((ro + rd * tMid) + 1.0) * 0.5;
        if (texture(uDensity, q01).r < 0.5) {
            tLo = tMid;
        } else {
            tHi = tMid;
        }
    }
    surf01 = ((ro + rd * (0.5 * (tLo + tHi))) + 1.0) * 0.5;

    // 法线从预计算的法线纹理里取，用 LINEAR 采样：
    // 相邻体素的法线在纹理里被插值，表面上的法线因而随像素连续变化，
    // 球面明暗不会出现按体素分块的台阶。
    vec3 normal = texture(uNormals, surf01).rgb * 2.0 - 1.0;
    if (length(normal) < 1e-4) {
        normal = -rd;  // 退化时退回朝相机的方向
    } else {
        normal = normalize(normal);
    }

    if (uShadeMode == 2) {
        // 诊断：把法线画成颜色
        FragColor = vec4(normal * 0.5 + 0.5, 1.0);
        return;
    }
    if (uShadeMode == 3) {
        // 诊断：把表面点画成颜色（应随像素连续变化）
        FragColor = vec4(surf01, 1.0);
        return;
    }

    vec3 view_dir = -rd;  // 表面指向相机
    float ndv = clamp(dot(normal, view_dir), 0.0, 1.0);

    // 头灯：光源与相机同向，因此"法线朝向相机时最亮"这条性质可以直接验证
    float ndl = ndv;
    float ambient = 0.26;
    float rim = pow(1.0 - ndv, 3.0);

    // 环境光遮蔽：法线半球上的短射线，凹处变暗。
    // 同时衰减环境光与轮廓光，否则凹缝里只剩轮廓光、看起来反而更亮。
    vec3 world_pos = surf01 * 2.0 - 1.0;
    float ao = ambient_occlusion(world_pos, normal, ivec3(uGridRes));
    float ao_factor = 1.0 - 0.90 * ao;

    vec3 albedo = vec3(0.92, 0.74, 0.52);
    vec3 color = albedo * (ambient * ao_factor + 0.82 * ndl) +
                 vec3(0.30, 0.36, 0.55) * rim * 0.35 * (0.25 + 0.75 * ao_factor);

    // 轻微距离衰减，让前后层次分得开
    color *= 0.88 + 0.12 * exp(-tAbs * 0.25);

    FragColor = vec4(color, 1.0);
}
)";

constexpr const char* kShadowShader = R"(#version 330 core
out vec4 FragColor;

uniform sampler3D uVoxels;
uniform vec3  uGridRes;
uniform vec2  uRes;
uniform int   uAxis;   // 0 = X, 1 = Y, 2 = Z
uniform int   uBinary; // 1 = 纯黑白（对拍用），0 = 按墙面配色（显示用）
uniform int   uUseDir; // 1 = 按 uShadowDir 方向遍历（灯被偏转时用）；0 = 轴向查表
uniform vec3  uShadowDir;
uniform vec2  uViewportOrigin; // 视口左下角在帧缓冲中的位置（画中画用）

// 从墙面点沿给定方向遍历，判断是否被挡。
// 轴向时（uUseDir = 0）不走这里，以保证与 CPU 投影器的逐像素一致性。
bool march_occluded(vec3 ro, vec3 rd, ivec3 n) {
    vec3 inv = vec3(abs(rd.x) < 1e-9 ? 1e30 : 1.0 / rd.x,
                    abs(rd.y) < 1e-9 ? 1e30 : 1.0 / rd.y,
                    abs(rd.z) < 1e-9 ? 1e30 : 1.0 / rd.z);
    vec3 ta = (-1.0 - ro) * inv;
    vec3 tb = (1.0 - ro) * inv;
    float tEnter = max(max(min(ta.x, tb.x), min(ta.y, tb.y)), min(ta.z, tb.z));
    float tExit = min(min(max(ta.x, tb.x), max(ta.y, tb.y)), max(ta.z, tb.z));
    if (tExit <= max(tEnter, 0.0)) return false;
    tEnter = max(tEnter, 0.0);

    vec3 p = (ro + rd * tEnter + 1.0) * 0.5;
    vec3 d01 = rd * 0.5;
    vec3 res = uGridRes;
    ivec3 cell = clamp(ivec3(floor(p * res)), ivec3(0), n - 1);
    ivec3 stp = ivec3(sign(d01));
    vec3 tDelta = vec3(abs(d01.x) < 1e-9 ? 1e30 : (1.0 / res.x) / abs(d01.x),
                       abs(d01.y) < 1e-9 ? 1e30 : (1.0 / res.y) / abs(d01.y),
                       abs(d01.z) < 1e-9 ? 1e30 : (1.0 / res.z) / abs(d01.z));
    vec3 nextB = (vec3(cell) + max(vec3(stp), vec3(0.0))) / res;
    vec3 tMax = vec3(abs(d01.x) < 1e-9 ? 1e30 : (nextB.x - p.x) / d01.x,
                     abs(d01.y) < 1e-9 ? 1e30 : (nextB.y - p.y) / d01.y,
                     abs(d01.z) < 1e-9 ? 1e30 : (nextB.z - p.z) / d01.z);

    for (int i = 0; i < 1024; ++i) {
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, n))) return false;
        if (texelFetch(uVoxels, cell, 0).r > 0.5) return true;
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
    return false;
}

void main() {
    // 与 CPU 投影器完全一致的采样：像素中心 -> [0,1] -> 体素索引
    // 注意要减去视口原点：gl_FragCoord 是相对帧缓冲的，画中画渲染在偏右的视口里
    vec2 uv = (gl_FragCoord.xy - uViewportOrigin) / uRes;
    ivec3 n = ivec3(uGridRes);

    // 视图轴 -> (u 轴, v 轴) 的映射与 Projector::project_rect 相同：
    //   X: u<-y, v<-z ;  Y: u<-x, v<-z ;  Z: u<-x, v<-y
    ivec2 idx;
    if (uAxis == 0) {
        idx = ivec2(int(floor(uv.x * uGridRes.y)), int(floor(uv.y * uGridRes.z)));
    } else if (uAxis == 1) {
        idx = ivec2(int(floor(uv.x * uGridRes.x)), int(floor(uv.y * uGridRes.z)));
    } else {
        idx = ivec2(int(floor(uv.x * uGridRes.x)), int(floor(uv.y * uGridRes.y)));
    }
    idx = clamp(idx, ivec2(0), ivec2(n.x - 1, n.y - 1));

    bool shadowed = false;
    if (uUseDir == 1) {
        // 灯被偏转：从接影面上的点沿光照方向做真正的三维遍历
        vec3 p01;
        if (uAxis == 0) {
            p01 = vec3(1.0, (float(idx.x) + 0.5) / uGridRes.y, (float(idx.y) + 0.5) / uGridRes.z);
        } else if (uAxis == 1) {
            p01 = vec3((float(idx.x) + 0.5) / uGridRes.x, 0.0, (float(idx.y) + 0.5) / uGridRes.z);
        } else {
            p01 = vec3((float(idx.x) + 0.5) / uGridRes.x, (float(idx.y) + 0.5) / uGridRes.y, 1.0);
        }
        vec3 world_p = p01 * 2.0 - 1.0;
        shadowed = march_occluded(world_p + uShadowDir * 0.002, normalize(uShadowDir), n);
    } else {
        // 轴向查表（与 CPU 投影器逐像素等价）
        const int MAX = 512;
        if (uAxis == 0) {
            for (int x = n.x - 1; x >= 0 && x < MAX; --x) {
                if (texelFetch(uVoxels, ivec3(x, idx.x, idx.y), 0).r > 0.5) { shadowed = true; break; }
            }
        } else if (uAxis == 1) {
            for (int y = n.y - 1; y >= 0 && y < MAX; --y) {
                if (texelFetch(uVoxels, ivec3(idx.x, y, idx.y), 0).r > 0.5) { shadowed = true; break; }
            }
        } else {
            for (int z = n.z - 1; z >= 0 && z < MAX; --z) {
                if (texelFetch(uVoxels, ivec3(idx.x, idx.y, z), 0).r > 0.5) { shadowed = true; break; }
            }
        }
    }

    FragColor = shadowed ? vec4(1.0, 1.0, 1.0, 1.0) : vec4(0.0, 0.0, 0.0, 1.0);
    if (uBinary == 0) {
        // 显示用：亮 = 墙面被照到，暗 = 影子
        FragColor = shadowed ? vec4(0.16, 0.155, 0.15, 1.0)
                             : vec4(0.86, 0.84, 0.80, 1.0) * 0.55;
    }
}
)";

}  // namespace

VoxelRenderer::~VoxelRenderer() { destroy(); }

bool VoxelRenderer::init(std::string* error) {
    if (!triangle_.init(error)) return false;
    if (!program_.build(kVertexShader, kFragmentShader, error)) return false;
    if (!shadow_program_.build(kVertexShader, kShadowShader, error)) return false;
    return true;
}

bool VoxelRenderer::init_shadow_pass(std::string* error) {
    return shadow_program_.build(kVertexShader, kShadowShader, error);
}

void VoxelRenderer::set_light_tilt(int index, float t1, float t2) {
    if (index < 0 || index > 2) return;
    light_tilt_[index][0] = t1;
    light_tilt_[index][1] = t2;
}

void VoxelRenderer::set_soft(float light_radius, int samples) {
    light_radius_ = light_radius;
    soft_samples_ = samples;
}

void VoxelRenderer::set_ao(float radius, int samples) {
    ao_radius_ = radius;
    ao_samples_ = samples;
}

void VoxelRenderer::set_light_power(float x, float y, float z) {
    light_power_[0] = x;
    light_power_[1] = y;
    light_power_[2] = z;
}

void VoxelRenderer::set_conflict_map(const std::vector<uint8_t>& atlas, int w, int h) {
    if (w <= 0 || h <= 0 || atlas.size() < static_cast<size_t>(w) * 3 * h) return;
    if (conflict_texture_ == 0) {
        glGenTextures(1, &conflict_texture_);
    }
    glBindTexture(GL_TEXTURE_2D, conflict_texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w * 3, h, 0, GL_RED, GL_UNSIGNED_BYTE, atlas.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    conflict_w_ = w;
    conflict_h_ = h;
}

void VoxelRenderer::render_shadow(int axis, int width, int height, bool binary,
                                  const float* direction, int origin_x, int origin_y) {
    if (!ready() || shadow_program_.id() == 0 || width <= 0 || height <= 0) return;

    shadow_program_.use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_3D, texture_);
    glUniform1i(shadow_program_.uniform("uVoxels"), 0);
    glUniform3f(shadow_program_.uniform("uGridRes"), static_cast<float>(grid_res_[0]),
                static_cast<float>(grid_res_[1]), static_cast<float>(grid_res_[2]));
    glUniform2f(shadow_program_.uniform("uRes"), static_cast<float>(width),
                static_cast<float>(height));
    glUniform2f(shadow_program_.uniform("uViewportOrigin"), static_cast<float>(origin_x),
                static_cast<float>(origin_y));
    glUniform1i(shadow_program_.uniform("uAxis"), axis);
    glUniform1i(shadow_program_.uniform("uBinary"), binary ? 1 : 0);
    glUniform1i(shadow_program_.uniform("uUseDir"), direction != nullptr ? 1 : 0);
    if (direction != nullptr) {
        glUniform3f(shadow_program_.uniform("uShadowDir"), direction[0], direction[1],
                    direction[2]);
    } else {
        glUniform3f(shadow_program_.uniform("uShadowDir"), 0.0f, 0.0f, 0.0f);
    }

    triangle_.draw();
}

void VoxelRenderer::destroy() {
    triangle_.destroy();
    program_.destroy();
    shadow_program_.destroy();
    if (texture_ != 0) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    if (conflict_texture_ != 0) {
        glDeleteTextures(1, &conflict_texture_);
        conflict_texture_ = 0;
    }
    if (density_texture_ != 0) {
        glDeleteTextures(1, &density_texture_);
        density_texture_ = 0;
    }
    if (normal_texture_ != 0) {
        glDeleteTextures(1, &normal_texture_);
        normal_texture_ = 0;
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
    // 用 LINEAR 采样：DDA 走 texelFetch 读精确体素（不受过滤影响），
    // 而法线用 texture() 取三线性插值后的密度求梯度，球面明暗才连续。
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    const GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        if (error) *error = "上传 3D 纹理时出错，GL 错误码 " + std::to_string(err);
        return false;
    }

    // ---- 预平滑密度场（供法线使用）----
    // 半径 2、两遍，约等于 σ≈2 体素的高斯，既能抹平阶梯又不至于把棱角糊掉
    const std::vector<uint8_t> density = blur_density(grid, 2, 2);

    if (density_texture_ == 0) {
        glGenTextures(1, &density_texture_);
        if (density_texture_ == 0) {
            if (error) *error = "创建密度纹理失败";
            return false;
        }
    }
    glBindTexture(GL_TEXTURE_3D, density_texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, grid.nx(), grid.ny(), grid.nz(), 0, GL_RED,
                 GL_UNSIGNED_BYTE, density.data());
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    // 法线场：对模糊密度做中心差分后归一化，存成 RGB
    const std::vector<uint8_t> normals = compute_normals(density, grid.nx(), grid.ny(), grid.nz());

    if (normal_texture_ == 0) {
        glGenTextures(1, &normal_texture_);
        if (normal_texture_ == 0) {
            if (error) *error = "创建法线纹理失败";
            return false;
        }
    }
    glBindTexture(GL_TEXTURE_3D, normal_texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGB8, grid.nx(), grid.ny(), grid.nz(), 0, GL_RGB,
                 GL_UNSIGNED_BYTE, normals.data());
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    grid_res_[0] = grid.nx();
    grid_res_[1] = grid.ny();
    grid_res_[2] = grid.nz();
    return true;
}

void VoxelRenderer::render(const CameraParams& camera, int width, int height, int shade_mode,
                           bool show_room, float room_half, float jitter_x, float jitter_y) {
    if (!ready() || width <= 0 || height <= 0) return;

    program_.use();

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_3D, texture_);
    glUniform1i(program_.uniform("uVoxels"), 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_3D, density_texture_);
    glUniform1i(program_.uniform("uDensity"), 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_3D, normal_texture_);
    glUniform1i(program_.uniform("uNormals"), 2);

    glActiveTexture(GL_TEXTURE0);
    glUniform1i(program_.uniform("uShadeMode"), shade_mode);
    glUniform1i(program_.uniform("uShowRoom"), show_room ? 1 : 0);
    glUniform1f(program_.uniform("uRoomHalf"), room_half);
    glUniform1i(program_.uniform("uSoftSamples"), soft_samples_);
    glUniform1f(program_.uniform("uLightRadius"), light_radius_);
    glUniform1i(program_.uniform("uAoSamples"), ao_samples_);
    glUniform1f(program_.uniform("uAoRadius"), ao_radius_);
    glUniform3f(program_.uniform("uLightPower"), light_power_[0], light_power_[1],
                light_power_[2]);

    // 冲突图绑到 3 号纹理单元。
    // 单元分配：0 = 体素(3D)，1 = 密度(3D)，2 = 法线(3D)，3 = 冲突图(2D)。
    // 同一个单元上**不能**出现两种采样器类型——sampler3D 与 sampler2D 撞车会在
    // draw 时报 GL_INVALID_OPERATION(0x502)，表现为整个画面全黑。
    glUniform1i(program_.uniform("uShowConflict"),
                (show_conflict_ && conflict_texture_ != 0) ? 1 : 0);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, conflict_texture_);
    glUniform1i(program_.uniform("uConflict"), 3);
    glActiveTexture(GL_TEXTURE0);

    // 三盏灯的方向（从墙指向光源）。默认严格轴向，与求解器的正交投影一致；
    // 拖灯时加入横向分量，影子随之连续变形。
    const float defaults[3][3] = {{-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}};
    for (int k = 0; k < 3; ++k) {
        float dir[3];
        for (int c = 0; c < 3; ++c) dir[c] = defaults[k][c];
        // 两个切向：把灯往垂直于基准方向的两个平面内偏转
        const int axis_k = k;
        const int t1 = (axis_k + 1) % 3;
        const int t2 = (axis_k + 2) % 3;
        dir[t1] += light_tilt_[k][0];
        dir[t2] += light_tilt_[k][1];
        const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len > 1e-6f) {
            for (float& v : dir) v /= len;
        }
        const char* names[3] = {"uLight0", "uLight1", "uLight2"};
        glUniform3f(program_.uniform(names[k]), dir[0], dir[1], dir[2]);
    }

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
    glUniform2f(program_.uniform("uJitter"), jitter_x, jitter_y);

    triangle_.draw();
}

}  // namespace shadow
