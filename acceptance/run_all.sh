#!/usr/bin/env bash
#
# queue2（SPSC 无锁队列）修复验收一键脚本。
#
# 产出：
#   artifacts/reports/segment1_functional.md      —— 验收第一段：单线程功能报告（由本脚本数据 + 人工整理）
#   artifacts/reports/segment2_concurrency_tsan.md —— 验收第二段：并发检查工具(ThreadSanitizer)双线程报告
#   artifacts/reports/m1_stress360_run{1,2}.log + m1_verify_run{1,2}.json
#       M1 360000 次压测跑两遍，脚本打印计数差，两侧日志/快照/SQLite 独立对账必须全 0
#   artifacts/reports/m2_timed1s_run{1,2}.log + m2_verify_run{1,2}.json
#       M2 双线程 1 秒，两侧末尾快照 + 日志 + 数据库行数对账差为 0
#   artifacts/reports/m3_bench_raw_run{1,2}.log + m3_throughput.log
#       M3 一秒队列吞吐（纯队列计时，另附带记账路径的端到端数字），下限 3,000,000
#   artifacts/reports/m4_size_probe.log + m4_nm_*.txt
#       M4 符号表量队列结构尺寸，上限 256 字节
#   artifacts/reports/tsan_before_fix.log / tsan_after_fix_*.log
#       交错检测：修复前竞争定位 / 修复后零告警
#   artifacts/reports/gate_results.tsv           —— 四个口径各自的测量值与判定（不平均）
#
# 用法: bash acceptance/run_all.sh
# 依赖: gcc、clang(可选，交叉复核)、python3(标准库 sqlite3)、nm/readelf、setarch、timeout。
#
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
ACC="$ROOT/acceptance"
BIN="$ACC/build"
BGBIN="$BIN/buggy"
RPT="$ROOT/artifacts/reports"
RUNS="$ROOT/artifacts/runs"
BASE_SHA="4dd898f61592f56f3a2d2ecb3bfc028eac6af591"
THRESH_TPUT=3000000   # M3：一秒吞吐下限（元素/秒，保守口径）
SIZE_LIMIT=256        # M4：队列结构字节上限
STRESS_N=360000       # M1：三十六万次

mkdir -p "$BIN" "$BGBIN" "$RPT" "$RUNS"

GCC="${CC:-gcc}"
CFLAGS="-std=c11 -Wall -Wextra -I$ROOT/include -O2 -g"
TSAN_CFLAGS="-std=c11 -Wall -Wextra -I$ROOT/include -O1 -g -fsanitize=thread -fno-omit-frame-pointer"
# 本机内核 6.18/WSL2 下 TSan 需关闭 ASLR 才能初始化（否则报 unexpected memory mapping）。
TSAN_WRAP=(setarch x86_64 -R env TSAN_OPTIONS="halt_on_error=0:report_thread_limit=8")
PYV="python3 -I $ACC/verify_counts.py"

GATE_TSV="$RPT/gate_results.tsv"
echo -e "gate\tmetric\tvalue\tthreshold\tverdict" > "$GATE_TSV"
FAIL_COUNT=0
gate() { # gate id metric value threshold verdict(0/1)
    local id="$1" metric="$2" value="$3" thresh="$4" ok="$5"
    local v="PASS"; [ "$ok" = "1" ] || { v="FAIL"; FAIL_COUNT=$((FAIL_COUNT+1)); }
    echo -e "${id}\t${metric}\t${value}\t${thresh}\t${v}" >> "$GATE_TSV"
    printf '[GATE %s] %s = %s (limit %s) -> %s\n' "$id" "$metric" "$value" "$thresh" "$v"
}
log() { echo "$@"; }

# ---------------------------------------------------------------- 构建
log "== [build] 固定版验收驱动 =="
"$GCC" $CFLAGS "$ACC/func_single.c"  "$ROOT/src/queue2.c" -lsqlite3 -lpthread -o "$BIN/func_single"   || { echo "build func_single failed"; exit 2; }
"$GCC" $CFLAGS "$ACC/stress360.c"   "$ROOT/src/queue2.c" -lsqlite3 -lpthread -o "$BIN/stress360"     || { echo "build stress360 failed"; exit 2; }
"$GCC" $CFLAGS "$ACC/timed1s.c"     "$ROOT/src/queue2.c" -lsqlite3 -lpthread -o "$BIN/timed1s"       || { echo "build timed1s failed"; exit 2; }
"$GCC" $CFLAGS "$ACC/bench_raw.c"   "$ROOT/src/queue2.c" -lpthread -o "$BIN/bench_raw"               || { echo "build bench_raw failed"; exit 2; }
"$GCC" $CFLAGS "$ACC/size_probe.c"  "$ROOT/src/queue2.c" -o "$BIN/size_probe"                       || { echo "build size_probe failed"; exit 2; }
"$GCC" $TSAN_CFLAGS "$ROOT/tests/test_queue2.c" "$ROOT/src/queue2.c" -lpthread -o "$BIN/test_queue2_tsan" || { echo "build tsan test failed"; exit 2; }
"$GCC" $TSAN_CFLAGS "$ACC/stress360.c" "$ROOT/src/queue2.c" -lsqlite3 -lpthread -o "$BIN/stress360_tsan" || { echo "build tsan stress failed"; exit 2; }

