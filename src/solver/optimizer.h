// 贪心扫描 + 随机重启（迭代局部搜索）。
//
// 一轮 sweep：把所有体素按随机顺序走一遍，能降低能量的就翻转。
// 一遍扫完若能翻转数为 0，说明到了局部最优。
//
// 跳出局部最优用"保留最优 + 扰动重启"：
//   1. 记下目前最好的解；
//   2. 回到该解，随机翻转若干体素（扰动）；
//   3. 再扫，若更好就更新最优。
// 这比模拟退火实现简单，且在离散 0/1 变量上效果相当。
#pragma once

#include "core/random.h"
#include "solver/solver.h"

#include <cstdint>
#include <vector>

namespace shadow {

struct OptimizeOptions {
    int max_sweeps_per_restart = 64;  // 单次重启内最多扫多少遍
    int max_restarts = 8;             // 最多重启几次
    int perturbation = -1;            // 扰动体素数；<0 表示取体素总数的 1/50
    uint32_t seed = 0;                // 随机种子（0 会被替换为 1，避免退化）
};

struct OptimizeSample {
    int sweep = 0;     // 全局 sweep 序号（从 1 开始）
    int restart = 0;   // 所属重启轮次（从 0 开始）
    int64_t energy = 0;
};

struct OptimizeResult {
    int64_t initial_energy = 0;
    int64_t best_energy = 0;      // 全程最优（结束时求解器处于该状态）
    int restarts_executed = 0;
    int sweeps = 0;
    long long flips = 0;
    bool reached_local_optimum = false;  // 至少有一次重启扫到 0 翻转
    std::vector<OptimizeSample> curve;
};

class Optimizer {
public:
    explicit Optimizer(Solver& solver) : solver_(solver) {}

    OptimizeResult run(const OptimizeOptions& options);

private:
    int sweep_once();

    Solver& solver_;
    std::vector<size_t> order_;
};

}  // namespace shadow
