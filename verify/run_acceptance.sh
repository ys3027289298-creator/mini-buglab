#!/usr/bin/env bash
# =============================================================================
# splitter 四项验收一键复跑
#
#   第1项  检查工具退出报告：ASan+LSan 跑修复后的 tests/test_splitter，
#          退出时报出的泄漏字节数必须为 0（同时进程退出码为 0、无 sanitizer 报错）
#   第2项  切 100 段单轮耗时：single 模式逐轮计时，中位数 <= 30 us
#          （任务允许的权衡上限 35 us，超过 35 判失败）
#   第3项  切 100 段重复 10000 次的批量样本：batch 模式整批计时，
#          摊到每轮的中位数 <= 12 us
#   第4项  同一段文本连切十遍：rss 模式每轮后采 VmRSS，
#          第十轮后相对基线（十轮开始前）的差必须为 0 kB，且每轮回落到基线
#
# 四项各自判定、各自出表，脚本不合成总评。原始日志全部落在 verify/results/。
# 用法：bash verify/run_acceptance.sh
# =============================================================================
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RES="$ROOT/verify/results"
BUILD="$ROOT/verify/build"
mkdir -p "$RES" "$BUILD"
CC="${CC:-gcc}"
CCOMMON="-std=c11 -Wall -Wextra -I$ROOT/include"

PASS=0; FAIL=0
record() { # item verdict detail...
  local item="$1" verdict="$2" metric="$3" threshold="$4" measured="$5"
  printf '%s\t%s\t%s\t%s\t%s\n' "$item" "$verdict" "$metric" "$threshold" "$measured" \
    | tee -a "$RES/summary.tsv"
  if [ "$verdict" = "PASS" ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); fi
}

: > "$RES/summary.tsv"
echo "==> ROOT=$ROOT"
echo "==> CC=$($CC --version | head -1)"

# ---------------------------------------------------------------------------
# 构建：修复后的仓库驱动（ASan，与 Makefile MODE=asan 同一 sanitizer 集合）
#       以及测量程序的 O0（对齐 Makefile 默认 -g 无优化）/ O2 两档
# ---------------------------------------------------------------------------
echo "==> build test_splitter_asan"
$CC $CCOMMON -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$ROOT/tests/test_splitter.c" "$ROOT/src/splitter.c" \
    -o "$BUILD/test_splitter_asan" || { echo "BUILD FAILED"; exit 3; }

echo "==> build bench_O0 / bench_O2 / bench_asan"
$CC $CCOMMON -g -O0 "$ROOT/verify/splitter_bench.c" "$ROOT/src/splitter.c" \
    -o "$BUILD/bench_O0" || exit 3
$CC $CCOMMON -g -O2 "$ROOT/verify/splitter_bench.c" "$ROOT/src/splitter.c" \
    -o "$BUILD/bench_O2" || exit 3
$CC $CCOMMON -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$ROOT/verify/splitter_bench.c" "$ROOT/src/splitter.c" \
    -o "$BUILD/bench_asan" || exit 3

# 基线（修复前，取自 git HEAD 的驱动），仅作对照证据；失败不影响验收
if command -v git >/dev/null 2>&1 && git -C "$ROOT" rev-parse HEAD >/dev/null 2>&1; then
  BD="$BUILD/baseline_head"; mkdir -p "$BD"
  git -C "$ROOT" show HEAD:tests/test_splitter.c > "$BD/test_splitter_old.c" 2>/dev/null || true
  if [ -s "$BD/test_splitter_old.c" ]; then
    $CC $CCOMMON -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
        "$BD/test_splitter_old.c" "$ROOT/src/splitter.c" -o "$BD/test_old_asan" 2>/dev/null || true
    if [ -x "$BD/test_old_asan" ]; then
      ASAN_OPTIONS=detect_leaks=1 "$BD/test_old_asan" \
        > "$RES/00_baseline_asan_stdout.txt" 2> "$RES/00_baseline_asan_report.txt" || true
      echo "==> baseline (HEAD) leak summary: $(grep 'SUMMARY' "$RES/00_baseline_asan_report.txt" || echo 'none')"
    fi
  fi
fi

# ---------------------------------------------------------------------------
# 第 1 项：检查工具退出报告，泄漏字节数必须为 0
# ---------------------------------------------------------------------------
echo "==> ITEM 1: ASan/LSan exit report"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$BUILD/test_splitter_asan" \
    > "$RES/01_fixed_asan_stdout.txt" 2> "$RES/01_fixed_asan_report.txt"