# 提取基线（未修复）源码，用于修复前 TSan 定位与原生负对照
log "== [build] 提取基线 $BASE_SHA 的未修复 queue2 =="
mkdir -p "$ACC/buggy"
git -C "$ROOT" show "$BASE_SHA:include/queue2.h" > "$ACC/buggy/queue2.h"
git -C "$ROOT" show "$BASE_SHA:src/queue2.c"     > "$ACC/buggy/queue2.c"
git -C "$ROOT" show "$BASE_SHA:tests/test_queue2.c" > "$ACC/buggy/test_queue2_orig.c"
"$GCC" -std=c11 -Wall -Wextra -I"$ACC/buggy" -O2 -g "$ACC/timed1s.c" "$ACC/buggy/queue2.c" \
    -lsqlite3 -lpthread -o "$BGBIN/timed1s_buggy" || { echo "build buggy timed failed"; exit 2; }
"$GCC" -std=c11 -Wall -Wextra -I"$ACC/buggy" -O1 -g -fsanitize=thread -fno-omit-frame-pointer \
    "$ACC/buggy/test_queue2_orig.c" "$ACC/buggy/queue2.c" -lpthread -o "$BGBIN/test_queue2_buggy_tsan" \
    || { echo "build buggy tsan failed"; exit 2; }
if command -v clang >/dev/null 2>&1; then
    clang -std=c11 -Wall -Wextra -I"$ROOT/include" -O1 -g -fsanitize=thread -fno-omit-frame-pointer \
        "$ROOT/tests/test_queue2.c" "$ROOT/src/queue2.c" -lpthread -o "$BIN/test_queue2_clang_tsan" \
        && echo "clang-tsan build ok" || echo "clang-tsan build failed (non-fatal)"
fi

# ------------------------------------------------- 第二段先取：修复前 TSan 定位
log "== [segment B-diag] 修复前 ThreadSanitizer（应报竞争并定位 queue2.c） =="
timeout 180 "${TSAN_WRAP[@]}" "$BGBIN/test_queue2_buggy_tsan" \
    > "$RPT/tsan_before_fix.log" 2>&1
BEFORE_RC=$?
BEFORE_RACES=$(grep -c 'WARNING: ThreadSanitizer' "$RPT/tsan_before_fix.log" || true)
grep -E 'SUMMARY: ThreadSanitizer|queue2: prod' "$RPT/tsan_before_fix.log" | head -8 || true
log "修复前 TSan rc=$BEFORE_RC race_blocks=$BEFORE_RACES"

# ------------------------------------------------- 验收第一段：单线程功能
log "== [segment 1] 单线程功能：func_single N=$STRESS_N =="
D1="$RUNS/seg1_single"; rm -rf "$D1"; mkdir -p "$D1"
timeout 120 "$BIN/func_single" "$STRESS_N" "$D1" > "$RPT/seg1_functional_run.log" 2>&1
S1_RC=$?
cat "$RPT/seg1_functional_run.log"
$PYV --dir "$D1" --expect "$STRESS_N" > "$RPT/seg1_functional_verify.json" 2>&1
S1_VERIFY=$(grep -o '"VERDICT": "[A-Z]*"' "$RPT/seg1_functional_verify.json" | head -1 | awk '{print $2}' | tr -d '",')
S1_LINE_OK=$(grep -c 'result=PASS' "$RPT/seg1_functional_run.log" || true)
gate S1 "single_thread_360k_diff_and_seq" "rc=$S1_RC verify=$S1_VERIFY line_pass=$S1_LINE_OK" "PASS" \
    "$([ "$S1_RC" = 0 ] && [ "$S1_VERIFY" = PASS ] && [ "$S1_LINE_OK" = 1 ] && echo 1 || echo 0)"

