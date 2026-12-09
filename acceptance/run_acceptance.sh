#!/usr/bin/env bash
# tracker 四项验收总控：四项各算各的，任一项判负只影响自己那条记录。
#
#   项1 销号后旧地址查不到（段一，含确定性同址复用/随机长序列/真实 malloc）
#   项2 存活数计数准确 + 同序列两遍相等（段一）
#   项3 登记销号交替 10 万次 <= 25ms（段二，读 STRESS_TAIL 尾部，-O2 与 -O0 各跑）
#   项4 tracker_t 表结构 <= 2048 字节（nm -S / readelf 符号表 + sizeof 探针）
#
# 产物：artifacts/tracker/ 下的原始日志、VERDICTS.txt、acceptance_ledger.json
# 用法：bash acceptance/run_acceptance.sh
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/artifacts/tracker"
BD="$ROOT/build/accept-tracker"
ARCH="$(uname -m)"
CC="${CC:-gcc}"
mkdir -p "$OUT" "$BD"

echo "== 构建验收二进制（$CC） =="
# 计时/功能版：-O2（压测主口径）与 -O0（对齐 Makefile 默认 -g 无优化）
$CC -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" -O2 -c "$ROOT/src/tracker.c" -o "$BD/tracker_o2.o"
$CC -std=c11 -Wall -Wextra -I"$ROOT/include" -O0 -g -c "$ROOT/src/tracker.c" -o "$BD/tracker_o0.o"
$CC -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" -O2 \
    "$ROOT/acceptance/tracker_seg1.c" "$BD/tracker_o2.o" -o "$BD/seg1"
$CC -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" -O2 \
    "$ROOT/acceptance/tracker_seg2.c" "$BD/tracker_o2.o" -o "$BD/seg2_o2"
$CC -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" -O0 -g \
    "$ROOT/acceptance/tracker_seg2.c" "$BD/tracker_o0.o" -o "$BD/seg2_o0"
$CC -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" -O2 -g \
    "$ROOT/acceptance/size_probe.c" "$BD/tracker_o2.o" -o "$BD/size_probe"
# 段一驱动自身的 ASan+UBSan 版（真实 malloc 回收路径要过泄漏/越界检查）
$CC -std=c11 -Wall -Wextra -I"$ROOT/include" -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$ROOT/acceptance/tracker_seg1.c" "$ROOT/src/tracker.c" \
    -o "$BD/seg1_asan"

{
  echo "# generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "# host: $(uname -srm)"
  echo "# compiler: $($CC --version | head -1)"
  echo "# cpu: $(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2 | sed 's/^ //')"
  echo "# nproc: $(nproc)"
} > "$OUT/env.txt"
cat "$OUT/env.txt"

echo "== 段一：存活数统计 / 旧地址核对 / 两遍一致性 / 登记时延 =="
"$BD/seg1" 2>&1 | tee "$OUT/segment1_alive.log"
SEG1_CODE=${PIPESTATUS[0]}
"$BD/seg1_asan" 2>&1 | tee "$OUT/segment1_asan.log"
SEG1_ASAN_CODE=${PIPESTATUS[0]}
grep -qiE 'ERROR: AddressSanitizer|runtime error:|LeakSanitizer' "$OUT/segment1_asan.log" && SEG1_ASAN_CODE=1

echo "== 段二（-O2）：十万次交替压测，读尾部 =="
"$BD/seg2_o2" 2>&1 | tee "$OUT/segment2_stress_o2.log"
SEG2_O2_CODE=${PIPESTATUS[0]}

echo "== 段二（-O0，对齐 Makefile 默认无优化） =="
"$BD/seg2_o0" 2>&1 | tee "$OUT/segment2_stress_o0.log"
SEG2_O0_CODE=${PIPESTATUS[0]}

echo "== 项4：符号表量表结构尺寸 =="
{
  echo "## sizeof 探针输出"
  "$BD/size_probe"; echo "probe_exit=$?"
  echo
  echo "## nm -S size_probe（g_tracker_size_probe 的 st_size 即表结构字节数）"
  nm -S "$BD/size_probe" | grep -E 'g_tracker_size_probe|tracker' || true
  echo
  echo "## readelf -s"
  readelf -s "$BD/size_probe" | grep -E 'g_tracker_size_probe' || true
  echo
  echo "## size tracker.o（模块目标文件总 footprint 参考）"
  size "$BD/tracker_o2.o" || true
} 2>&1 | tee "$OUT/item4_size_symbol.log"

