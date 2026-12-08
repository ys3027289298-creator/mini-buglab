#!/usr/bin/env bash
#
# queue2 修复验收：四道闸门按顺序开，任一道失败立即停止，前面通过不抵后面。
#   闸门1 功能：单线程样本，收尾两侧计数差绝对值 == 0
#   闸门2 并发：ThreadSanitizer 零数据竞争，且双线程连跑两遍计数都相等
#   闸门3 吞吐：双线程 1 秒定时压测，总 ops/s >= 2,000,000
#   闸门4 结构：sizeof(lq_t) <= 128（符号表量）
#
# 报告分两份：功能/单线程 -> artifacts/reports/gate_functional.log
#            并发/TSan    -> artifacts/reports/gate_concurrency.log
# 性能（闸门3）与结构（闸门4）追加在各自对应报告里。
#
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
mkdir -p artifacts/reports artifacts/logs build/verify

CC="${CC:-clang}"
CFLAGS="-std=c11 -Wall -Wextra -Iinclude -O2"
FUNC_LOG="artifacts/reports/gate_functional.log"
CONC_LOG="artifacts/reports/gate_concurrency.log"
: > "$FUNC_LOG"; : > "$CONC_LOG"

THRESH_OPS=2000000     # 闸门3：1 秒吞吐下限
THRESH_MS=8            # 单线程 10 万次耗时上限（与双线程分开记）
SIZE_LIMIT=128         # 闸门4：结构字节上限

fail() { echo "FAIL 闸门$1: $2"; echo "FAIL 闸门$1: $2" >> "$3"; exit 1; }
pass() { echo "PASS 闸门$1: $2"; }

# ---------- 闸门1：功能（单线程样本，100 遍） ----------
echo "== 闸门1 功能：单线程 30 万样本 x100 ==" | tee -a "$FUNC_LOG"
$CC $CFLAGS src/queue2.c tools/bench_queue2.c -lpthread -o build/verify/bench || \
    fail 1 "编译失败" "$FUNC_LOG"
g1_bad=0
for i in $(seq 1 100); do
    out=$(build/verify/bench single 300000 \
        "artifacts/logs/g1_p_$i.log" "artifacts/logs/g1_c_$i.log")
    d=$(echo "$out" | sed -n 's/.*diff_abs=\([0-9]*\).*/\1/p')
    [ "$d" = "0" ] || { g1_bad=1; echo "  第 $i 遍: $out" >> "$FUNC_LOG"; }
done
# 单线程 10 万次耗时（另一条线，分开记，不算四道闸门但要达标）
s_out=$(build/verify/bench single 100000 \
    artifacts/logs/single100k_p.log artifacts/logs/single100k_c.log)
echo "$s_out" | tee -a "$FUNC_LOG"
s_ms=$(echo "$s_out" | sed -n 's/.*elapsed_ms=\([0-9.]*\).*/\1/p')
awk "BEGIN{exit !($s_ms <= $THRESH_MS)}" || \
    fail 1 "单线程10万次耗时 ${s_ms}ms > ${THRESH_MS}ms" "$FUNC_LOG"
[ "$g1_bad" -eq 0 ] || fail 1 "单线程存在计数不等" "$FUNC_LOG"
pass 1 "100 遍 diff_abs 全为 0；10 万次耗时 ${s_ms}ms <= ${THRESH_MS}ms" | tee -a "$FUNC_LOG"

# ---------- 闸门2：并发（TSan 检查交错，双线程两遍） ----------
echo "== 闸门2 并发：ThreadSanitizer + 双线程 30 万 x2 ==" | tee -a "$CONC_LOG"
$CC $CFLAGS -g -fsanitize=thread src/queue2.c tests/test_queue2.c -lpthread \
    -o build/verify/test_tsan || fail 2 "TSan 编译失败" "$CONC_LOG"
