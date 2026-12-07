#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# 光影雕塑 · 环境自检
#
# 用法：
#     source tools/env.sh && bash tools/verify_env.sh
#
# 检查五件事：
#   1. 运行环境（是否 WSL2 / Ubuntu 版本）
#   2. 系统软件包（编译器、构建工具、GL 开发库）
#   3. WSLg 显示与图形直通（GUI 能不能显示、GPU 能不能直通）
#   4. 环境变量（四个必需变量是否生效）
#   5. OpenGL 实测（编译并运行 tools/gl_probe.cpp，验证 3D 纹理 / FBO / GLSL）
#
# 退出码：0 = 全部通过；1 = 有失败项。
#
# 注意：本脚本【不修改】环境变量，只做校验。变量缺失时请先 source tools/env.sh。
# ---------------------------------------------------------------------------
set -uo pipefail

SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "${SCRIPT_DIR}/.." && pwd)

EXPECT_GPU="${EXPECT_GPU:-RTX 3050}"

if [ -t 1 ]; then
    C_OK=$'\033[32m'; C_BAD=$'\033[31m'; C_WARN=$'\033[33m'
    C_DIM=$'\033[2m'; C_BOLD=$'\033[1m'; C_RST=$'\033[0m'
else
    C_OK=''; C_BAD=''; C_WARN=''; C_DIM=''; C_BOLD=''; C_RST=''
fi

N_PASS=0; N_FAIL=0; N_WARN=0
declare -a FIXES=()

ok()   { N_PASS=$((N_PASS + 1)); printf '  %s✓%s %s\n' "$C_OK" "$C_RST" "$*"; }
bad()  { N_FAIL=$((N_FAIL + 1)); printf '  %s✗%s %s\n' "$C_BAD" "$C_RST" "$*"; }
warn() { N_WARN=$((N_WARN + 1)); printf '  %s!%s %s\n' "$C_WARN" "$C_RST" "$*"; }
fix()  { FIXES+=("$*"); }
section() { printf '\n%s[%s]%s\n' "$C_BOLD" "$1" "$C_RST"; }

printf '%s\n' "==================== 光影雕塑 · 环境自检 ===================="
printf '  仓库根目录: %s\n' "$ROOT"

# ---------------------------------------------------------------------------
# 1. 运行环境
# ---------------------------------------------------------------------------
section "1/5 运行环境"

KREL=$(uname -r 2>/dev/null || echo "")
if printf '%s' "$KREL" | grep -qi 'microsoft'; then
    ok "WSL2 内核 $KREL"
else
    warn "未检测到 WSL2 内核（当前: ${KREL:-未知}）。若在原生 Linux 上开发可忽略。"
fi

if command -v lsb_release >/dev/null 2>&1; then
    ok "$(lsb_release -ds 2>/dev/null | tr -d '"')（$(lsb_release -cs 2>/dev/null)）"
else
    . /etc/os-release 2>/dev/null && ok "${PRETTY_NAME:-未知发行版}"
fi

# ---------------------------------------------------------------------------
# 2. 系统软件包
# ---------------------------------------------------------------------------
section "2/5 系统软件包"

MISSING_CMDS=()
for c in cmake g++ pkg-config gdb glxinfo ffmpeg python3; do
    if command -v "$c" >/dev/null 2>&1; then
        case "$c" in
            cmake)    ok "$c $(cmake --version 2>/dev/null | head -n1 | awk '{print $3}')" ;;
            g++)      ok "$c $(g++ -dumpversion 2>/dev/null)" ;;
            ffmpeg)   ok "$c $(ffmpeg -version 2>/dev/null | head -n1 | awk '{print $3}')" ;;
            python3)  ok "$c $(python3 --version 2>/dev/null | awk '{print $2}')" ;;
            *)        ok "$c" ;;
        esac
    else
        MISSING_CMDS+=("$c")
        bad "缺少命令: $c"
    fi
done

MISSING_PKGS=()
for p in libglfw3-dev libglew-dev libgl1-mesa-dev libglm-dev libeigen3-dev; do
    if dpkg -s "$p" >/dev/null 2>&1; then
        ok "$p $(dpkg-query -W -f='${Version}' "$p" 2>/dev/null)"
    else
        MISSING_PKGS+=("$p")
        bad "缺少开发包: $p"
    fi
done

