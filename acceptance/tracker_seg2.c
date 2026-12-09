/*
 * tracker 验收 · 段二：分配与释放交替压测
 *
 * 工单第三项：登记与销号交替十万次 <= 25 ms，数值从压测尾部读取。
 * 每轮严格按真实生命周期走：malloc(32) -> tracker_add -> tracker_release -> free，
 * 100000 次为一轮，共 7 轮；判定取最差一轮（与验收脚本口径一致）。
 * 程序最后一行是 STRESS_TAIL，任何 `tail -1` / 行解析都能直接拿到结论。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "tracker.h"

#define ITERS     100000
#define ROUNDS    7
#define LIMIT_MS  25.0

static long long ns_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* 纯表变体：同一地址热槽反复登记/销号，隔离 tracker 自身开销（不含 malloc）。 */
static void tracker_only_baseline(void) {
    tracker_t t;
    tracker_init(&t);
    void *p = (void *)0x5eed;
    long long t0 = ns_now();
    for (int i = 0; i < ITERS; i++) {
        if (!tracker_add(&t, p)) { printf("tracker-only add fail\n"); return; }
        tracker_release(&t, p);
    }
    long long dt = ns_now() - t0;
    printf("BASELINE tracker_only iterations=%d elapsed_ms=%.4f per_pair_ns=%.2f end_count=%d\n",
           ITERS, dt / 1e6, (double)dt / ITERS, tracker_count(&t));
}

int main(void) {
    printf("===== tracker 验收 · 段二：分配/释放 + 登记/销号交替 %d 次/轮 x %d 轮（上限 %.0f ms） =====\n",
           ITERS, ROUNDS, LIMIT_MS);
    tracker_only_baseline();

    double worst_ms = 0.0, sum_ms = 0.0;
    int bad_end_count = 0, add_fail = 0;

    for (int r = 0; r < ROUNDS; r++) {
        tracker_t t;
        tracker_init(&t);
        long long t0 = ns_now();
        for (int i = 0; i < ITERS; i++) {
            void *p = malloc(32);
            if (!p) { printf("round=%d malloc 失败\n", r); return 2; }
            if (!tracker_add(&t, p)) { add_fail++; break; }
            tracker_release(&t, p);
            free(p);
        }
        long long dt = ns_now() - t0;
        double ms = (double)dt / 1e6;
        int c = tracker_count(&t);
        if (c != 0) bad_end_count++;
        if (ms > worst_ms) worst_ms = ms;
        sum_ms += ms;
        printf("round=%d iterations=%d elapsed_ms=%.4f per_iter_ns=%.2f end_count=%d\n",
               r + 1, ITERS, ms, (double)dt / ITERS, c);
        if (add_fail) break;
    }

    double avg_ms = sum_ms / ROUNDS;
    double worst_per_ns = worst_ms * 1e6 / ITERS;
    int verdict = (worst_ms <= LIMIT_MS) && (bad_end_count == 0) && (add_fail == 0);

    printf("STRESS_TAIL workload=alloc_release_alternating iterations=%d rounds=%d "
           "worst_ms=%.4f avg_ms=%.4f worst_per_iter_ns=%.2f limit_ms=%.1f "
           "bad_end_count_rounds=%d add_fail=%d verdict=%s\n",
           ITERS, ROUNDS, worst_ms, avg_ms, worst_per_ns, LIMIT_MS,
           bad_end_count, add_fail, verdict ? "PASS" : "FAIL");
    return verdict ? 0 : 1;
}
