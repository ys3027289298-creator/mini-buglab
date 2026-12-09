/*
 * 验收口径一（M1）：固定 360000 次的单生产单消费压测，双线程。
 *
 * 生产者把 0..N-1 全部推入（满则重试），每条成功推送写 producer.log；
 * 消费者逐条弹出，校验序号连续，写 consumer.log 并落 SQLite consumer.db；
 * 两侧结束各写快照。驱动末尾打印计数差；脚本另用 verify_counts.py
 * 从两侧日志行数、快照与数据库行数独立对账。
 *
 * 该驱动同样用于 ThreadSanitizer 段（-fsanitize=thread）。
 *
 * 用法: stress360 <N> <outdir>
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
    long N;
    const char *dir;
    long prod;
    long cons;
    long seq_errors;
    long db_rows;
} run_t;

static void *producer_main(void *arg) {
    run_t *r = (run_t *)arg;
    char path[1024];
    snprintf(path, sizeof path, "%s/producer.log", r->dir);
    FILE *log = fopen(path, "w");
    if (!log) { perror("producer.log"); return NULL; }

    for (long i = 0; i < r->N; i++) {
        while (!lq_push(&q, (int)i)) {
            /* 满：自旋等消费者取走；推送未成功不计生产数。 */
        }
        fprintf(log, "P %ld\n", i);
        r->prod++;
    }
    fclose(log);

    char snap[1024];
    snprintf(snap, sizeof snap, "%s/producer.snapshot", r->dir);
    q2_write_snapshot(snap, "producer", r->prod, r->N - 1);
    return NULL;
}

static void *consumer_main(void *arg) {
    run_t *r = (run_t *)arg;
    char lpath[1024], dbpath[1024], snap[1024];
    snprintf(lpath,  sizeof lpath,  "%s/consumer.log", r->dir);
    snprintf(dbpath, sizeof dbpath, "%s/consumer.db",  r->dir);
    snprintf(snap,   sizeof snap,  "%s/consumer.snapshot", r->dir);

    FILE *log = fopen(lpath, "w");
    if (!log) { perror("consumer.log"); return NULL; }
    q2db_t db;
    if (q2db_open(&db, dbpath) != 0) return NULL;

    long expect = 0;
    int v;
    while (r->cons < r->N) {
        if (lq_pop(&q, &v)) {
            if (v != (int)expect) r->seq_errors++;
            expect++;
            fprintf(log, "C %d\n", v);
            if (q2db_add(&db, v, v) != 0) {
                fprintf(stderr, "consumer db add failed\n");
                break;
            }
            r->cons++;
        }
    }
    fclose(log);
    r->db_rows = q2db_close(&db);
    q2_write_snapshot(snap, "consumer", r->cons, r->cons - 1);
    return NULL;
}

int main(int argc, char **argv) {
    run_t r;
    r.N = argc > 1 ? strtol(argv[1], NULL, 10) : 360000L;
    r.dir = argc > 2 ? argv[2] : "artifacts/runs/m1";
    r.prod = r.cons = r.seq_errors = r.db_rows = 0;
    if (r.N <= 0) return 2;

    lq_init(&q);
    double t0 = q2_now_s();
    pthread_t tp, tc;
    if (pthread_create(&tp, NULL, producer_main, &r) != 0 ||
        pthread_create(&tc, NULL, consumer_main, &r) != 0) {
        fprintf(stderr, "pthread_create failed\n");
        return 2;
    }
    pthread_join(tp, NULL);
    pthread_join(tc, NULL);
    double elapsed = q2_now_s() - t0;

    long diff = r.prod - r.cons;
    unsigned left = lq_size(&q);
    int ok = (r.prod == r.N && r.cons == r.N && r.db_rows == r.N &&
              diff == 0 && left == 0 && r.seq_errors == 0);
    printf("STRESS360 N=%ld prod=%ld cons=%ld diff=%ld size=%u "
           "seq_errors=%ld db_rows=%ld elapsed_s=%.4f result=%s\n",
           r.N, r.prod, r.cons, diff, left, r.seq_errors, r.db_rows,
           elapsed, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