if [ ${#MISSING_CMDS[@]} -gt 0 ] || [ ${#MISSING_PKGS[@]} -gt 0 ]; then
    fix "重跑环境安装脚本:  sudo bash /mnt/f/CGFinalProject/setup_wsl.sh"
fi

# ---------------------------------------------------------------------------
# 3. WSLg 显示与图形直通
# ---------------------------------------------------------------------------
section "3/5 WSLg 显示与图形直通"

if [ -n "${DISPLAY:-}" ]; then
    ok "DISPLAY=$DISPLAY"
else
    bad "DISPLAY 未设置，GUI 无法显示"
    fix "确认 WSLg 正常：在 Windows 端执行 wsl --update 后重启 WSL"
fi

if [ -d /mnt/wslg ]; then
    ok "WSLg 已挂载 (/mnt/wslg)"
else
    bad "未找到 /mnt/wslg，WSLg 不可用"
    fix "在 Windows 端执行 wsl --update，然后 wsl --shutdown 再重启"
fi

if [ -e /dev/dxg ]; then
    ok "图形直通设备存在 (/dev/dxg)"
else
    bad "未找到 /dev/dxg，GPU 无法直通，会退化到 CPU 软渲染"
    fix "确认 Windows 端显卡驱动正常，并 wsl --update"
fi

# ---------------------------------------------------------------------------
# 4. 环境变量
# ---------------------------------------------------------------------------
section "4/5 环境变量"

check_env() {
    local name="$1" expect="$2" mode="${3:-exact}" actual
    actual="${!name:-}"
    if [ -z "$actual" ]; then
        bad "$name 未设置（期望 $expect）"
        return 1
    fi
    case "$mode" in
        contains)
            if printf '%s' "$actual" | grep -qi -- "$expect"; then
                ok "$name=$actual"
                return 0
            fi
            bad "$name=$actual（期望包含 $expect）"
            return 1
            ;;
        *)
            if [ "$actual" = "$expect" ]; then
                ok "$name=$actual"
                return 0
            fi
            bad "$name=$actual（期望 $expect）"
            return 1
            ;;
    esac
}

ENV_BROKEN=0
check_env FORCE_X11 1 exact || ENV_BROKEN=1
check_env GALLIUM_DRIVER d3d12 exact || ENV_BROKEN=1
check_env MESA_LOADER_DRIVER_OVERRIDE d3d12 exact || ENV_BROKEN=1
check_env MESA_D3D12_DEFAULT_ADAPTER_NAME NVIDIA contains || ENV_BROKEN=1

if [ "$ENV_BROKEN" -ne 0 ]; then
    fix "载入环境变量:  source ${ROOT}/tools/env.sh"
fi

# ---------------------------------------------------------------------------
# 5. OpenGL 实测
# ---------------------------------------------------------------------------
section "5/5 OpenGL 实测（编译并运行 gl_probe）"

PROBE_SRC="$ROOT/tools/gl_probe.cpp"
PROBE_DIR="$ROOT/build/probe"
PROBE_BIN="$PROBE_DIR/gl_probe"
GL_OK=0

if [ ! -f "$PROBE_SRC" ]; then
    bad "找不到探针源码 $PROBE_SRC"
    fix "从仓库重新拉取：git checkout -- tools/gl_probe.cpp"
