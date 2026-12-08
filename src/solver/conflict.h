// 冲突分析（S4.4）：把"目标图要求的样子"和"当前雕塑实际投出的影子"逐像素比较，
// 标出两类错误：
//   该亮却暗 —— 目标这里要影子，实际没有（缺影子）
//   该暗却亮 —— 目标这里不要影子，实际有（多影子）
//
// 投影约定与 Projector 一致（axis X: u<-y, v<-z；Y: u<-x, v<-z；Z: u<-x, v<-y），
// 像素范围用与 project_rect 相同的缩放规则，保证和求解器算的依据完全一致。
// 这样冲突像素数应当**恰好等于求解器的数据项**——这也是本模块的自检依据。
#pragma once

#include "core/image.h"
#include "core/voxel.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shadow {

struct TargetSet;

struct ConflictStats {
    // 下标 0/1/2 对应 X/Y/Z 三个视图
    size_t correct[3] = {0, 0, 0};
    size_t missing[3] = {0, 0, 0};  // 该亮却暗（红）
    size_t extra[3] = {0, 0, 0};    // 该暗却亮（蓝）

    size_t total_missing() const { return missing[0] + missing[1] + missing[2]; }
    size_t total_extra() const { return extra[0] + extra[1] + extra[2]; }
    size_t total_conflict() const { return total_missing() + total_extra(); }
};

// 生成冲突图集：三张视图横向拼接，宽 3*width、高 height，单通道 R8。
// 像素值 0 = 一致，1 = 该暗却亮（多余影子），2 = 该亮却暗（缺失影子）。
// stats 可为空。
std::vector<uint8_t> build_conflict_atlas(const VoxelGrid& grid, const TargetSet& targets,
                                          ConflictStats* stats);

}  // namespace shadow
