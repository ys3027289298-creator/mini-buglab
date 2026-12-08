#!/usr/bin/env bash
# refcnt 修复后的验收脚本，产出四份相互独立的实测记录：
#   1) record_1_concurrency.txt  并发检查工具（ASan/UBSan + TSan）双线程
#   2) record_2_dual_timing.txt  双线程各 10 万次取放计时（限 60ms，权衡上限 90ms）
#   3) record_3_single_timing.txt 单线程 100 万次取放计时（限 40ms）
#   4) record_4_size.txt         计数宽度，符号表测量（限 8 字节）
# 任一项判负只看自己那份记录，不互相补偿。
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/artifacts/acceptance"
mkdir -p "$OUT"
ARCH="$(uname -m)"
SAN_RUNS=30
TIME_RUNS=10

build_modes() {
    make -C "$ROOT" clean >/dev/null
    make -C "$ROOT" MODE=plain build/plain/test_refcnt >/dev/null
    make -C "$ROOT" MODE=asan  build/asan/test_refcnt  >/dev/null
    make -C "$ROOT" MODE=tsan  build/tsan/test_refcnt  >/dev/null
    mkdir -p "$ROOT/build/accept"
    local cc="${CC:-gcc}"
    $cc -std=c11 -Wall -Wextra -I"$ROOT/include" -O2 -c "$ROOT/src/refcnt.c" \
        -o "$ROOT/build/accept/refcnt.o"
    $cc -std=c11 -Wall -Wextra -I"$ROOT/include" -O2 \
        "$ROOT/acceptance/bench_dual.c"   "$ROOT/build/accept/refcnt.o" -lpthread \
        -o "$ROOT/build/accept/bench_dual"
    $cc -std=c11 -Wall -Wextra -I"$ROOT/include" -O2 \
        "$ROOT/acceptance/bench_single.c" "$ROOT/build/accept/refcnt.o" -lpthread \
        -o "$ROOT/build/accept/bench_single"
    $cc -std=c11 -Wall -Wextra -I"$ROOT/include" -O2 -g \
        "$ROOT/acceptance/size_probe.c"   "$ROOT/build/accept/refcnt.o" \
        -o "$ROOT/build/accept/size_probe"
}

# 在输出头部写环境信息
env_header() {
    echo "# generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# host: $(uname -srm)"
    echo "# compiler: $(${CC:-gcc} --version | head -1)"
}

# ---------- 记录 1：并发检查工具 ----------
record_concurrency() {
    local f="$OUT/record_1_concurrency.txt" tmp="$OUT/.r1.tmp"
    {
        env_header
        echo "# workload: 2 threads x 100000 get/put, $SAN_RUNS runs per tool"
        echo
        echo "## ASan + UBSan (make MODE=asan)"
        local fails=0 i code out
        for i in $(seq 1 "$SAN_RUNS"); do
            out=$("$ROOT/build/asan/test_refcnt" 2>&1); code=$?
            if [ "$code" -ne 0 ] || echo "$out" | grep -qiE \
                "ERROR: AddressSanitizer|double-free|heap-use-after-free|runtime error"; then
                fails=$((fails + 1)); echo "run $i: FAIL exit=$code"; echo "$out" | head -6
            fi
        done
        echo "asan_runs=$SAN_RUNS asan_failures=$fails"
        echo "double_free_reports=$fails"
        echo
        echo "## TSan (make MODE=tsan)"
        echo "# note: WSL2 kernel $(uname -r) trips TSan's mmap layout check;"
        echo "#       'setarch $ARCH -R' disables ASLR for the traced process (env workaround, no code change)"
        fails=0
        for i in $(seq 1 "$SAN_RUNS"); do
            out=$(setarch "$ARCH" -R "$ROOT/build/tsan/test_refcnt" 2>&1); code=$?
            if [ "$code" -ne 0 ] || echo "$out" | grep -qiE \
                "WARNING: ThreadSanitizer|data race|double-free"; then
                fails=$((fails + 1)); echo "run $i: FAIL exit=$code"; echo "$out" | head -6
            fi
        done
        echo "tsan_runs=$SAN_RUNS tsan_failures=$fails"
        echo "data_race_reports=$fails"
        echo
    } > "$tmp"
    # 判定：两份 failures 都必须为 0（数值从已落盘的临时文件解析，避免读写竞态）
    local a t
    a=$(sed -n 's/^asan_runs=[0-9]* asan_failures=//p' "$tmp")
    t=$(sed -n 's/^tsan_runs=[0-9]* tsan_failures=//p' "$tmp")
    if [ "$a" = "0" ] && [ "$t" = "0" ]; then
        echo "VERDICT: PASS (zero double-free, zero data race)" >> "$tmp"
    else
        echo "VERDICT: FAIL (asan_failures=$a tsan_failures=$t)" >> "$tmp"
    fi
    mv "$tmp" "$f"
    cat "$f"
}

