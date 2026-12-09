#!/usr/bin/env bash
# 哈希表修复验收一键复现：
#   第一段 遍历统计键数（Python ctypes 走 htab_get 上层接口 + 桶链遍历）
#   第二段 检查工具(ASan+UBSan)跑同一批键连续扩容 8 次，逐轮比对键集合
#   指标3  单次查询分位延迟（300ns 线 / 8 连扩后 350ns 线）
#   指标4  符号表量 htab_t 尺寸（24KiB 线）
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
EVID="artifacts/evidence/after"
BUILD="build/accept"
mkdir -p "$EVID" "$BUILD"

CC="${CC:-gcc}"
STD="-std=c11 -Wall -Wextra -Iinclude"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1"

echo "########## build ##########"
$CC $STD -O2 -c src/hashtab.c -o "$BUILD/hashtab_o2.o"
$CC $STD -O2 -fPIC -shared src/hashtab.c -o "$BUILD/libhashtab.so"
$CC $STD -O2 scripts/grow_check.c src/hashtab.c -o "$BUILD/grow_check"
$CC $STD $SAN scripts/grow_check.c src/hashtab.c -o "$BUILD/grow_check_san"
$CC $STD -O2 scripts/bench_latency.c src/hashtab.c -o "$BUILD/bench_latency"
echo "build ok"

echo "########## Metric 4: symbol-table structure size ##########"
python3 -I scripts/size_metric.py 2>&1 | tee "$EVID/size.log"

echo "########## Stage 1: traversal key count ##########"
python3 -I scripts/hashtab_ffi.py 2>&1 | tee "$EVID/stage1.log"

echo "########## Stage 2a: 8 consecutive grows (plain -O2) ##########"
"$BUILD/grow_check" --keys 64 --rounds 8 \
    --json "$EVID/stage2.json" 2>&1 | tee "$EVID/stage2_plain.log"

echo "########## Stage 2b: 8 consecutive grows under ASan+UBSan checker ##########"
UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
ASAN_OPTIONS="detect_leaks=0:abort_on_error=0" \
    "$BUILD/grow_check_san" --keys 64 --rounds 8 \
    --json "$EVID/stage2_san.json" 2>&1 | tee "$EVID/stage2_san.log"

echo "########## Metric 3: per-get latency percentiles ##########"
"$BUILD/bench_latency" 2000000 "$EVID/latency.json" 2>&1 | tee "$EVID/latency.log"

echo "########## Repo canonical driver via Makefile (plain + asan) ##########"
make build/plain/test_hashtab >/dev/null
timeout 30 ./build/plain/test_hashtab 2>&1 | tee "$EVID/canonical_plain.log"
make MODE=asan build/asan/test_hashtab >/dev/null
UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1" \
ASAN_OPTIONS="detect_leaks=0" \
    timeout 60 ./build/asan/test_hashtab 2>&1 | tee "$EVID/canonical_asan.log"

echo "########## Aggregate four metric lines ##########"
python3 -I scripts/collect_metrics.py

echo "ALL ACCEPTANCE STAGES COMPLETE — see artifacts/metrics_summary.md"
