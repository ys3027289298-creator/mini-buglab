/*
 * 验收口径三（M3，队列本体吞吐）：双线程纯队列定时压测，不做日志/DB，
 * 单独量队列结构自身的一秒吞吐（“从压测计时里算”）。
 * 用法: bench_raw <seconds>
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "queue2.h"
#include "q2acc.h"

static lq_t q;
static _Atomic int prod_done;
static _Atomic long prod_n, cons_n;
static volatile long sink; /* 防止编译器把弹出值整个优化掉 */

static void *producer(void *arg) {
    double secs = *(double *)arg;
    long n = 0;
    int seq = 0;
    double deadline = q2_now_s() + secs;
    while (q2_now_s() < deadline) {
        if (lq_push(&q, seq)) { seq++; n++; }
    }
    atomic_store_explicit(&prod_n, n, memory_order_relaxed);
    atomic_store_explicit(&prod_done, 1, memory_order_release);
    return NULL;
}

static void *consumer(void *arg) {
    (void)arg;
    long n = 0;
    long acc = 0;
    int v;
    for (;;) {
        while (lq_pop(&q, &v)) { acc += v; n++; }
        if (atomic_load_explicit(&prod_done, memory_order_acquire)) {
            while (lq_pop(&q, &v)) { acc += v; n++; }
            break;
        }
    }
    sink = acc;
    atomic_store_explicit(&cons_n, n, memory_order_relaxed);
    return NULL;
}

int main(int argc, char **argv) {
    double secs = argc > 1 ? atof(argv[1]) : 1.0;
    atomic_init(&prod_done, 0);
    atomic_init(&prod_n, 0);
    atomic_init(&cons_n, 0);
    lq_init(&q);

    pthread_t tp, tc;
    double t0 = q2_now_s();
    pthread_create(&tp, NULL, producer, &secs);
    pthread_create(&tc, NULL, consumer, NULL);
    pthread_join(tp, NULL);
    pthread_join(tc, NULL);
    double wall = q2_now_s() - t0;

    long p = atomic_load(&prod_n);
    long c = atomic_load(&cons_n);
    long diff = p - c;
    printf("BENCH_RAW seconds=%.2f prod=%ld cons=%ld diff=%ld size=%u "
           "wall_s=%.4f items_per_s=%.0f ops_per_s=(p+c)/wall=%.0f sink=%ld\n",
           secs, p, c, diff, lq_size(&q), wall,
           (double)p / secs, (double)(p + c) / wall, sink);
    return (diff == 0 && lq_size(&q) == 0) ? 0 : 1;
}
