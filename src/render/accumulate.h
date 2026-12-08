// 渐进累积（S4.3）：相机静止时逐帧做亚像素抖动，把结果累加到浮点缓冲里。
//
// 为什么要这样：本项目的渲染是"每像素一条光线"的硬边渲染，体素台阶和影子
// 边界都是硬跳变。一个像素只采一个样本，边缘就会闪烁（shimmer）。
// 相机不动时每帧把采样位置在像素内挪一点点再平均，等价于**多点采样求平均**，
// 也就是抗锯齿；采样数越多越干净，代价只是帧数。
//
// 用 ping-pong 两张浮点纹理：每帧从 A 读、向 B 写，然后交换。
// 递推式用  acc = mix(prev, cur, 1/(n+1))  而不是 (prev*n + cur)/(n+1)，
// 因为后者在 n 很大时 prev*n 会损失精度。
#pragma once

#include <string>

namespace shadow {

class Accumulator {
public:
    Accumulator() = default;
    ~Accumulator();

    Accumulator(const Accumulator&) = delete;
    Accumulator& operator=(const Accumulator&) = delete;

    bool init(int width, int height, std::string* error);
    void destroy();

    // reset 后重新开始累积；第一个样本直接写入（不混合），后续样本按 1/(n+1) 混合
    void reset() { samples_ = 0; }

    // 把 source_texture 累加进来，结果留在 texture()。返回累积后的样本数。
    void add(unsigned int source_texture, int width, int height);

    unsigned int texture() const { return textures_[current_]; }
    int samples() const { return samples_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    unsigned int fbos_[2] = {0, 0};
    unsigned int textures_[2] = {0, 0};
    unsigned int program_ = 0;
    unsigned int vao_ = 0;
    int width_ = 0;
    int height_ = 0;
    int current_ = 0;  // 当前保存累积结果的缓冲索引
    int samples_ = 0;
};

}  // namespace shadow
