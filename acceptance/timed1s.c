/*
 * 验收口径二/三（M2 快照对账 + M3 计时吞吐）：双线程定时跑 seconds 秒。
 *
 * 生产者跑到截止时刻即停，逐行写 producer.log 与末尾快照；
 * 消费者在生产者结束后把队列残余排空，逐条写 consumer.log 并落
 * SQLite consumer.db，写 consumer.snapshot。结束时两侧快照、日志
 * 行数、数据库行数必须全部相等（差为 0）。
 *
 * 计时同时给出：
 *   items_per_s_window —— 生产窗口内每秒传递的元素数（保守口径）；
 *   ops_per_s_wall     —— (push+pop) 调用数 / 含收尾的墙钟时间
 *                         （与历史闸门一致的“次/秒”口径）。
 * 用法: timed1s <seconds> <outdir>
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "queue2.h"
#include "q2acc.h"

static lq_t q;

typedef struct {
    double seconds;
    const char *dir;
    _Atomic long prod;
    _Atomic long cons;
    _Atomic long seq_errors;
    _Atomic int stop;        /* 主线程到点置 1 */
    _Atomic int prod_done;   /* 生产者结束后置 1 */
    double prod_window_s;
    long db_rows;
} timed_t;

static void *producer_main(void *arg) {
    timed_t *t = (timed_t *)arg;
    char path[1024], snap[1024];
    snprintf(path, sizeof path, "%s/producer.log", t->dir);
    snprintf(snap, sizeof snap, "%s/producer.snapshot", t->dir);
    FILE *log = fopen(path, "w");
    if (!log) { perror("producer.log"); return NULL; }

    long n = 0;
    int seq = 0;
    double t0 = q2_now_s();
    double deadline = t0 + t->seconds;
    while (q2_now_s() < deadline) {
        if (lq_push(&q, seq)) {
            fprintf(log, "P %d\n", seq);
            seq++;
            n++;
        }
        /* 满/空返回 0 时立即重试，自旋等待对侧线程。 */
    }
    double t1 = q2_now_s();
    t->prod_window_s = t1 - t0;
    fclose(log);
    q2_write_snapshot(snap, "producer", n, seq - 1);
    atomic_store_explicit(&t->prod, n, memory_order_relaxed);
    atomic_store_explicit(&t->prod_done, 1, memory_order_release);
    return NULL;
}

static void *consumer_main(void *arg) {
    timed_t *t = (timed_t *)arg;
    char lpath[1024], dbpath[1024], snap[1024];
    snprintf(lpath,  sizeof lpath,  "%s/consumer.log", t->dir);
    snprintf(dbpath, sizeof dbpath, "%s/consumer.db",  t->dir);
    snprintf(snap,   sizeof snap,  "%s/consumer.snapshot", t->dir);
    FILE *log = fopen(lpath, "w");
    if (!log) { perror("consumer.log"); return NULL; }
    q2db_t db;
    if (q2db_open(&db, dbpath) != 0) return NULL;

    long n = 0, seq_err = 0;
    long expect = 0;
    int v;
    for (;;) {
        while (lq_pop(&q, &v)) {
            if (v != (int)expect) seq_err++;
            expect++;
            fprintf(log, "C %d\n", v);
            if (q2db_add(&db, v, v) != 0) { fprintf(stderr, "db add fail\n"); break; }
            n++;
        }
        if (atomic_load_explicit(&t->prod_done, memory_order_acquire)) {
            while (lq_pop(&q, &v)) { /* 生产者已停，排空残余 */
                if (v != (int)expect) seq_err++;
                expect++;
                fprintf(log, "C %d\n", v);
                if (q2db_add(&db, v, v) != 0) { fprintf(stderr, "db add fail\n"); break; }
                n++;
            }
            break;
        }
    }
    fclose(log);
    t->db_rows = q2db_close(&db);
    q2_write_snapshot(snap, "consumer", n, n - 1);
    atomic_store_explicit(&t->cons, n, memory_order_relaxed);
    atomic_store_explicit(&t->seq_errors, seq_err, memory_order_relaxed);
    return NULL;
}

int main(int argc, char **argv) {
    timed_t t;
    t.seconds = argc > 1 ? atof(argv[1]) : 1.0;
    t.dir = argc > 2 ? argv[2] : "artifacts/runs/m2";
    atomic_init(&t.prod, 0);
    atomic_init(&t.cons, 0);
    atomic_init(&t.seq_errors, 0);
    atomic_init(&t.stop, 0);
    atomic_init(&t.prod_done, 0);
    t.prod_window_s = 0.0;
    t.db_rows = -1;
    if (t.seconds <= 0) return 2;

    lq_init(&q);
    pthread_t tp, tc;
    double wall0 = q2_now_s();
    if (pthread_create(&tp, NULL, producer_main, &t) != 0 ||
        pthread_create(&tc, NULL, consumer_main, &t) != 0) {
        fprintf(stderr, "pthread_create failed\n");
        return 2;
    }
    pthread_join(tp, NULL);
    pthread_join(tc, NULL);
    double wall = q2_now_s() - wall0;

    long p = atomic_load(&t.prod);
    long c = atomic_load(&t.cons);
    long se = atomic_load(&t.seq_errors);
    long diff = p - c;
    unsigned left = lq_size(&q);
    double items_rate = p / t.prod_window_s;
    double ops_rate = (double)(p + c) / wall;
    int ok = (diff == 0 && left == 0 && se == 0 && t.db_rows == c);
    printf("TIMED1S seconds=%.3f prod=%ld cons=%ld diff=%ld size=%u "
           "seq_errors=%ld db_rows=%ld prod_window_s=%.4f wall_s=%.4f "
           "items_per_s_window=%.0f ops_per_s_wall=%.0f result=%s\n",
           t.seconds, p, c, diff, left, se, t.db_rows,
           t.prod_window_s, wall, items_rate, ops_rate, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