I1_EXIT=$?
I1_SUM=$(grep -oE 'SUMMARY: AddressSanitizer: [0-9]+ byte\(s\) leaked in [0-9]+ allocation\(s\)' \
         "$RES/01_fixed_asan_report.txt" | head -1 || true)
I1_BYTES=$(printf '%s' "$I1_SUM" | grep -oE '[0-9]+ byte' | grep -oE '[0-9]+' || echo 0)
I1_ALLOCS=$(printf '%s' "$I1_SUM" | grep -oE 'in [0-9]+ allocation' | grep -oE '[0-9]+' || echo 0)
I1_ERRORS=$(grep -cE 'ERROR: (AddressSanitizer|LeakSanitizer|UndefinedBehaviorSanitizer)' \
            "$RES/01_fixed_asan_report.txt" || true)
echo "    exit=$I1_EXIT leaked_bytes=$I1_BYTES allocs=$I1_ALLOCS sanitizer_errors=$I1_ERRORS"
if [ "$I1_BYTES" = "0" ] && [ "$I1_ALLOCS" = "0" ] && [ "$I1_EXIT" = "0" ] && [ "$I1_ERRORS" = "0" ]; then
  record "1-leak-report" PASS "LSan 退出报告泄漏字节数" "=0 bytes" "${I1_BYTES} bytes / ${I1_ALLOCS} alloc / exit ${I1_EXIT}"
else
  record "1-leak-report" FAIL "LSan 退出报告泄漏字节数" "=0 bytes" "${I1_BYTES} bytes / ${I1_ALLOCS} alloc / exit ${I1_EXIT} / errors ${I1_ERRORS}"
fi

# ---------------------------------------------------------------------------
# 第 2 项：切 100 段单轮耗时（每轮单独 clock 计时，取中位数）
# 主判定用 O0（与 Makefile 默认 -g 无优化一致，最保守）；O2 作对照
# ---------------------------------------------------------------------------
echo "==> ITEM 2: single-round latency (100 segments)"
"$BUILD/bench_O0" single 2000 onepass > "$RES/02_single_onepass_O0.txt" 2>&1
"$BUILD/bench_O2" single 2000 onepass > "$RES/02_single_onepass_O2.txt" 2>&1
"$BUILD/bench_O2" single 1000 span     > "$RES/02_single_span_O2.txt" 2>&1
I2_P50_O0=$(grep -oE 'p50=[0-9.]+' "$RES/02_single_onepass_O0.txt" | cut -d= -f2)
I2_P99_O0=$(grep -oE 'p99=[0-9.]+' "$RES/02_single_onepass_O0.txt" | cut -d= -f2)
I2_P50_O2=$(grep -oE 'p50=[0-9.]+' "$RES/02_single_onepass_O2.txt" | cut -d= -f2)
echo "    onepass p50 O0=${I2_P50_O0}us p99 O0=${I2_P99_O0}us ; O2 p50=${I2_P50_O2}us"
# awk 比较浮点；<=30 通过，30..35 为任务允许的权衡区间（仍记 PASS 但标注 tradeoff），>35 失败
I2_VERDICT=$(awk -v v="$I2_P50_O0" 'BEGIN{ if (v <= 30) print "PASS"; else if (v <= 35) print "PASS_TRADEOFF_35"; else print "FAIL" }')
record "2-single-100seg" "$I2_VERDICT" "单轮(切100段+拷贝+释放)中位耗时" "<=30us (权衡上限35)" \
  "O0 p50=${I2_P50_O0}us p99=${I2_P99_O0}us; O2 p50=${I2_P50_O2}us"

# ---------------------------------------------------------------------------
# 第 3 项：切 100 段重复 10000 次的批量样本，摊到每轮
# ---------------------------------------------------------------------------
echo "==> ITEM 3: batch 100 segments x 10000 rounds"
"$BUILD/bench_O0" batch 20 onepass > "$RES/03_batch_onepass_O0.txt" 2>&1
"$BUILD/bench_O2" batch 20 onepass > "$RES/03_batch_onepass_O2.txt" 2>&1
"$BUILD/bench_O2" batch 10 span     > "$RES/03_batch_span_O2.txt" 2>&1
I3_MED_O0=$(grep -oE 'amort_median_us=[0-9.]+' "$RES/03_batch_onepass_O0.txt" | cut -d= -f2)
I3_MEAN_O0=$(grep -oE 'amort_mean_us=[0-9.]+' "$RES/03_batch_onepass_O0.txt" | cut -d= -f2)
I3_MAX_O0=$(grep -oE 'amort_max_us=[0-9.]+' "$RES/03_batch_onepass_O0.txt" | cut -d= -f2)
I3_MED_O2=$(grep -oE 'amort_median_us=[0-9.]+' "$RES/03_batch_onepass_O2.txt" | cut -d= -f2)
echo "    batch amort median O0=${I3_MED_O0}us mean=${I3_MEAN_O0} max-batch=${I3_MAX_O0}; O2 median=${I3_MED_O2}"
I3_VERDICT=$(awk -v v="$I3_MED_O0" 'BEGIN{ print (v <= 12) ? "PASS" : "FAIL" }')
record "3-batch-x10000" "$I3_VERDICT" "批量样本摊到每轮(100段)" "<=12us/轮" \
  "O0 median=${I3_MED_O0}us mean=${I3_MEAN_O0}us worstBatch=${I3_MAX_O0}us; O2 median=${I3_MED_O2}us"

