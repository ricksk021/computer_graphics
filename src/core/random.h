// 确定性随机数（splitmix64）。
//
// 为什么不用 std::mt19937：
//   * 不同标准库实现的结果可能不一致，会破坏"同 seed 可复现"；
//   * splitmix64 只有几行，行为完全确定，且低位混合良好。
//
// 注意：这里刻意与 core/target_gen.cpp 里噪声生成用的 LCG 分开。
// 那些噪声图已经作为资产提交进仓库，改动生成算法会让已有 .tgt 与
// 重新生成的结果不一致，所以那边的实现保持冻结。
#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>

namespace shadow {

class Rng {
public:
    explicit Rng(uint64_t seed = 0) : state_(seed) {}

    uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ull;
        uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    // [0, n) 上的均匀整数；n 为 0 时返回 0
    size_t below(size_t n) { return n == 0 ? 0 : static_cast<size_t>(next() % n); }

    // [0, 1) 上的均匀实数
    double uniform01() { return static_cast<double>(next() >> 11) / 9007199254740992.0; }

    // Fisher-Yates 洗牌
    template <typename RandomIt>
    void shuffle(RandomIt first, RandomIt last) {
        const size_t n = static_cast<size_t>(last - first);
        for (size_t i = n; i > 1; --i) {
            const size_t j = below(i);
            std::swap(first[i - 1], first[j]);
        }
    }

private:
    uint64_t state_;
};

}  // namespace shadow
