/*
 * bufpool 耗时两项共用的同一个压测（同一个 CLOCK_MONOTONIC 计时器，分开统计）：
 *   第三项：池满状态下连续失败取用，逐次循环计时，样本排序后读分位数，
 *           严格上限 60 ns（允许的权衡上限 80 ns）。
 *   第四项：连续失败 1000 次作为一个计时区间，重复若干轮，
 *           总耗时严格上限 30 us（不可接受超过 40 us）。
 *
 * 用法：stress_timing [fine_n=20000] [burst_rounds=21]
 * 输出 key=value，供 run_acceptance.sh 聚合判定。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include "bufpool.h"

#define BURST_K 1000
#define LIMIT_I3_STRICT_NS 60
#define LIMIT_I3_TRADE_NS  80
#define LIMIT_I4_STRICT_NS 30000
#define LIMIT_I4_HARD_NS   40000

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* 最近秩分位数，q∈[0,1] */
static uint64_t quantile(const uint64_t *s, int n, double q) {
    int idx = (int)(q * (double)(n - 1) + 0.5);
    if (idx < 0) idx = 0;
    if (idx > n - 1) idx = n - 1;
    return s[idx];
}

int main(int argc, char **argv) {
    int fine_n = argc > 1 ? atoi(argv[1]) : 20000;
    int burst_rounds = argc > 2 ? atoi(argv[2]) : 21;
    if (fine_n < 100) fine_n = 100;
    if (burst_rounds < 3) burst_rounds = 3;

    pool_t p;
    pool_init(&p);
    for (int i = 0; i < NBLK; i++) {
        if (pool_alloc(&p) == NULL) {
            printf("STRESS_FATAL: 初始化第 %d 块失败\n", i + 1);
            return 2;
        }
    }

    /* 预热失败路径（分支预测 / 缓存 / 计时稳态） */
    for (int i = 0; i < 10000; i++)
        (void)pool_alloc(&p);

    printf("STRESS_BEGIN timer=CLOCK_MONOTONIC blk=%d nblk=%d fine_n=%d burst_k=%d burst_rounds=%d\n",
           BLK, NBLK, fine_n, BURST_K, burst_rounds);
    printf("LIMITS i3_strict_ns=%d i3_trade_ns=%d i4_strict_ns=%d i4_hard_ns=%d\n",
           LIMIT_I3_STRICT_NS, LIMIT_I3_TRADE_NS,
           LIMIT_I4_STRICT_NS, LIMIT_I4_HARD_NS);

    /* ---- 第三项：逐次失败取用的循环计时 + 分位数 ---- */
    uint64_t *d = (uint64_t *)malloc((size_t)fine_n * sizeof(uint64_t));
    if (!d) return 3;
    for (int i = 0; i < fine_n; i++) {
        uint64_t t0 = now_ns();
        (void)pool_alloc(&p); /* 池满，必然走 NULL 快路径 */
        uint64_t t1 = now_ns();
        d[i] = t1 - t0;
    }
    qsort(d, (size_t)fine_n, sizeof(uint64_t), cmp_u64);
    printf("I3_N=%d I3_MIN_NS=%llu I3_P50_NS=%llu I3_P90_NS=%llu I3_P95_NS=%llu "
           "I3_P99_NS=%llu I3_P999_NS=%llu I3_MAX_NS=%llu\n",
           fine_n,
           (unsigned long long)d[0],
           (unsigned long long)quantile(d, fine_n, 0.50),
           (unsigned long long)quantile(d, fine_n, 0.90),
           (unsigned long long)quantile(d, fine_n, 0.95),
           (unsigned long long)quantile(d, fine_n, 0.99),
           (unsigned long long)quantile(d, fine_n, 0.999),
           (unsigned long long)d[fine_n - 1]);
    free(d);

    /* ---- 第四项：每轮连续 1000 次失败，整段一个计时区间 ---- */
    uint64_t *t = (uint64_t *)malloc((size_t)burst_rounds * sizeof(uint64_t));
    if (!t) return 4;
    for (int r = 0; r < burst_rounds; r++) {
        uint64_t t0 = now_ns();
        for (int i = 0; i < BURST_K; i++)
            (void)pool_alloc(&p);
        uint64_t t1 = now_ns();
        t[r] = t1 - t0;
        printf("I4_TOTAL_NS=%d %llu\n", r, (unsigned long long)t[r]);
    }
    uint64_t *s = (uint64_t *)malloc((size_t)burst_rounds * sizeof(uint64_t));
    if (!s) return 5;
    memcpy(s, t, (size_t)burst_rounds * sizeof(uint64_t));
    qsort(s, (size_t)burst_rounds, sizeof(uint64_t), cmp_u64);
    printf("I4_BURST_K=%d I4_MIN_NS=%llu I4_MEDIAN_NS=%llu I4_P95_NS=%llu I4_MAX_NS=%llu\n",
           BURST_K,
           (unsigned long long)s[0],
           (unsigned long long)quantile(s, burst_rounds, 0.50),
           (unsigned long long)quantile(s, burst_rounds, 0.95),
           (unsigned long long)s[burst_rounds - 1]);
    free(s);
    free(t);

    printf("STRESS_END\n");
    return 0;
}
