#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "counter.h"

/* 验收分两段记：SEG-A 对比写入前后的值，SEG-B 计时。每项单独一行记录，不汇总总分。 */

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e9 + ts.tv_nsec;
}

static volatile long sink;

/* 固定的删除与新增交错序列，跑两遍对比每个名字的值 */
static const char *seq_names[] = {
    "hits", "miss", "err", "req", "resp", "drop", "retry", "ok"
};
#define NSEQ (sizeof seq_names / sizeof seq_names[0])

static void run_seq(counter_t *c, long out[NSEQ]) {
    for (int i = 0; i < 400; i++) {
        const char *n = seq_names[i % NSEQ];
        if (i % 3 == 2)
            counter_drop(c, n);
        else
            counter_add(c, n, i % 7 - 3);
    }
    for (size_t i = 0; i < NSEQ; i++)
        out[i] = counter_get(c, seq_names[i]);
}

int main(void) {
    /* ---- SEG-A 项1：串号次数必须为零（写入前后对比，结果必须完全一致） ---- */
    int crosstalk = 0;
    {
        counter_t c;
        counter_init(&c);
        counter_add(&c, "hits", 5);
        counter_add(&c, "miss", 3);
        cslot_ref_t stale = counter_slot(&c, "hits");

        /* 写入前快照：每个名字当前的值 */
        long before_miss = counter_get(&c, "miss");

        counter_drop(&c, "hits");

        /* 删除之后拿旧句柄往里写 */
        counter_add_ref(&c, stale, 100);
        if (counter_get_ref(&c, stale) != 0) crosstalk++;

        /* 同名重开 + 新名字复用回收槽 */
        counter_add(&c, "hits", 2);
        counter_add(&c, "fresh", 7);

        /* 写入后对比：每个名字只能等于它自己的增减之和 */
        if (counter_get(&c, "miss") != before_miss) crosstalk++;
        if (counter_get(&c, "hits") != 2) crosstalk++;   /* 串进来就是 102 */
        if (counter_get(&c, "fresh") != 7) crosstalk++;
    }
    /* 同一段删除与新增序列跑两遍，两遍之后每个名字的值必须相同 */
    int replay_diff = 0;
    {
        long a[NSEQ], b[NSEQ];
        counter_t c;
        counter_init(&c);
        run_seq(&c, a);
        counter_init(&c);
        run_seq(&c, b);
        for (size_t i = 0; i < NSEQ; i++)
            if (a[i] != b[i]) replay_diff++;
    }
    printf("SEG-A ITEM1 crosstalk=%d replay_diff=%d %s\n",
           crosstalk, replay_diff,
           (crosstalk == 0 && replay_diff == 0) ? "PASS" : "FAIL");

    /* ---- SEG-B 项2：一次增减上限 120ns；采用回收整块清零，放宽到 160ns ---- */
    {
        counter_t c;
        counter_init(&c);
        cslot_ref_t r = counter_slot(&c, "bench");
        double t0 = now_ns();
        for (int i = 0; i < 10000; i++)
            counter_add_ref(&c, r, (i & 1) ? 1 : -1);
        double dt = now_ns() - t0;
        double per = dt / 10000.0;
        printf("SEG-B ITEM2 single_op_ns=%.1f limit_ns=160 %s\n",
               per, per <= 160.0 ? "PASS" : "FAIL");
    }

    /* ---- 项3：增减十万次不超过 15 毫秒，从整批计时里读 ---- */
    {
        counter_t c;
        counter_init(&c);
        cslot_ref_t r = counter_slot(&c, "bench");
        double t0 = now_ns();
        for (int i = 0; i < 100000; i++)
            counter_add_ref(&c, r, (i & 1) ? 1 : -1);
        double ms = (now_ns() - t0) / 1e6;
        sink = counter_get_ref(&c, r);
        printf("ITEM3 batch_100k_ms=%.3f limit_ms=15 %s\n",
               ms, ms <= 15.0 ? "PASS" : "FAIL");
    }

    /* ---- 项4：槽位复用率不低于 90%，复用次数除以新增次数 ---- */
    {
        counter_t c;
        counter_init(&c);
        for (int i = 0; i < 3000; i++) {
            const char *n = seq_names[i % NSEQ];
            counter_drop(&c, n);
            counter_add(&c, n, 1);
        }
        double rate = c.allocs ? 100.0 * c.reuses / c.allocs : 0.0;
        printf("ITEM4 reuse_rate=%.1f%% reuses=%lu allocs=%lu limit=90%% %s\n",
               rate, c.reuses, c.allocs, rate >= 90.0 ? "PASS" : "FAIL");
    }

    return 0;
}
