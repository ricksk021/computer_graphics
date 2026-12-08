// 多分辨率金字塔：粗到精求解。
//
// 动机：直接在高分辨率上做贪心，容易卡在很差的局部最优（单个 1×1×1 体素只能
// 影响整块投影的一小块，前期几乎没有任何一次翻转能降低能量）。先从粗分辨率
// 求解，再把结果作为细分辨率的起点，等于用低分辨率的"大动作"先把整体结构摆好。
//
// 上采样有一个可证明的性质：当分辨率整除翻倍时，把每个粗体素复制成 2×2×2 的
// 子块，影子**完全不变**。因为沿投影方向的 2 个子体素是冗余的，横向的 4 个子体素
// 正好铺满父体素覆盖的那片像素。所以上采样后能量必须与上采样前严格相等——
// 这被实现为一条可断言的不变量。
#pragma once

#include "solver/optimizer.h"
#include "solver/projector.h"
#include "solver/solver.h"

#include <cstdint>
#include <string>
#include <vector>

namespace shadow {

struct MultiresOptions {
    int start_res = 8;    // 起始分辨率（必须能整除最终分辨率，且逐级翻倍）
    int final_res = 64;   // 最终分辨率

    // 上采样方式。默认随机分裂而非按比例复制：实测复制式上采样会把粗层的
    // "局部最优"原样复制到细层——粗层每个体素当初都已证明"单独翻掉会变差"，
    // 复制成 2×2×2 后删掉任意 1/4 同样变差，贪心会立刻卡死（实测 64³ 层
    // 一次翻转都不接受，误差停在 9.73%）。随机丢弃部分子体素可以打破这种
    // 对称性，代价是上采样后能量会短暂升高，但细层能重新爬回去。
    bool random_split = true;
    uint32_t seed = 0;

    // 每层预算按 2 的幂衰减：粗层多花力气，细层只是局部精修。
    // 这两个值是**最粗一层**的预算，后续层依次右移一位（最少 1）。
    int base_restarts = 32;
    int base_sweeps = 64;

    // ---- 正则化 ----
    // 每个暴露面的代价（0 = 关闭）。每层都会设置。
    int64_t surface_weight = 0;

    // 度数惩罚（连通性的局部代理）：每个"六邻域占据数 < threshold"的体素
    // 罚 (threshold - n6)，再乘以权重。它压制散点但不会压塌实心块。
    int64_t degree_weight = 0;
    int degree_threshold = 2;

    // 最终层的连通分量剪枝：只保留最大的若干分量、并丢弃过小的分量。
    int prune_max_components = 0;  // <=0 表示不限制个数
    size_t prune_min_size = 0;     // 0 表示不限制大小

    // 剪枝后再跑多少遍 sweep，把刚被削掉的影子补回来
    int post_sweeps = 0;

    // 最粗一层的初始状态：false = 全空，true = 交叠初始化（见 Solver::initialize_intersection）
    bool init_intersection = false;

    // 可选：记录最后一层的翻转序列（S4.2 回放用）。为空则不记录。
    FlipTrace* trace = nullptr;
};

struct MultiresLevel {
    int res = 0;
    int64_t energy_before = 0;  // 进入本层（上采样后）的能量
    int64_t energy_after = 0;   // 离开本层时的**总能量**（含正则项）
    int64_t data_energy_after = 0;  // 离开本层时的**数据项**（像素错配），报告用
    size_t pruned_components = 0;
    size_t pruned_voxels = 0;
    OptimizeResult optimize;
    double seconds = 0.0;
};

struct MultiresOutcome {
    bool ok = false;
    std::string error;
    Solver solver;  // 最终分辨率下、处于最优状态的求解器
    std::vector<MultiresLevel> levels;
    double seconds = 0.0;
};

// 把 coarse 分辨率的占据状态上采样到 fine 分辨率（要求 fine 是 coarse 的整数倍）。
// random_split 为 true 时，父体素为 1 的每个子体素以 1/2 概率保留（打破复制带来的
// 规整性，但会损失部分覆盖，因此能量不再保持）。
std::vector<uint8_t> upsample_occupancy(const std::vector<uint8_t>& coarse, int coarse_res,
                                        int fine_res, bool random_split, Rng& rng, bool* ok);

MultiresOutcome solve_multires(const std::vector<Axis>& axes, const TargetSet& targets,
                               const MultiresOptions& options);

}  // namespace shadow