log "== [segment 1] 单线程重复 100 遍 x 10000（无交错，不应出现计数差） =="
LOOP_LOG="$RPT/seg1_loop100.log"; : > "$LOOP_LOG"
LOOP_BAD=0
for i in $(seq 1 100); do
    DL="$RUNS/seg1_loop/r$i"; rm -rf "$DL"; mkdir -p "$DL"
    out=$(timeout 60 "$BIN/func_single" 10000 "$DL" 2>&1)
    if ! echo "$out" | grep -q 'result=PASS'; then
        LOOP_BAD=$((LOOP_BAD+1)); echo "round $i FAIL: $out" >> "$LOOP_LOG"
    fi
done
echo "single_loop rounds=100 bad=$LOOP_BAD" | tee -a "$LOOP_LOG"
gate S1b "single_thread_loop_100x10000_bad_rounds" "$LOOP_BAD" "0" "$([ "$LOOP_BAD" = 0 ] && echo 1 || echo 0)"

# ------------------------------------------------- M1：360k 压测两遍
for i in 1 2; do
    log "== [M1 run$i] stress360 N=$STRESS_N 双线程 =="
    DM="$RUNS/m1_run$i"; rm -rf "$DM"; mkdir -p "$DM"
    timeout 120 "$BIN/stress360" "$STRESS_N" "$DM" > "$RPT/m1_stress360_run$i.log" 2>&1
    RC=$?
    cat "$RPT/m1_stress360_run$i.log"
    $PYV --dir "$DM" --expect "$STRESS_N" > "$RPT/m1_verify_run$i.json" 2>&1
    V=$(grep -o '"VERDICT": "[A-Z]*"' "$RPT/m1_verify_run$i.json" | head -1 | awk '{print $2}' | tr -d '",')
    DIFF=$(sed -n 's/.*diff=\([-0-9]*\).*/\1/p' "$RPT/m1_stress360_run$i.log" | head -1)
    LP=$(grep -o '"producer_log_lines": [0-9]*' "$RPT/m1_verify_run$i.json" | awk '{print $2}')
    LC=$(grep -o '"consumer_log_lines": [0-9]*' "$RPT/m1_verify_run$i.json" | awk '{print $2}')
    gate "M1-r$i" "stress360_diff_printed_and_four_sources" "driver_diff=$DIFF logP=$LP logC=$LC verify=$V rc=$RC" "diff=0/VERDICT=PASS" \
        "$([ "$RC" = 0 ] && [ "$DIFF" = 0 ] && [ "$V" = PASS ] && [ "$LP" = "$STRESS_N" ] && [ "$LC" = "$STRESS_N" ] && echo 1 || echo 0)"
done

# ------------------------------------------------- M2：1 秒双线程快照对账两遍
for i in 1 2; do
    log "== [M2 run$i] timed1s 1.0s 双线程 + 两侧快照/日志/DB =="
    DT="$RUNS/m2_run$i"; rm -rf "$DT"; mkdir -p "$DT"
    timeout 60 "$BIN/timed1s" 1.0 "$DT" > "$RPT/m2_timed1s_run$i.log" 2>&1
    RC=$?
    cat "$RPT/m2_timed1s_run$i.log"
    $PYV --dir "$DT" > "$RPT/m2_verify_run$i.json" 2>&1
    V=$(grep -o '"VERDICT": "[A-Z]*"' "$RPT/m2_verify_run$i.json" | head -1 | awk '{print $2}' | tr -d '",')
    DIFF=$(sed -n 's/.*diff=\([-0-9]*\).*/\1/p' "$RPT/m2_timed1s_run$i.log" | head -1)
    PS=$(grep -o '"producer_snapshot_count": [0-9]*' "$RPT/m2_verify_run$i.json" | awk '{print $2}')
    CS=$(grep -o '"consumer_snapshot_count": [0-9]*' "$RPT/m2_verify_run$i.json" | awk '{print $2}')
    gate "M2-r$i" "one_second_snapshot_diff" "driver_diff=$DIFF snapP=$PS snapC=$CS verify=$V rc=$RC" "diff=0/VERDICT=PASS" \
        "$([ "$RC" = 0 ] && [ "$DIFF" = 0 ] && [ "$PS" = "$CS" ] && [ "$V" = PASS ] && echo 1 || echo 0)"
done

