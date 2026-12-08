#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# Phase 1 验收（里程碑 M1：算法闭环）
#
# 判定标准（与 方案设计.md §9、计划书.md S1.8 一致）：
#   * 自洽目标（由三维形体投影生成）  像素误差 < 2%
#   * 不自洽目标（圆/方/环，互不相容） 像素误差 < 8%
#   * 同 seed 两次运行结果必须逐字节一致
#
# 用法：
#     bash experiments/acceptance.sh
#
# 退出码：0 = 全部通过；1 = 有失败项。
# ---------------------------------------------------------------------------
set -uo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.." || exit 1

BIN=./build/shadow_solver
OUT=runs/acceptance
SELF_LIMIT=2.0
INCONSISTENT_LIMIT=8.0

if [ ! -x "$BIN" ]; then
    echo "错误: 找不到 $BIN，请先构建："
    echo "    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j\$(nproc)"
    exit 1
fi
mkdir -p "$OUT"

# 验收参数说明：
#   * 关闭正则化（不加 --degree/--prune/--post）——M1 衡量的是**拟合能力**，
#     正则化是 S1.6 引入的视觉质量取舍，会主动牺牲数据项换取结构规整，
#     把它算进 M1 会让"误差"失去意义（正则化后的最优解本来就不是数据最优解）。
#   * --auto 同时尝试「单层」与「多分辨率」并取更优者。实测两者互有胜负：
#     自洽目标上单层常能找到精确解（cross 0.00% vs 多分辨率 2.16%），
#     不自洽目标上多分辨率更好（demo 4.94% vs 5.37%）。
SOLVE_ARGS=(--res 64 --seed 1 --repeat 3 --auto)

n_pass=0
n_fail=0
declare -a failures=()

# 运行一次求解，把"最终数据项误差"和"总耗时"打到 stdout（形如 "1.17 4.81"）
solve_once() {
    local target="$1"
    local out
    out=$("$BIN" solve --target "$target" "${SOLVE_ARGS[@]}" --out "$OUT/last.vox" 2>&1)
    local rc=$?
    if [ "$rc" -ne 0 ]; then
        return 1
    fi
    local err secs
    err=$(printf '%s\n' "$out" | grep '最终数据项' | sed 's/.*误差 \([0-9.]*\)%.*/\1/')
    secs=$(printf '%s\n' "$out" | grep '总耗时' | sed 's/.*总耗时 \([0-9.]*\) 秒.*/\1/')
    if [ -z "$err" ]; then
        return 1
    fi
    printf '%s %s\n' "$err" "${secs:-?}"
}

# 比较：$1 < $2 返回 0
lt() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a + 0 < b + 0) }'; }

echo "==================== Phase 1 验收（M1） ===================="
echo "求解参数: ${SOLVE_ARGS[*]}"
echo

printf '%-28s %8s %8s %8s %6s\n' "目标" "误差" "阈值" "耗时(s)" "判定"
printf '%s\n' "----------------------------------------------------------------------"

check() {
    local label="$1"
    local target="$2"
    local limit="$3"

    local result err secs verdict
    result=$(solve_once "$target")
    if [ -z "$result" ]; then
        printf '%-28s %8s %8s %8s %6s\n' "$label" "-" "$limit%" "-" "错误"
        n_fail=$((n_fail + 1))
        failures+=("$label：求解失败")
        return
    fi
    err=$(printf '%s' "$result" | awk '{print $1}')
    secs=$(printf '%s' "$result" | awk '{print $2}')

    if lt "$err" "$limit"; then
        verdict="通过"
        n_pass=$((n_pass + 1))
    else
        verdict="失败"
        n_fail=$((n_fail + 1))
        failures+=("$label：误差 $err% 未达到 < $limit%")
    fi
    printf '%-28s %7s%% %7s%% %8s %6s\n' "$label" "$err" "$limit" "$secs" "$verdict"
}

# ---- 自洽目标：由三维形体投影得到，按定义存在精确解 ----
for shape in sphere torus cross; do
    if ! "$BIN" gen-solid --shape "$shape" --res 64 --size 128 --out "$OUT" >/dev/null 2>&1; then
        n_fail=$((n_fail + 1))
        failures+=("gen-solid $shape 生成失败")
        continue
    fi
    check "自洽 · $shape" "$OUT/$shape.tgt" "$SELF_LIMIT"
done

# ---- 不自洽目标：三张图互不相容，存在固有下界 ----
check "不自洽 · demo(圆/方/环)" "assets/targets/demo.tgt" "$INCONSISTENT_LIMIT"

# ---- 可复现性：同 seed 两次结果必须逐字节一致 ----
echo
echo "---- 可复现性 ----"
"$BIN" solve --target assets/targets/demo.tgt "${SOLVE_ARGS[@]}" --out "$OUT/rep_a.vox" >/dev/null 2>&1
"$BIN" solve --target assets/targets/demo.tgt "${SOLVE_ARGS[@]}" --out "$OUT/rep_b.vox" >/dev/null 2>&1
if [ -f "$OUT/rep_a.vox" ] && [ -f "$OUT/rep_b.vox" ]; then
    a=$(sha256sum "$OUT/rep_a.vox" | cut -d' ' -f1)
    b=$(sha256sum "$OUT/rep_b.vox" | cut -d' ' -f1)
    if [ "$a" = "$b" ]; then
        echo "  同 seed 两次结果 sha256 一致 ✓  ${a:0:16}…"
        n_pass=$((n_pass + 1))
    else
        echo "  同 seed 两次结果不一致 ✗"
        echo "    $a"
        echo "    $b"
        n_fail=$((n_fail + 1))
        failures+=("可复现性：同 seed 结果不一致")
    fi
else
    echo "  可复现性检查：文件未生成 ✗"
    n_fail=$((n_fail + 1))
    failures+=("可复现性：输出文件缺失")
fi

echo
echo "=========================================================="
printf '通过 %d 项，失败 %d 项\n' "$n_pass" "$n_fail"
if [ "$n_fail" -eq 0 ]; then
    echo "M1 验收通过 ✓"
    echo "=========================================================="
    exit 0
fi
echo "M1 验收未通过："
for f in "${failures[@]}"; do
    echo "  - $f"
done
echo "=========================================================="
exit 1
