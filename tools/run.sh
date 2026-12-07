#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# 光影雕塑 · 运行封装
#
# 用法：
#     tools/run.sh <目标> [参数...]
#
# 目标：
#     solver   命令行求解器（build/shadow_solver）
#     studio   图形界面    （build/shadow_studio）
#
# 作用：载入 WSL2 下必需的 OpenGL 环境变量（见 tools/env.sh），
#       再把参数原样转发给对应的可执行文件。这样调用方不必记住那四个变量。
#
# 环境变量：
#     SHADOW_BUILD_DIR   指定构建目录（默认 <仓库根>/build）
# ---------------------------------------------------------------------------
set -euo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "${SCRIPT_DIR}/.." && pwd)
BUILD_DIR="${SHADOW_BUILD_DIR:-${ROOT}/build}"

usage() {
    cat <<'EOF'
光影雕塑 · 运行封装

用法:
    tools/run.sh <目标> [参数...]

目标:
    solver   命令行求解器（无图形依赖，可在纯终端运行）
    studio   图形界面（实时体素渲染与交互）

示例:
    tools/run.sh solver --target a.tgt b.tgt c.tgt --res 64 --out demo.vox
    tools/run.sh studio demo.vox
    tools/run.sh studio --version

环境变量:
    SHADOW_BUILD_DIR   指定构建目录（默认 <仓库根>/build）

说明:
    自动载入 tools/env.sh 中的 OpenGL 环境变量；参数会原样转发。
EOF
}

if [ $# -eq 0 ]; then
    usage >&2
    exit 2
fi

case "${1}" in
    -h|--help)
        usage
        exit 0
        ;;
esac

TARGET="${1}"
shift

case "${TARGET}" in
    solver) EXE_NAME="shadow_solver" ;;
    studio) EXE_NAME="shadow_studio" ;;
    *)
        printf '错误: 未知目标 "%s"\n\n' "${TARGET}" >&2
        usage >&2
        exit 2
        ;;
esac

BIN="${BUILD_DIR}/${EXE_NAME}"

if [ ! -x "${BIN}" ]; then
    printf '错误: 未找到可执行文件 %s\n\n' "${BIN}" >&2
    printf '请先构建项目:\n' >&2
    printf '    cmake -S "%s" -B "%s" -DCMAKE_BUILD_TYPE=Release\n' "${ROOT}" "${BUILD_DIR}" >&2
    printf '    cmake --build "%s" -j"$(nproc)"\n' "${BUILD_DIR}" >&2
    exit 1
fi

# 载入 OpenGL 环境变量（WSL2 下必需，原因见 env.sh 头部注释）
# shellcheck source=env.sh
source "${SCRIPT_DIR}/env.sh"

exec "${BIN}" "$@"