else
    NEED_BUILD=0
    [ ! -x "$PROBE_BIN" ] && NEED_BUILD=1
    [ -f "$PROBE_BIN" ] && [ "$PROBE_SRC" -nt "$PROBE_BIN" ] && NEED_BUILD=1

    if [ "$NEED_BUILD" -eq 1 ]; then
        mkdir -p "$PROBE_DIR"
        BUILD_LOG="$PROBE_DIR/build.log"
        if g++ -O2 -std=c++17 -o "$PROBE_BIN" "$PROBE_SRC" -lglfw -lGLEW -lGL >"$BUILD_LOG" 2>&1; then
            ok "探针编译成功（GLFW + GLEW + GL 链接正常）"
        else
            bad "探针编译失败，详见 $BUILD_LOG"
            sed 's/^/      /' "$BUILD_LOG" | head -n 8
            fix "确认已安装 libglfw3-dev / libglew-dev / libgl1-mesa-dev"
        fi
    else
        ok "探针已是最新（跳过编译）"
    fi

    if [ -x "$PROBE_BIN" ]; then
        PROBE_OUT=$("$PROBE_BIN" 2>&1)
        PROBE_RC=$?
        if [ "$PROBE_RC" -ne 0 ]; then
            bad "探针运行失败（退出码 $PROBE_RC）"
            printf '%s\n' "$PROBE_OUT" | sed 's/^/      /' | head -n 8
            case "$PROBE_RC" in
                3) fix "窗口创建失败：确认 WSLg 可用（wsl --update）" ;;
                4) fix "GLEW 初始化失败：GLFW 可能走了 Wayland 后端，检查 FORCE_X11=1" ;;
                *) fix "查看上方探针输出定位问题" ;;
            esac
        else
            get_kv() { printf '%s\n' "$PROBE_OUT" | sed -n "s/^$1=//p" | head -n1; }

            GL_VER=$(get_kv GL_VERSION)
            GL_REN=$(get_kv GL_RENDERER)
            MAX3D=$(get_kv MAX_3D_TEXTURE_SIZE)
            T3D=$(get_kv TEXTURE_3D)
            FBO=$(get_kv FBO)
            SHADER=$(get_kv SHADER)

            # 版本 >= 3.3
            VM=$(printf '%s' "$GL_VER" | sed -E 's/^([0-9]+)\.([0-9]+).*/\1/' | head -n1)
            VN=$(printf '%s' "$GL_VER" | sed -E 's/^([0-9]+)\.([0-9]+).*/\2/' | head -n1)
            if [ -n "$VM" ] && [ -n "$VN" ] && { [ "$VM" -gt 3 ] || { [ "$VM" -eq 3 ] && [ "$VN" -ge 3 ]; }; }; then
                ok "GL_VERSION = $GL_VER"
            else
                bad "GL 版本过低（$GL_VER），需要 >= 3.3 Core"
                fix "确认 MESA_LOADER_DRIVER_OVERRIDE=d3d12 生效"
            fi

            # 渲染器是否为目标显卡
            if [ -n "$EXPECT_GPU" ] && printf '%s' "$GL_REN" | grep -qi -- "$EXPECT_GPU"; then
                ok "GL_RENDERER = $GL_REN"
            elif printf '%s' "$GL_REN" | grep -qi 'D3D12'; then
                bad "GL_RENDERER = $GL_REN（不是期望的 $EXPECT_GPU，多半选到了核显）"
                fix "检查 MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA 是否生效"
            elif printf '%s' "$GL_REN" | grep -qi 'llvmpipe'; then
                bad "GL_RENDERER = $GL_REN（CPU 软渲染，性能会掉到 1/40）"
                fix "检查 GALLIUM_DRIVER=d3d12 与 MESA_LOADER_DRIVER_OVERRIDE=d3d12"
            else
                bad "GL_RENDERER = $GL_REN（未匹配期望的 $EXPECT_GPU）"
            fi

            [ "$T3D" = "ok" ]   && ok "3D 纹理 64³ 创建成功" || { bad "3D 纹理创建失败"; GL_OK=1; }
            [ "$FBO" = "ok" ]   && ok "FBO 完整（离屏渲染可用）" || { bad "FBO 不完整"; GL_OK=1; }
            [ "$SHADER" = "ok" ] && ok "GLSL 330 着色器编译通过" || { bad "GLSL 编译失败"; GL_OK=1; }
            if [ -n "$MAX3D" ] && [ "$MAX3D" -ge 128 ] 2>/dev/null; then
                ok "MAX_3D_TEXTURE_SIZE = $MAX3D"
            else
                bad "MAX_3D_TEXTURE_SIZE = ${MAX3D:-?}（至少需要 128）"
                GL_OK=1
            fi
            [ "$GL_OK" -eq 0 ] && ok "探针整体通过"
        fi
    fi
fi

# ---------------------------------------------------------------------------
# 汇总
# ---------------------------------------------------------------------------
printf '\n%s\n' "============================================================="
printf '  通过 %s%d%s 项 ｜ 失败 %s%d%s 项 ｜ 警告 %s%d%s 项\n' \
    "$C_OK" "$N_PASS" "$C_RST" "$C_BAD" "$N_FAIL" "$C_RST" "$C_WARN" "$N_WARN" "$C_RST"

if [ "$N_FAIL" -eq 0 ]; then
    printf '  %sPASS%s — 环境就绪，可以开工。\n' "$C_OK" "$C_RST"
    printf '%s\n' "============================================================="
    exit 0
fi

printf '  %sFAIL%s — 环境未就绪，请按下列提示修复：\n' "$C_BAD" "$C_RST"
printf '%s\n' "============================================================="
if [ ${#FIXES[@]} -eq 0 ]; then
    printf '  （没有可用的自动建议，请查看上方失败项）\n'
else
    for i in "${!FIXES[@]}"; do
        printf '  %d) %s\n' "$((i + 1))" "${FIXES[$i]}"
    done
fi
exit 1
