#!/usr/bin/env bash
#
# run_acceptance.sh —— 字符串池（strpool）四道门验收，产出四份相互独立的实测记录：
#   record_1_correctness.txt  门1 逐串核对长度/结尾符/内容 + 十遍槽快照一致（ASan+UBSan 构建）
#   record_2_store_150ns.txt 门2 一万次存入计时，单次上限 150 ns（-O2，51 组样本）
#   record_3_distinct_2ms.txt 门3 一万个不同串批量 <= 2 ms（-O2，31 个全新池样本）
#   record_4_pool_size.txt    门4 池符号 <= 1024 字节，nm -S / readelf 符号表测量
# 另出 record_0_make_modes.txt：仓库自带 Makefile 的 plain/asan/tsan 三种检查模式回归。
# 任一门判负只看自己那份记录，不互相补偿；脚本最终以四道门的总判定退出。
#
# 用法: bash acceptance/run_acceptance.sh
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/artifacts/acceptance"
RPT="$ROOT/artifacts/reports"
BUILD="$ROOT/build/accept"
CC="${CC:-gcc}"
ARCH="$(uname -m)"

mkdir -p "$OUT" "$RPT" "$BUILD"

env_header() {
    echo "# generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# host: $(uname -srm)"
    echo "# compiler: $($CC --version | head -1)"
    echo "# cpu: $(grep -m1 'Model name' /proc/cpuinfo | cut -d: -f2 | sed 's/^ //')"
    echo
}

SAN_PAT='ERROR: AddressSanitizer|runtime error:|UndefinedBehaviorSanitizer|ThreadSanitizer|LeakSanitizer|heap-buffer-overflow|stack-buffer-overflow|use-after-free'

# 跑一个门的二进制并生成记录：$1=记录名 $2=二进制 $3=参数 $4=门标题 $5=判定正则所在输出token
run_gate_record() {
    local rec="$1" bin="$2" args="$3" title="$4"
    local raw="$OUT/.${rec}.raw" tmp="$OUT/${rec}.tmp" rc=0
    env_header > "$tmp"
    echo "## $title" >> "$tmp"
    echo "# command: $bin $args" >> "$tmp"
    echo >> "$tmp"
    # shellcheck disable=SC2086
    "$bin" $args > "$raw" 2>&1
    rc=$?
    cat "$raw" >> "$tmp"
    echo >> "$tmp"
    local verdict="FAIL"
    if [ "$rc" -eq 0 ] && grep -q 'verdict=PASS' "$raw" && ! grep -qE "$SAN_PAT" "$raw"; then
        verdict="PASS"
    fi
    echo "exit_code=$rc" >> "$tmp"
    echo "VERDICT: $verdict" >> "$tmp"
    mv "$tmp" "$OUT/$rec"
    rm -f "$raw"
    cat "$OUT/$rec"
    return 0
}

echo "== 构建验收二进制（-O2 计时版 / ASan+UBSan 正确性版 / 符号尺寸探针） =="
set -e
$CC -std=c11 -Wall -Wextra -O2 -I"$ROOT/include" \
    "$ROOT/tests/strpool_accept.c" "$ROOT/src/strpool.c" \
    -o "$BUILD/strpool_accept_o2"
$CC -std=c11 -Wall -Wextra -O1 -g -fsanitize=address,undefined \
    -fno-omit-frame-pointer -I"$ROOT/include" \
    "$ROOT/tests/strpool_accept.c" "$ROOT/src/strpool.c" \
    -o "$BUILD/strpool_accept_asan"
$CC -std=c11 -Wall -Wextra -O2 -g -I"$ROOT/include" \
    "$ROOT/acceptance/size_probe.c" "$ROOT/src/strpool.c" \
    -o "$BUILD/size_probe"
set +e
echo "build ok"

# ---------- 门 1：逐串核对（ASan+UBSan） ----------
run_gate_record record_1_correctness.txt "$BUILD/strpool_accept_asan" "g1" \
    "门1 逐串核对长度/结尾符/内容 + 十遍槽快照一致（ASan+UBSan）"

# ---------- 门 2：一万次存入 <= 150 ns/次（-O2） ----------
run_gate_record record_2_store_150ns.txt "$BUILD/strpool_accept_o2" "g2" \
    "门2 一万次存入计时，单次上限 150 ns（51 组批次样本，取最优/中位）"

# ---------- 门 3：一万个不同串 <= 2 ms（-O2） ----------
run_gate_record record_3_distinct_2ms.txt "$BUILD/strpool_accept_o2" "g3" \
    "门3 一万个不同串批量 <= 2 ms（31 个全新池样本，中位数判线 + 逐串复核）"