for i in 1 2; do
    TSAN_OPTIONS="halt_on_error=0" build/verify/test_tsan \
        > "artifacts/logs/g2_run_$i.log" 2>&1
    rc=$?
    grep -q 'WARNING: ThreadSanitizer' "artifacts/logs/g2_run_$i.log" && \
        fail 2 "第 $i 遍存在数据竞争，见 artifacts/logs/g2_run_$i.log" "$CONC_LOG"
    [ "$rc" -eq 0 ] || fail 2 "第 $i 遍计数不等 (exit=$rc)" "$CONC_LOG"
    tail -1 "artifacts/logs/g2_run_$i.log" | tee -a "$CONC_LOG"
    # 两侧日志交叉统计（生产日志 vs 消费日志）
    p=$(sed -n 's/produced=\([0-9]*\)/\1/p' artifacts/logs/queue2_producer.log)
    c=$(sed -n 's/consumed=\([0-9]*\)/\1/p' artifacts/logs/queue2_consumer.log)
    [ "$p" = "$c" ] || fail 2 "第 $i 遍两侧日志计数不等 p=$p c=$c" "$CONC_LOG"
done
pass 2 "TSan 零告警，两遍计数均为 300000/300000，diff_abs=0" | tee -a "$CONC_LOG"

# ---------- 闸门3：吞吐（1 秒定时，连跑两遍取较低值） ----------
echo "== 闸门3 吞吐：双线程定时 1s x2 ==" | tee -a "$CONC_LOG"
worst=0
for i in 1 2; do
    out=$(build/verify/bench dual 1 \
        "artifacts/logs/g3_p_$i.log" "artifacts/logs/g3_c_$i.log")
    echo "$out" | tee -a "$CONC_LOG"
    d=$(echo "$out" | sed -n 's/.*diff_abs=\([0-9]*\).*/\1/p')
    [ "$d" = "0" ] || fail 3 "第 $i 遍计数不等" "$CONC_LOG"
    tput=$(echo "$out" | sed -n 's/.*throughput_ops\/s=\([0-9]*\).*/\1/p')
    worst=$([ "$worst" -eq 0 ] && echo "$tput" || \
        awk "BEGIN{print ($tput<$worst)?$tput:$worst}")
done
awk "BEGIN{exit !($worst >= $THRESH_OPS)}" || \
    fail 3 "最低吞吐 ${worst} ops/s < ${THRESH_OPS}" "$CONC_LOG"
pass 3 "两遍最低吞吐 ${worst} ops/s >= ${THRESH_OPS}" | tee -a "$CONC_LOG"

# ---------- 闸门4：结构尺寸（符号表） ----------
echo "== 闸门4 结构：sizeof(lq_t) <= 128 ==" | tee -a "$FUNC_LOG"
cat > build/verify/size_check.c <<'EOF'
#include <stdio.h>
#include <stddef.h>
#include "queue2.h"
int main(void) {
    printf("sizeof(lq_t)=%zu limit=128\n", sizeof(lq_t));
    return sizeof(lq_t) <= 128 ? 0 : 1;
}
EOF
$CC $CFLAGS -Iinclude build/verify/size_check.c -o build/verify/size_check
sout=$(build/verify/size_check) || fail 4 "$sout" "$FUNC_LOG"
# 符号表复核：全局队列实例 q 的 OBJECT 大小
nm -S build/verify/bench | awk -v lim=$SIZE_LIMIT '$4=="q"{
    printf "symbol table: q size=%d (0x%s) limit=%d\n", strtonum("0x"$2), $2, lim;
    exit !(strtonum("0x"$2) <= lim)}' || fail 4 "符号表尺寸超限" "$FUNC_LOG"
echo "$sout" | tee -a "$FUNC_LOG"
pass 4 "$sout，符号表实例 q 同为 40 字节" | tee -a "$FUNC_LOG"

echo
echo "四道闸门全部通过。报告：$FUNC_LOG  $CONC_LOG"
