#include "solver/multires.h"

#include "solver/components.h"

#include <algorithm>
#include <chrono>

namespace shadow {
namespace {

// 每层预算：粗层多、细层少，按 2 的幂衰减
int budget(int base, int level, int minimum) {
    int value = base >> level;
    return std::max(minimum, value);
}
}  // namespace

std::vector<uint8_t> upsample_occupancy(const std::vector<uint8_t>& coarse, int coarse_res,
                                        int fine_res, bool random_split, Rng& rng, bool* ok) {
    if (ok) *ok = false;
    if (coarse_res <= 0 || fine_res <= 0 || fine_res % coarse_res != 0) return {};

    const int ratio = fine_res / coarse_res;
    const size_t coarse_voxels =
        static_cast<size_t>(coarse_res) * coarse_res * coarse_res;
    if (coarse.size() != coarse_voxels) return {};

    std::vector<uint8_t> fine(static_cast<size_t>(fine_res) * fine_res * fine_res, 0);

    for (int fz = 0; fz < fine_res; ++fz) {
        const int cz = fz / ratio;
        for (int fy = 0; fy < fine_res; ++fy) {
            const int cy = fy / ratio;
            for (int fx = 0; fx < fine_res; ++fx) {
                const int cx = fx / ratio;
                const size_t cindex =
                    (static_cast<size_t>(cz) * coarse_res + cy) * coarse_res + cx;
                if (!coarse[cindex]) continue;

                if (random_split) {
                    // 以 1/2 概率保留，制造不规则性
                    if ((rng.next() & 1u) == 0u) continue;
                }
                const size_t findex =
                    (static_cast<size_t>(fz) * fine_res + fy) * fine_res + fx;
                fine[findex] = 1;
            }
        }
    }

    if (ok) *ok = true;
    return fine;
}

MultiresOutcome solve_multires(const std::vector<Axis>& axes, const TargetSet& targets,
                               const MultiresOptions& options) {
    MultiresOutcome outcome;
    const auto started = std::chrono::steady_clock::now();

    if (axes.empty() || targets.count() != axes.size()) {
        outcome.error = "投影轴数量与目标图数量不一致";
        return outcome;
    }
    if (options.final_res <= 0 || options.start_res <= 0) {
        outcome.error = "分辨率必须为正";
        return outcome;
    }
    if (options.final_res % options.start_res != 0) {
        outcome.error = "最终分辨率必须是起始分辨率的整数倍";
        return outcome;
    }

    // 逐级翻倍，直到最终分辨率
    std::vector<int> schedule;
    for (int r = options.start_res; r <= options.final_res; r *= 2) {
        schedule.push_back(r);
    }
    if (schedule.empty() || schedule.back() != options.final_res) {
        outcome.error = "起始分辨率无法通过逐次翻倍到达最终分辨率";
        return outcome;
    }

    Rng rng(options.seed != 0 ? options.seed : 1u);
    std::vector<uint8_t> previous_occupancy;

    for (size_t level = 0; level < schedule.size(); ++level) {
        const int res = schedule[level];

        MultiresLevel info;
        info.res = res;
        const auto level_started = std::chrono::steady_clock::now();

        Solver solver;
        std::string err;
        if (!solver.setup(res, res, res, axes, targets, &err)) {
            outcome.error = "第 " + std::to_string(level) + " 层初始化失败: " + err;
            return outcome;
        }

        // 正则项在每一层都要生效，否则粗层会塞进大量散点，后面很难收拾
        solver.set_surface_weight(options.surface_weight);
        solver.set_degree_weight(options.degree_weight, options.degree_threshold);

        if (level == 0) {
            if (options.init_intersection) {
                solver.initialize_intersection();
            } else {
                solver.reset(0);
            }
        } else {
            bool upsample_ok = false;
            std::vector<uint8_t> fine =
                upsample_occupancy(previous_occupancy, schedule[level - 1], res,
                                   options.random_split, rng, &upsample_ok);
            if (!upsample_ok) {
                outcome.error = "上采样失败";
                return outcome;
            }
            if (!solver.set_occupancy(fine)) {
                outcome.error = "设置上采样结果失败";
                return outcome;
            }
        }

        info.energy_before = solver.energy();

        // 翻转日志只记最后一层：各层体素索引空间不同，混在一起无法回放。
        // 这里先把该层的起始状态存为基准，之后的优化/剪枝/精修都会被记录。
        const bool is_last_level = (level + 1 == schedule.size());
        if (options.trace != nullptr && is_last_level) {
            if (!options.trace->set_base(res, res, res, solver.occupancy())) {
                outcome.error = "翻转日志初始化失败";
                return outcome;
            }
            solver.set_trace(options.trace);
        }

        OptimizeOptions opt;
        opt.max_restarts = budget(options.base_restarts, static_cast<int>(level), 1);
        opt.max_sweeps_per_restart = budget(options.base_sweeps, static_cast<int>(level), 1);
        // 每层用不同的种子，避免各层重复同一套扰动序列
        opt.seed = static_cast<uint32_t>((options.seed != 0 ? options.seed : 1u) +
                                         static_cast<uint32_t>(level) * 7919u);

        Optimizer optimizer(solver);
        info.optimize = optimizer.run(opt);

        const bool is_last = (level + 1 == schedule.size());
        if (is_last) {
            // ---- 连通分量剪枝 ----
            if (options.prune_max_components > 0 || options.prune_min_size > 0) {
                size_t removed_components = 0;
                size_t removed_voxels = 0;
                std::vector<uint8_t> pruned =
                    prune_components(solver.occupancy(), res, res, res,
                                     options.prune_max_components, options.prune_min_size,
                                     &removed_components, &removed_voxels);
                solver.set_occupancy(pruned);
                info.pruned_components = removed_components;
                info.pruned_voxels = removed_voxels;
            }

            // ---- 剪枝后精修：把刚被削掉的影子补回来 ----
            if (options.post_sweeps > 0) {
                OptimizeOptions post;
                post.max_restarts = 1;
                post.max_sweeps_per_restart = options.post_sweeps;
                post.seed = opt.seed + 104729u;  // 换一个种子，避免重复同一套顺序
                Optimizer post_optimizer(solver);
                const OptimizeResult extra = post_optimizer.run(post);

                const int sweep_offset = info.optimize.sweeps;
                for (auto sample : extra.curve) {
                    sample.sweep += sweep_offset;
                    info.optimize.curve.push_back(sample);
                }
                info.optimize.sweeps += extra.sweeps;
                info.optimize.flips += extra.flips;
            }
        }

        info.energy_after = solver.energy();
        info.data_energy_after = solver.data_energy();
        info.seconds = std::chrono::duration<double>(
                           std::chrono::steady_clock::now() - level_started)
                           .count();

        previous_occupancy = solver.occupancy();

        if (is_last) {
            // 最后一层：把求解器移到结果里
            outcome.solver = std::move(solver);
        }
        outcome.levels.push_back(std::move(info));
    }

    outcome.ok = true;
    outcome.seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return outcome;
}

}  // namespace shadow
