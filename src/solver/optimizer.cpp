#include "solver/optimizer.h"

#include <algorithm>

namespace shadow {

int Optimizer::sweep_once() {
    int flips = 0;
    for (const size_t v : order_) {
        // delta_flip 返回"翻转后的能量变化"，只接受严格下降
        if (solver_.delta_flip(v) < 0) {
            solver_.flip(v);
            ++flips;
        }
    }
    return flips;
}

OptimizeResult Optimizer::run(const OptimizeOptions& options) {
    OptimizeResult result;
    if (!solver_.valid()) return result;

    const size_t voxel_count = solver_.voxel_count();
    order_.resize(voxel_count);
    for (size_t i = 0; i < voxel_count; ++i) order_[i] = i;

    Rng rng(options.seed != 0 ? options.seed : 1u);

    result.initial_energy = solver_.energy();

    // 全程最优解的存档
    std::vector<uint8_t> best = solver_.occupancy();
    int64_t best_energy = solver_.energy();

    const int perturb_count =
        options.perturbation >= 0
            ? options.perturbation
            : std::max<int>(1, static_cast<int>(voxel_count / 50));

    const int restarts = std::max(1, options.max_restarts);
    const int sweeps_per_restart = std::max(1, options.max_sweeps_per_restart);

    int global_sweep = 0;

    for (int r = 0; r < restarts; ++r) {
        if (r > 0) {
            // 回到当前最优，再随机扰动若干个位，为下一轮制造不同的起点
            solver_.set_occupancy(best);
            for (int i = 0; i < perturb_count; ++i) {
                solver_.flip(rng.below(voxel_count));
            }
        }

        for (int s = 0; s < sweeps_per_restart; ++s) {
            rng.shuffle(order_.begin(), order_.end());
            const int flips = sweep_once();
            result.flips += flips;
            ++global_sweep;

            OptimizeSample sample;
            sample.sweep = global_sweep;
            sample.restart = r;
            sample.energy = solver_.energy();
            result.curve.push_back(sample);

            if (flips == 0) {
                result.reached_local_optimum = true;
                break;  // 这一轮已经收敛，直接进入下一次重启
            }
        }

        if (solver_.energy() < best_energy) {
            best_energy = solver_.energy();
            best = solver_.occupancy();
        }
        result.restarts_executed = r + 1;
    }

    // 结束时保证求解器停在全程最优解上
    solver_.set_occupancy(best);
    result.best_energy = best_energy;
    result.sweeps = global_sweep;
    return result;
}

}  // namespace shadow
