# ---------------------------------------------------------------------------
# 光影雕塑 · 运行环境变量（由 tools/run.sh 与 tools/verify_env.sh 共用）
#
# 用法：
#     source tools/env.sh
#
# 为什么需要这四个变量（详见 ../计划书.md §4.2）：
#   1. WSLg 默认让 GLFW 走 Wayland 后端 -> EGL 上下文，而 GLEW 只认 GLX，
#      结果 glewInit 返回 4（GLEW_ERROR_NO_GLX_DISPLAY），程序直接起不来。
#      FORCE_X11=1 让代码调用 glfwInitHint 强制切到 X11 后端。
#   2. 不指定驱动时 Mesa 会回退到 llvmpipe（CPU 软渲染），帧率从 490 掉到 12。
#      GALLIUM_DRIVER + MESA_LOADER_DRIVER_OVERRIDE 把它钉死在 d3d12。
#   3. 机器上同时有 Intel 核显和 RTX 3050，默认会选到核显（慢 3 倍）。
#      MESA_D3D12_DEFAULT_ADAPTER_NAME 指定用独立显卡。
# ---------------------------------------------------------------------------

export FORCE_X11=1
export GALLIUM_DRIVER="${GALLIUM_DRIVER:-d3d12}"
export MESA_LOADER_DRIVER_OVERRIDE="${MESA_LOADER_DRIVER_OVERRIDE:-d3d12}"
export MESA_D3D12_DEFAULT_ADAPTER_NAME="${MESA_D3D12_DEFAULT_ADAPTER_NAME:-NVIDIA}"