# ------------------------------------------------- M3：一秒吞吐（纯队列，两遍取保守值）
MIN_ITEMS=0; MIN_OPS=0
for i in 1 2; do
    log "== [M3 run$i] bench_raw 1.0s 纯队列计时 =="
    timeout 60 "$BIN/bench_raw" 1.0 > "$RPT/m3_bench_raw_run$i.log" 2>&1
    RC=$?
    cat "$RPT/m3_bench_raw_run$i.log"
    IT=$(sed -n 's/.*items_per_s=\([0-9][0-9]*\).*/\1/p' "$RPT/m3_bench_raw_run$i.log" | head -1)
    OP=$(sed -n 's/.*ops_per_s=(p+c)\/wall=\([0-9][0-9]*\).*/\1/p' "$RPT/m3_bench_raw_run$i.log" | head -1)
    [ "$RC" = 0 ] || { IT=0; OP=0; }
    [ "$MIN_ITEMS" = 0 ] && MIN_ITEMS=$IT || MIN_ITEMS=$(awk "BEGIN{print ($IT<$MIN_ITEMS)?$IT:$MIN_ITEMS}")
    [ "$MIN_OPS" = 0 ]   && MIN_OPS=$OP   || MIN_OPS=$(awk "BEGIN{print ($OP<$MIN_OPS)?$OP:$MIN_OPS}")
done
# 带日志+SQLite 记账路径的端到端吞吐（来自 M2 第一遍），仅作透明参照
E2E_IT=$(sed -n 's/.*items_per_s_window=\([0-9][0-9]*\).*/\1/p' "$RPT/m2_timed1s_run1.log" | head -1)
E2E_OP=$(sed -n 's/.*ops_per_s_wall=\([0-9][0-9]*\).*/\1/p' "$RPT/m2_timed1s_run1.log" | head -1)
{
    echo "M3 throughput (pure queue, two 1s runs, conservative min):"
    echo "  min items/s = $MIN_ITEMS  (threshold $THRESH_TPUT items/s)"
    echo "  min ops/s   = $MIN_OPS     (push+pop calls)"
    echo "M2 end-to-end with per-record log + SQLite accounting (run1):"
    echo "  items/s(window) = $E2E_IT ; ops/s(wall) = $E2E_OP"
} > "$RPT/m3_throughput.log"
cat "$RPT/m3_throughput.log"
gate M3 "throughput_items_per_s_min_of_2" "$MIN_ITEMS" "$THRESH_TPUT" \
    "$(awk "BEGIN{exit !($MIN_ITEMS >= $THRESH_TPUT)}" && echo 1 || echo 0)"