SZ=$(sed -n 's/^sizeof_tracker_t=\([0-9]*\)$/\1/p' "$OUT/item4_size_symbol.log" | head -1)
NM_HEX=$(nm -S "$BD/size_probe" | awk '/g_tracker_size_probe/{print $2}' | head -1)
NM_SZ=0
if [ -n "$NM_HEX" ]; then NM_SZ=$((16#$NM_HEX)); fi
SIZE_PASS=0; [ -n "$SZ" ] && [ "$SZ" -le 2048 ] && [ "$NM_SZ" -le 2048 ] && SIZE_PASS=1

echo "== 仓库自带 tests/test_tracker.c：三种检查模式 =="
MODE_CODES=""
for MODE in plain asan tsan; do
  echo "--- make MODE=$MODE build + run ---"
  make -C "$ROOT" MODE="$MODE" build/"$MODE"/test_tracker >"$OUT/make_${MODE}_build.log" 2>&1
  BUILD_CODE=$?
  if [ "$MODE" = tsan ]; then
    # WSL2 内核 6.18 下 TSan 的 mmap 布局检查会 FATAL；setarch -R 关闭 ASLR 是环境变通
    setarch "$ARCH" -R "$ROOT/build/$MODE/test_tracker" >"$OUT/make_${MODE}.log" 2>&1
  else
    "$ROOT/build/$MODE/test_tracker" >"$OUT/make_${MODE}.log" 2>&1
  fi
  RUN_CODE=$?
  MODE_CODES="$MODE_CODES $MODE(build=$BUILD_CODE,run=$RUN_CODE)"
  echo "MODE=$MODE build=$BUILD_CODE run=$RUN_CODE (log: artifacts/tracker/make_${MODE}.log)"
  tail -4 "$OUT/make_${MODE}.log"
done

# ---------- 变异验证：当前回归测试必须能抓住基线种子实现 ----------
# 从基线提交 4dd898f 取出“只清 alive、保留 ptr”的种子 tracker.c，
# 与当前 tests/test_tracker.c 一起编译运行：预期测试判负（exit!=0），
# 证明回归用例确实覆盖了本缺陷，而不是“怎么测都过”。
BASE_SHA="${BASE_SHA:-4dd898f61592f56f3a2d2ecb3bfc028eac6af591}"
MUTATION_CAUGHT=0
if git -C "$ROOT" cat-file -e "$BASE_SHA:src/tracker.c" 2>/dev/null; then
  git -C "$ROOT" show "$BASE_SHA:src/tracker.c" > "$BD/tracker_seeded.c"
  $CC -std=c11 -Wall -Wextra -I"$ROOT/include" -O2 \
      "$ROOT/tests/test_tracker.c" "$BD/tracker_seeded.c" -lpthread \
      -o "$BD/mutant_test_seeded" 2>"$OUT/mutation_seeded_build.log"
  "$BD/mutant_test_seeded" > "$OUT/mutation_seeded_test.log" 2>&1
  MUT_CODE=$?
  if [ "$MUT_CODE" -ne 0 ] && grep -q '非清空序列同表重放' "$OUT/mutation_seeded_test.log"; then
    MUTATION_CAUGHT=1
  fi
  echo "== 变异验证：种子实现上回归测试 exit=$MUT_CODE，缺陷被捕获=$MUTATION_CAUGHT =="
  grep -E '非清空|tracker-test' "$OUT/mutation_seeded_test.log" | head -5
else
  echo "== 变异验证跳过：当前目录无基线提交 $BASE_SHA ==" | tee "$OUT/mutation_seeded_test.log"
fi

# ---------- 汇总四项独立裁决 ----------
seg1_verdict=$(grep -oE 'SEG1_TAIL verdict=[A-Z]+' "$OUT/segment1_alive.log" | tail -1 | cut -d= -f2)
seg2_o2_verdict=$(grep -oE 'STRESS_TAIL .*verdict=[A-Z]+' "$OUT/segment2_stress_o2.log" | tail -1 | grep -oE 'verdict=[A-Z]+' | cut -d= -f2)
seg2_o0_verdict=$(grep -oE 'STRESS_TAIL .*verdict=[A-Z]+' "$OUT/segment2_stress_o0.log" | tail -1 | grep -oE 'verdict=[A-Z]+' | cut -d= -f2)
worst_o2=$(grep -oE 'STRESS_TAIL .*worst_ms=[0-9.]+' "$OUT/segment2_stress_o2.log" | tail -1 | grep -oE 'worst_ms=[0-9.]+' | cut -d= -f2)
worst_o0=$(grep -oE 'STRESS_TAIL .*worst_ms=[0-9.]+' "$OUT/segment2_stress_o0.log" | tail -1 | grep -oE 'worst_ms=[0-9.]+' | cut -d= -f2)
add_p99=$(grep -oE 'ADD_LATENCY pattern=worst_scan64 .*p99_ns=[0-9]+' "$OUT/segment1_alive.log" | tail -1 | grep -oE 'p99_ns=[0-9]+' | cut -d= -f2)

ITEM1=FAIL; [ "$seg1_verdict" = PASS ] && [ "$SEG1_CODE" -eq 0 ] && ITEM1=PASS
ITEM2=PASS; grep -q 'count_twopass=PASS' "$OUT/segment1_alive.log" || ITEM2=FAIL
ITEM3=FAIL; [ "$seg2_o2_verdict" = PASS ] && [ "$seg2_o0_verdict" = PASS ] && ITEM3=PASS
ITEM4=FAIL; [ "$SIZE_PASS" -eq 1 ] && ITEM4=PASS
ASAN_SEG1=PASS; [ "$SEG1_ASAN_CODE" -eq 0 ] || ASAN_SEG1=FAIL

{
  echo "# tracker 四项验收裁决（生成于 $(date -u +%Y-%m-%dT%H:%M:%SZ)）"
  echo
  echo "| 项 | 内容 | 关键实测 | 裁决 |"
  echo "|----|------|----------|------|"
  echo "| 1 | 销号后旧地址查不到（段一） | seg1 exit=$SEG1_CODE asan=$ASAN_SEG1 | **$ITEM1** |"
  echo "| 2 | 存活数计数准确 + 两遍相等（段一） | SEG1_ITEMS count_twopass=$(grep -oE 'count_twopass=[A-Z]+' "$OUT/segment1_alive.log" | cut -d= -f2) | **$ITEM2** |"
  echo "| 3 | 10万次交替 <=25ms（段二尾部） | -O2 worst=${worst_o2}ms; -O0 worst=${worst_o0}ms | **$ITEM3** |"
  echo "| 4 | 表结构 <=2048B（符号表） | sizeof=$SZ nm_st_size=$NM_SZ | **$ITEM4** |"
  echo
  echo "附加：最坏扫描路径 add p99=${add_p99}ns（基准 200ns / 权衡 250ns）"
  echo "仓库测试三模式退出码:$MODE_CODES"
  echo "回归有效性：当前测试链接基线种子实现时被捕获=$MUTATION_CAUGHT（种子版复现 c1=1 c2=2）"
} > "$OUT/VERDICTS.txt"
cat "$OUT/VERDICTS.txt"

cat > "$OUT/acceptance_ledger.json" <<JSON
{
  "task": "tracker pointer tracking table",
  "generated_utc": "$(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "limits": {"stale_lookup": "must be 0 after release", "add_ns_cap": 200, "add_ns_tradeoff": 250, "stress_100k_ms": 25, "table_bytes": 2048},
  "items": {
    "item1_stale_lookup": {"verdict": "$ITEM1", "seg1_exit": $SEG1_CODE, "seg1_asan_exit": $SEG1_ASAN_CODE},
    "item2_count_twopass": {"verdict": "$ITEM2"},
    "item3_stress_100k": {"verdict": "$ITEM3", "o2_worst_ms": $worst_o2, "o0_worst_ms": $worst_o0, "o2_tail_verdict": "$seg2_o2_verdict", "o0_tail_verdict": "$seg2_o0_verdict"},
    "item4_table_size": {"verdict": "$ITEM4", "sizeof_tracker_t": $SZ, "nm_symbol_size": $NM_SZ, "limit_bytes": 2048}
  },
  "add_latency_worst_scan_p99_ns": $add_p99,
  "make_modes": "$MODE_CODES",
  "mutation_seeded_caught": $MUTATION_CAUGHT
}
JSON

echo
echo "===== SUMMARY ====="
grep -E '^\| [1-4] \|' "$OUT/VERDICTS.txt"
echo "记录目录: $OUT"