# ---------------------------------------------------------------------------
# 第 4 项：十遍 RSS 曲线，前后两次采样之差必须为 0
# ---------------------------------------------------------------------------
echo "==> ITEM 4: RSS curve over 10 rounds"
"$BUILD/bench_O0" rss 100 onepass > "$RES/04_rss_100_onepass_O0.txt" 2>&1; I4_RC_O0=$?
"$BUILD/bench_O2" rss 100 onepass > "$RES/04_rss_100_onepass_O2.txt" 2>&1; I4_RC_O2=$?
"$BUILD/bench_O2" rss demo onepass > "$RES/04_rss_demo_onepass_O2.txt" 2>&1; I4_RC_DEMO=$?
I4_DELTA=$(grep -oE 'delta_kb=-?[0-9]+' "$RES/04_rss_100_onepass_O2.txt" | tail -1 | cut -d= -f2)
I4_BASE=$(grep -oE 'baseline_kb=[0-9]+' "$RES/04_rss_100_onepass_O2.txt" | cut -d= -f2)
I4_FINAL=$(grep -oE 'final_kb=[0-9]+' "$RES/04_rss_100_onepass_O2.txt" | cut -d= -f2)
I4_FLAT=$(grep -cE '^[0-9]+ [0-9]+ 0$' "$RES/04_rss_100_onepass_O2.txt" || true)
echo "    RSS100 O2 base=${I4_BASE} final=${I4_FINAL} delta=${I4_DELTA}kB zero-delta rounds=${I4_FLAT}/10 rc=${I4_RC_O2}; O0 rc=${I4_RC_O0}; demo rc=${I4_RC_DEMO}"
if [ "$I4_DELTA" = "0" ] && [ "$I4_FLAT" = "10" ] && [ "$I4_RC_O2" = "0" ] && [ "$I4_RC_O0" = "0" ] && [ "$I4_RC_DEMO" = "0" ]; then
  record "4-rss-10rounds" PASS "十轮后 VmRSS 前后采样差" "delta = 0 kB" \
    "base=${I4_BASE}kB final=${I4_FINAL}kB delta=${I4_DELTA}kB; 10/10 轮回基线"
else
  record "4-rss-10rounds" FAIL "十轮后 VmRSS 前后采样差" "delta = 0 kB" \
    "base=${I4_BASE} final=${I4_FINAL} delta=${I4_DELTA} flatRounds=${I4_FLAT}/10 rcO2=${I4_RC_O2}"
fi

# ---------------------------------------------------------------------------
# 补充证据（不计入四项判定）：20 万轮 = 2000 万段拷贝/释放的长样本 RSS 平坦度
# ---------------------------------------------------------------------------
echo "==> SUPPLEMENT: stress 200000 rounds (20M segment copies)"
"$BUILD/bench_O2" stress 200000 onepass > "$RES/08_stress_200k_O2.txt" 2>&1
echo "    O2: $(grep 'stress_result' "$RES/08_stress_200k_O2.txt")"
"$BUILD/bench_O0" stress 200000 onepass > "$RES/08_stress_200k_O0.txt" 2>&1
echo "    O0: $(grep 'stress_result' "$RES/08_stress_200k_O0.txt")"

# ---------------------------------------------------------------------------
echo
echo "==================== splitter acceptance summary (per-item) ===================="
column -t -s $'\t' "$RES/summary.tsv" 2>/dev/null || cat "$RES/summary.tsv"
echo "-------------------------------------------------------------------------------"
echo "PASS items: $PASS / 4   FAIL items: $FAIL / 4   (四项分开判定，不合成总评)"
echo "Raw logs: $RES"
[ "$FAIL" -eq 0 ]
