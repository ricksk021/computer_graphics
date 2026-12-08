# 光影雕塑 / Shadow Sculpture

> 从二维图像逆向求解三维形体 —— 一个关于"逆向渲染"的实时交互系统。

> **项目状态**：开发中。当前处于脚手架阶段（S0.x），核心功能尚未实现。

## 这是什么

给程序三张二维图像，它输出一堆**看起来毫无意义的体素方块**；三盏灯照下去，三面墙上的影子恰好是三张图像。

通常的图形学流程是"有几何 → 算阴影"，本项目反过来：**给定阴影 → 求几何**。这是一个病态的逆问题（三张二维约束要去定一个三维体），我们用离散优化 + 多分辨率 + 正则化把它变成可实时求解的问题，并配了一个实时体素光线步进渲染器来展示结果。

## 主要特性

- **求解器**：64³ 体素网格、多视图投影约束、覆盖计数增量更新、贪心扫描 + 随机重启、多分辨率金字塔、结构正则化
- **渲染器**：全屏 DDA 光线步进（无网格、无阴影贴图）、软阴影、环境光遮蔽、ACES 色调映射、泛光、渐进累积
- **交互**：实时拖拽灯光观察影子溃散、优化过程回放、目标图切换
- **实验**：多组对比实验与收敛曲线，全部可复现

## 目录结构

```
src/core/        体素网格、图像、文件格式读写、参数
src/solver/      投影算子、覆盖计数、优化器、多分辨率
src/render/      OpenGL 上下文、相机、场景、GLSL 着色器
src/app/         图形界面（编辑器与演示）
src/cli/         无窗口批处理（求解 / 实验 / 导出）
third_party/     第三方源码（ImGui、stb 等）
assets/targets/  目标图像
assets/fonts/    字体（用于剪影输入）
experiments/     实验脚本与结果
tools/           环境自检与构建辅助脚本
docs/            截图与图表
```

## 依赖

- Linux（在 WSL2 / Ubuntu 24.04+ 上开发与验证）
- C++17 编译器（GCC 13+）
- CMake 3.20+
- OpenGL 3.3 Core 及以上
- GLFW3、GLEW、GLM
- 第三方源码：Dear ImGui、stb（已随仓库提供）

## 构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

产物：`build/shadow_solver`（命令行）与 `build/shadow_studio`（图形界面）。

## 测试

```bash
ctest --test-dir build --output-on-failure
```

目前覆盖 `.vox` / `.tgt` 的读写往返、文件布局、边界情形与全部错误分支。

> 在 WSL2 中运行图形界面需要指定渲染后端。环境变量统一封装在 `tools/env.sh`，运行前请先 `source tools/env.sh`；
> 环境是否就绪用 `bash tools/verify_env.sh` 检查（会真实编译并运行一个 GL 探针，而不是只看 `glxinfo`）。

## 环境自检

```bash
source tools/env.sh
bash tools/verify_env.sh
```

检查系统软件包、WSLg 显示、GPU 直通、四个环境变量，以及 3D 纹理 / FBO / GLSL 是否可用。
全部通过时退出码为 0，否则打印修复建议。

## 使用

推荐通过 `tools/run.sh` 调用，它会自动载入必需的 OpenGL 环境变量：

```bash
# 生成目标图（.tgt + 预览 PNG）
bash tools/run.sh solver gen-targets --preset demo --size 128 --seed 7

# 由已知三维形体投影出「自洽」目标图（保证存在精确解），同时输出真值 .vox
bash tools/run.sh solver gen-solid --shape torus --res 64 --size 128 --out assets/targets

# 求解：目标图 -> 体素模型
#   --auto     同时尝试「单层」与「多分辨率」两种策略，取更优者
#   --repeat N 多跑几个种子取最优（缓解局部最优的随机性）
bash tools/run.sh solver solve --target assets/targets/torus.tgt \
     --res 64 --auto --repeat 3 \
     --out out.vox --preview preview.png --dump-shadows views/

# 查看：加载体素模型并实时渲染
bash tools/run.sh studio out.vox
```

目标图预设：`demo`（圆/方/环，**互不相容**）、`glyph`（A/B/C）、`mixed`、`noise`（压力测试）。
`.tgt` 与预览图中**白色 = 期望出现影子的区域**。

> **关于自洽与不自洽目标**：`gen-solid` 生成的目标由某个三维形体投影而来，按定义存在精确解，
> 求解误差可以接近 0；`demo` 这类三张互不相容的目标本身就有残差（实测约 5~7%），
> 那是问题下界而非算法缺陷。演示时优先用自洽目标。

也可以通过 `tools/run.sh` 之外的直接调用运行，但需自行 `source tools/env.sh`。

## 验收

Phase 1（算法闭环）的验收脚本：

```bash
bash experiments/acceptance.sh
```

自动检查自洽目标 < 2%、不自洽目标 < 8%、同 seed 可复现，并打印判定表与退出码。

## 致谢

体素光线步进参考 Amanatides & Woo 的快速体素遍历算法（A Fast Voxel Traversal Algorithm for Ray Tracing, 1987）。
界面使用 [Dear ImGui](https://github.com/ocornut/imgui)，图像读写使用 [stb](https://github.com/nothings/stb)。

## 许可

课程项目，仅供学习交流。