# ---------- 计时类记录（2、3）----------
record_timing() {
    local bin="$1" limit="$2" title="$3" f="$4" tmp="$OUT/.rt.tmp"
    {
        env_header
        echo "# workload: $title"
        echo "# limit: ${limit} ms (wall clock, CLOCK_MONOTONIC, $TIME_RUNS rounds, verdict on worst round)"
        echo
        for i in $(seq 1 "$TIME_RUNS"); do
            "$bin"
        done
    } > "$tmp"
    # 从已落盘文件统计最差/均值
    local vals avg worst
    vals=$(grep -oE 'elapsed_ms=[0-9.]+' "$tmp" | cut -d= -f2)
    worst=$(echo "$vals" | sort -n | tail -1)
    avg=$(echo "$vals" | awk '{s+=$1; n++} END {printf "%.3f", s/n}')
    {
        echo "worst_ms=$worst avg_ms=$avg limit_ms=$limit"
        awk -v w="$worst" -v l="$limit" 'BEGIN { exit !(w <= l) }' \
            && echo "VERDICT: PASS (worst ${worst}ms <= ${limit}ms)" \
            || echo "VERDICT: FAIL (worst ${worst}ms > ${limit}ms)"
    } >> "$tmp"
    mv "$tmp" "$f"
    cat "$f"
}

# ---------- 记录 4：符号表量宽度 ----------
record_size() {
    local f="$OUT/record_4_size.txt"
    {
        env_header
        echo "# limit: rc field <= 8 bytes, measured from symbol table / DWARF"
        echo
        echo "## nm -S (object symbol size)"
        nm -S "$ROOT/build/accept/size_probe" | grep rc_size_probe
        echo
        echo "## readelf -s"
        readelf -s "$ROOT/build/accept/size_probe" | grep rc_size_probe
        echo
        echo "## readelf -wi (DWARF: rc member -> atomic_type wrapper -> base int)"
        local dwarf atype btype
        dwarf=$(readelf -wi "$ROOT/build/accept/size_probe")
        # rc 成员的 DW_AT_type 指向原子包装 DIE，形如 <0x5b>
        atype=$(echo "$dwarf" | awk '
            /DW_AT_name[[:space:]]*: rc$/ {f=1; next}
            f && /DW_AT_type/ {
                line=$0
                sub(/^.*</, "", line); sub(/>.*/, "", line)
                sub(/^0x/, "", line)
                print line; exit }')
        # 原子包装 DIE 内的 DW_AT_type 指向基础类型 DIE
        btype=$(echo "$dwarf" | awk -v a="$atype" '
            index($0, "<"a">:") {p=1; next}
            p && /DW_AT_type/ {
                line=$0
                sub(/^.*</, "", line); sub(/>.*/, "", line)
                sub(/^0x/, "", line)
                print line; exit }')
        echo "rc member -> atomic DIE <$atype> -> base DIE <$btype>"
        echo "$dwarf" | awk -v b="$btype" '
            index($0, "<"b">:") {p=1}
            p && /DW_AT_byte_size|DW_AT_name/ {print}
            p && /DW_AT_name/ {exit}'
        echo
        "$ROOT/build/accept/size_probe"
        local sz
        sz=$("$ROOT/build/accept/size_probe" | sed -n 's/.*sizeof_rc=\([0-9]*\).*/\1/p')
        echo "rc_bytes=$sz limit_bytes=8"
        [ "$sz" -le 8 ] && echo "VERDICT: PASS (${sz} <= 8)" || echo "VERDICT: FAIL"
    } | tee "$f"
}

build_modes
record_concurrency
record_timing "$ROOT/build/accept/bench_dual"   60 \
    "2 threads x 100000 get/put each (tradeoff ceiling 90ms)" \
    "$OUT/record_2_dual_timing.txt"
record_timing "$ROOT/build/accept/bench_single" 40 \
    "single thread x 1000000 get/put" \
    "$OUT/record_3_single_timing.txt"
record_size

echo
echo "===== SUMMARY ====="
grep -H VERDICT "$OUT"/record_*.txt