# ---------- 门 4：池符号 <= 1 KiB，符号表测量 ----------
SIZE_REC="$OUT/record_4_pool_size.txt"
{
    env_header
    echo "## 门4 池本身 <= 1024 字节（符号表测量）"
    echo "# probe: acceptance/size_probe.c -> spool_t spool_pool_size_probe"
    echo
    echo "## nm -S（符号地址 / 尺寸(hex) / 类型 / 名字）"
    nm -S "$BUILD/size_probe" | grep -w 'spool_pool_size_probe' || true
    echo
    echo "## readelf -s（Size 为十进制字节）"
    readelf -s "$BUILD/size_probe" | grep 'spool_pool_size_probe' || true
    echo
    echo "## 运行期 sizeof 交叉核对"
    "$BUILD/size_probe"; echo "probe_exit=$?"
    echo
    NM_HEX="$(nm -S "$BUILD/size_probe" | awk '$4=="spool_pool_size_probe"{print $2; exit}')"
    RE_SIZE="$(readelf -s "$BUILD/size_probe" | awk '$8=="spool_pool_size_probe"{print $3; exit}')"
    RT_SIZE="$( "$BUILD/size_probe" | sed -n 's/.*sizeof_spool_t=\([0-9]*\).*/\1/p')"
    NM_DEC="$((16#${NM_HEX:-0}))"
    echo "nm_symbol_bytes=$NM_DEC readelf_symbol_bytes=${RE_SIZE:-?} runtime_sizeof=${RT_SIZE:-?} limit_bytes=1024"
    if [ "$NM_DEC" -le 1024 ] && [ -n "${RE_SIZE:-}" ] && [ "$RE_SIZE" -le 1024 ] \
       && [ -n "${RT_SIZE:-}" ] && [ "$RT_SIZE" -le 1024 ]; then
        echo "VERDICT: PASS (pool symbol ${NM_DEC} <= 1024)"
    else
        echo "VERDICT: FAIL (nm=$NM_DEC readelf=${RE_SIZE:-?} runtime=${RT_SIZE:-?})"
    fi
} > "$SIZE_REC" 2>&1
cat "$SIZE_REC"

# ---------- 附：仓库 Makefile 三种检查模式回归（只跑 strpool 驱动） ----------
MODES_REC="$OUT/record_0_make_modes.txt"
{
    env_header
    echo "## 仓库自带 Makefile 三种检查模式下的 test_strpool 回归"
    for MODE in plain asan tsan; do
        echo
        echo "==== make MODE=$MODE build/${MODE}/test_strpool ===="
        make -C "$ROOT" MODE="$MODE" "build/${MODE}/test_strpool" > "$OUT/.make_${MODE}.log" 2>&1
        make_rc=$?
        tail -2 "$OUT/.make_${MODE}.log"
        BIN="$ROOT/build/${MODE}/test_strpool"
        echo "---- run $BIN (make_rc=$make_rc) ----"
        RUNRAW="$OUT/.mode_${MODE}.raw"
        if [ "$MODE" = "tsan" ]; then
            setarch "$ARCH" -R "$BIN" > "$RUNRAW" 2>&1
        else
            "$BIN" > "$RUNRAW" 2>&1
        fi
        run_rc=$?
        cat "$RUNRAW"
        if grep -qE "$SAN_PAT" "$RUNRAW"; then san_hit=1; else san_hit=0; fi
        rm -f "$RUNRAW" "$OUT/.make_${MODE}.log"
        echo "mode_${MODE}_exit=$run_rc make_exit=$make_rc sanitizer_report=$san_hit"
        if [ "$make_rc" -eq 0 ] && [ "$run_rc" -eq 0 ] && [ "$san_hit" -eq 0 ]; then
            echo "mode_${MODE}_VERDICT=PASS"
        else
            echo "mode_${MODE}_VERDICT=FAIL"
        fi
    done
} > "$MODES_REC" 2>&1
cat "$MODES_REC"

# ---------- JSON 账本 + 分段报告 ----------
"$BUILD/strpool_accept_o2" ledger "$OUT/accept_ledger.json" > "$OUT/ledger_stdout.txt" 2> "$OUT/ledger_stderr.txt" || true
python3 -I "$ROOT/tools/report_gen.py" "$OUT/accept_ledger.json" "$RPT" || true

# ---------- 总览：四道门各自判定 ----------
echo
echo "===== SUMMARY（四道门独立记账） ====="
grep -H '^VERDICT:' "$OUT"/record_1_correctness.txt \
                      "$OUT"/record_2_store_150ns.txt \
                      "$OUT"/record_3_distinct_2ms.txt \
                      "$OUT"/record_4_pool_size.txt
grep -E 'mode_(plain|asan|tsan)_VERDICT' "$MODES_REC" || true

FAIL=0
for rec in record_1_correctness.txt record_2_store_150ns.txt record_3_distinct_2ms.txt record_4_pool_size.txt; do
    grep -q '^VERDICT: PASS' "$OUT/$rec" || FAIL=1
done
grep -q 'mode_plain_VERDICT=PASS' "$MODES_REC" || FAIL=1
grep -q 'mode_asan_VERDICT=PASS' "$MODES_REC"  || FAIL=1
grep -q 'mode_tsan_VERDICT=PASS' "$MODES_REC"  || FAIL=1

if [ "$FAIL" -eq 0 ]; then
    echo "ALL FOUR GATES PASS (plus make plain/asan/tsan regression)"
    exit 0
fi
echo "SOME GATE FAILED — see $OUT/record_*.txt"
exit 1
