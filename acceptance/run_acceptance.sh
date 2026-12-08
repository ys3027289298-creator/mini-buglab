#!/usr/bin/env bash
# 两段验收分开构建、分开运行、分开落盘：
#   SEG-A 大规模退出码（默认三亿） -> artifacts/acceptance/seg_a_scale.log
#   SEG-B 中等规模计时（默认一千万） -> artifacts/acceptance/seg_b_timing.log
# 每项单独一行记录，不汇总总分。
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ACC="$ROOT/acceptance"
OUT="$ROOT/artifacts/acceptance"
BUILD="$ACC/build"
CC="${CC:-gcc}"
BASE_FLAGS="-D_POSIX_C_SOURCE=200809L -std=c11 -Wall -Wextra -I$ROOT/include"

BIG="${BIG:-300000000}"
MID="${MID:-10000000}"

mkdir -p "$OUT" "$BUILD"
rm -f "$OUT"/seg_a_scale.log "$OUT"/seg_b_timing.log

# build <输出名> [编译标志...]
build() {
  local bin="$1"; shift
  echo "[build] $bin $*"
  # shellcheck disable=SC2086
  "$CC" $BASE_FLAGS "$@" "$ROOT/tests/test_sorter.c" "$ROOT/src/sorter.c" -o "$BUILD/$bin"
  local rc=$?
  if [ $rc -ne 0 ]; then
    echo "BUILD FAILED: $bin (rc=$rc)" >&2
    return $rc
  fi
  return 0
}

# SEG-A：只看退出码，不加计时负担
build seg_a_scale -g -O2
rc_build=$?

echo "=== SEG-A 大规模（n=$BIG），只核对退出码 ===" | tee "$OUT/seg_a_scale.log"
if [ $rc_build -eq 0 ]; then
  "$BUILD/seg_a_scale" "$BIG" "$MID" a >> "$OUT/seg_a_scale.log" 2>&1
  rc=$?
  echo "SEG-A exit=$rc" | tee -a "$OUT/seg_a_scale.log"
else
  echo "SEG-A exit=BUILD_FAILED" | tee -a "$OUT/seg_a_scale.log"
fi

# SEG-B：中等规模计时，逐项单独一行
build seg_b_timing -g -O2
rc_build=$?

echo "=== SEG-B 中等规模计时（n=$MID），逐项单独记 ===" | tee "$OUT/seg_b_timing.log"
if [ $rc_build -eq 0 ]; then
  "$BUILD/seg_b_timing" "$BIG" "$MID" b >> "$OUT/seg_b_timing.log" 2>&1
  rc=$?
  echo "SEG-B exit=$rc" | tee -a "$OUT/seg_b_timing.log"
else
  echo "SEG-B exit=BUILD_FAILED" | tee -a "$OUT/seg_b_timing.log"
fi