# ------------------------------------------------- M4：符号表量结构尺寸
log "== [M4] sizeof + nm -S / readelf 符号表 =="
"$BIN/size_probe" "$SIZE_LIMIT" > "$RPT/m4_size_probe.log" 2>&1
S4_RC=$?
cat "$RPT/m4_size_probe.log"
{
    echo "\$ nm -S acceptance/build/size_probe | grep g_queue"
    nm -S "$BIN/size_probe" | grep -E ' g_queue$' || true
    echo "\$ readelf -sW acceptance/build/size_probe | grep g_queue"
    readelf -sW "$BIN/size_probe" | grep 'g_queue' || true
    echo "\$ nm -S acceptance/build/stress360 | grep ' q$'   (驱动内静态实例)"
    nm -S "$BIN/stress360" | awk '$NF=="q"' || true
    echo "\$ nm -S acceptance/build/test_queue2_tsan | awk '\$NF==\"q\"'"
    nm -S "$BIN/test_queue2_tsan" | awk '$NF=="q"' || true
} > "$RPT/m4_nm_symbol_size.txt" 2>&1
cat "$RPT/m4_nm_symbol_size.txt"
HEXSIZE=$(nm -S "$BIN/size_probe" | awk '$NF=="g_queue"{print $2}' | head -1)
SYMSIZE=$((16#$HEXSIZE))
SIZEOF=$(sed -n 's/.*sizeof(lq_t)=\([0-9]*\).*/\1/p' "$RPT/m4_size_probe.log" | head -1)
gate M4 "queue_struct_symbol_size_bytes" "symbol=$SYMSIZE sizeof=$SIZEOF" "<= $SIZE_LIMIT" \
    "$([ "$S4_RC" = 0 ] && [ "$SYMSIZE" -le "$SIZE_LIMIT" ] && [ "$SIZEOF" -le "$SIZE_LIMIT" ] && echo 1 || echo 0)"

# ------------------------------------------------- 验收第二段：修复后 TSan 双线程
log "== [segment 2] 修复后 ThreadSanitizer：仓库驱动双线程 x2 =="
TSAN_CLEAN=1
for i in 1 2; do
    timeout 240 "${TSAN_WRAP[@]}" "$BIN/test_queue2_tsan" > "$RPT/tsan_after_fix_repo_run$i.log" 2>&1
    RC=$?
    WARN=$(grep -c 'WARNING: ThreadSanitizer' "$RPT/tsan_after_fix_repo_run$i.log" || true)
    TAIL=$(tail -1 "$RPT/tsan_after_fix_repo_run$i.log")
    echo "after-fix repo tsan run$i rc=$RC warnings=$WARN tail='$TAIL'"
    cat "$RPT/tsan_after_fix_repo_run$i.log" | grep -E 'queue2:|SUMMARY|WARNING' | head -6 || true
    if [ "$RC" != 0 ] || [ "$WARN" != 0 ] || ! grep -q 'queue2: PASS' "$RPT/tsan_after_fix_repo_run$i.log"; then
        TSAN_CLEAN=0
    fi
done
gate S2 "tsan_dual_thread_repo_driver_x2_zero_race" "clean=$TSAN_CLEAN" "clean=1" "$TSAN_CLEAN"

log "== [segment 2] 修复后 ThreadSanitizer：360k 全记账驱动 =="
D2="$RUNS/seg2_tsan_stress"; rm -rf "$D2"; mkdir -p "$D2"
timeout 420 "${TSAN_WRAP[@]}" "$BIN/stress360_tsan" "$STRESS_N" "$D2" > "$RPT/tsan_after_fix_stress360.log" 2>&1
RC=$?
WARN=$(grep -c 'WARNING: ThreadSanitizer' "$RPT/tsan_after_fix_stress360.log" || true)
cat "$RPT/tsan_after_fix_stress360.log" | grep -E 'STRESS360|SUMMARY|WARNING' | head -8 || true
$PYV --dir "$D2" --expect "$STRESS_N" > "$RPT/seg2_tsan_verify.json" 2>&1 || true
TV=$(grep -o '"VERDICT": "[A-Z]*"' "$RPT/seg2_tsan_verify.json" | head -1 | awk '{print $2}' | tr -d '",')
gate S2b "tsan_stress360_accounting_zero_race_and_counts" "rc=$RC warnings=$WARN verify=$TV" "rc=0 warnings=0 VERDICT=PASS" \
    "$([ "$RC" = 0 ] && [ "$WARN" = 0 ] && [ "$TV" = PASS ] && echo 1 || echo 0)"

if [ -x "$BIN/test_queue2_clang_tsan" ]; then
    log "== [segment 2 复核] clang-18 ThreadSanitizer =="
    timeout 240 setarch x86_64 -R env TSAN_OPTIONS="halt_on_error=0" "$BIN/test_queue2_clang_tsan" \
        > "$RPT/tsan_after_fix_clang.log" 2>&1
    CRC=$?
    CWARN=$(grep -c 'WARNING: ThreadSanitizer' "$RPT/tsan_after_fix_clang.log" || true)
    grep -E 'queue2: PASS|SUMMARY|WARNING' "$RPT/tsan_after_fix_clang.log" | head -6 || true
    gate S2c "clang_tsan_crosscheck" "rc=$CRC warnings=$CWARN" "rc=0 warnings=0" \
        "$([ "$CRC" = 0 ] && [ "$CWARN" = 0 ] && echo 1 || echo 0)"
fi

# ------------------------------------------------- 仓库 Makefile 三模式集成佐证
log "== [integration] 仓库 Makefile plain / tsan 构建并运行 queue2 =="
make -C "$ROOT" build/plain/test_queue2 > "$RPT/repo_make_plain_build.log" 2>&1
timeout 120 "$ROOT/build/plain/test_queue2" > "$RPT/repo_make_plain_run.log" 2>&1
cat "$RPT/repo_make_plain_run.log"
make -C "$ROOT" MODE=tsan build/tsan/test_queue2 > "$RPT/repo_make_tsan_build.log" 2>&1
timeout 240 setarch x86_64 -R env TSAN_OPTIONS="halt_on_error=0" "$ROOT/build/tsan/test_queue2" \
    > "$RPT/repo_make_tsan_run.log" 2>&1
TWARN=$(grep -c 'WARNING: ThreadSanitizer' "$RPT/repo_make_tsan_run.log" || true)
grep -E 'queue2:' "$RPT/repo_make_tsan_run.log" | tail -2
echo "repo Makefile tsan warnings=$TWARN"

# ------------------------------------------------- 汇总
echo
echo "==================== gate_results.tsv ===================="
cat "$GATE_TSV"
echo "=========================================================="
if [ "$FAIL_COUNT" -eq 0 ]; then
    echo "RUN_ALL: ALL GATES PASS"
    exit 0
else
    echo "RUN_ALL: $FAIL_COUNT GATE(S) FAILED"
    exit 1
fi
