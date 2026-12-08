/*
 * queue2 压测驱动
 *   用法: bench_queue2 <single|dual> <iterations|seconds> <producer_log> <consumer_log>
 *
 * single: 单线程同一线程内 push+pop，iterations 次，打印总耗时(ms)，
 *         用于"十万次不超过 8ms"闸门，与双线程结果分开记。
 * dual:   双线程定时跑 seconds 秒，结束后打印两侧计数与计数差绝对值，
 *         计数来源是两侧日志（模拟：队列在服务端内存，消费记录落库）。
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "queue2.h"

static lq_t q;
static atomic_long nprod, ncons;
static atomic_int stop;          /* 定时停止标志 */
static atomic_int prod_done;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* ---------- 单线程：同线程 push 后立即 pop，无竞争，纯结构开销 ---------- */
static int run_single(long iters, const char *plog, const char *clog) {
    lq_init(&q);
    long pushed = 0, popped = 0;
    double t0 = now_sec();
    for (long i = 0; i < iters; i++) {
        while (!lq_push(&q, (int)i)) { lq_pop(&q, &(int){0}); popped++; }
        pushed++;
        int v;
        if (lq_pop(&q, &v)) popped++;
    }
    int v;
    while (lq_pop(&q, &v)) popped++;          /* 收尾排空 */
    double t1 = now_sec();

    FILE *fp = fopen(plog, "w");
    fprintf(fp, "produced=%ld\n", pushed);
    fclose(fp);
    FILE *fc = fopen(clog, "w");
    fprintf(fc, "consumed=%ld\n", popped);
    fclose(fc);

    double ms = (t1 - t0) * 1000.0;
    long diff = pushed - popped;
    if (diff < 0) diff = -diff;
    printf("single: iters=%ld elapsed_ms=%.4f ops/s=%.0f diff_abs=%ld\n",
           iters, ms, (pushed + popped) / (t1 - t0), diff);
    return diff == 0 ? 0 : 1;
}

/* ---------- 双线程：定时压测 ---------- */
static void *prod_thread(void *arg) {
    FILE *log = fopen((const char *)arg, "w");
    long n = 0;
    long i = 0;
    while (!atomic_load_explicit(&stop, memory_order_relaxed)) {
        if (lq_push(&q, (int)(i++))) { n++; }
    }
    fprintf(log, "produced=%ld\n", n);
    fclose(log);
    atomic_store(&nprod, n);
    atomic_store_explicit(&prod_done, 1, memory_order_release);
    return NULL;
}

static void *cons_thread(void *arg) {
    FILE *log = fopen((const char *)arg, "w");
    long n = 0;
    int v;
    for (;;) {
        while (lq_pop(&q, &v)) n++;
        if (atomic_load_explicit(&prod_done, memory_order_acquire)) {
            while (lq_pop(&q, &v)) n++;      /* 排空残余 */
            break;
        }
    }
    fprintf(log, "consumed=%ld\n", n);
    fclose(log);
    atomic_store(&ncons, n);
    return NULL;
}

static int run_dual(double seconds, const char *plog, const char *clog) {
    lq_init(&q);
    atomic_init(&nprod, 0);
    atomic_init(&ncons, 0);
    atomic_init(&stop, 0);
    atomic_init(&prod_done, 0);

    pthread_t tp, tc;
    double t0 = now_sec();
    pthread_create(&tp, NULL, prod_thread, (void *)plog);
    pthread_create(&tc, NULL, cons_thread, (void *)clog);

    struct timespec ts = {
        .tv_sec = (time_t)seconds,
        .tv_nsec = (long)((seconds - (time_t)seconds) * 1e9),
    };
    nanosleep(&ts, NULL);
    atomic_store_explicit(&stop, 1, memory_order_relaxed);

    pthread_join(tp, NULL);
    pthread_join(tc, NULL);
    double t1 = now_sec();

    long p = atomic_load(&nprod);
    long c = atomic_load(&ncons);
    long diff = p - c;
    if (diff < 0) diff = -diff;
    double elapsed = t1 - t0;
    printf("dual: elapsed_s=%.4f prod=%ld cons=%ld size=%u "
           "throughput_ops/s=%.0f diff_abs=%ld\n",
           elapsed, p, c, lq_size(&q),
           (double)(p + c) / elapsed, diff);
    return diff == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr,
                "usage: %s <single|dual> <iters_or_seconds> "
                "<producer_log> <consumer_log>\n", argv[0]);
        return 2;
    }
    if (argv[1][0] == 's')
        return run_single(atol(argv[2]), argv[3], argv[4]);
    return run_dual(atof(argv[2]), argv[3], argv[4]);
}
