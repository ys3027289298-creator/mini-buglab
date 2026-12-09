/*
 * 验收第一段：单线程功能检查。
 *
 * 同一个线程驱动队列（无并发交错），把 N 个序号推入并全部取出，
 * 逐值校验 FIFO/序号连续；生产侧逐行写 producer.log，消费侧逐行写
 * consumer.log 并把每条记录落 SQLite（consumer.db），末尾各写快照。
 * 计数事后由 verify_counts.py 从两侧日志 + 数据库独立统计。
 *
 * 用法: func_single <N> <outdir>
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include "queue2.h"
#include "q2acc.h"

int main(int argc, char **argv) {
    long N = argc > 1 ? strtol(argv[1], NULL, 10) : 360000L;
    const char *dir = argc > 2 ? argv[2] : "artifacts/runs/seg1_single";
    if (N <= 0) { fprintf(stderr, "bad N\n"); return 2; }

    char ppath[1024], cpath[1024], dbpath[1024], psnap[1024], csnap[1024];
    snprintf(ppath,  sizeof ppath,  "%s/producer.log", dir);
    snprintf(cpath,  sizeof cpath,  "%s/consumer.log", dir);
    snprintf(dbpath, sizeof dbpath, "%s/consumer.db",  dir);
    snprintf(psnap,  sizeof psnap,  "%s/producer.snapshot", dir);
    snprintf(csnap,  sizeof csnap,  "%s/consumer.snapshot", dir);

    FILE *plog = fopen(ppath, "w");
    FILE *clog = fopen(cpath, "w");
    if (!plog || !clog) { perror("open logs"); return 2; }
    q2db_t db;
    if (q2db_open(&db, dbpath) != 0) return 2;

    lq_t q;
    lq_init(&q);

    long pushed = 0, consumed = 0, seq_errors = 0;
    long expect = 0; /* 下一个应被弹出的序号 */
    double t0 = q2_now_s();

    /* 消费一条已弹出的记录：校验、写消费日志、落库。 */
    #define RECORD(v) do {                                                  \
        int _v = (v);                                                       \
        if (_v != (int)expect) seq_errors++;                               \
        expect++;                                                           \
        fprintf(clog, "C %d\n", _v);                                       \
        if (q2db_add(&db, _v, _v) != 0) { fprintf(stderr, "db add fail\n"); return 2; } \
        consumed++;                                                         \
    } while (0)

    for (long i = 0; i < N; i++) {
        /* 满了就先在同一线程里排空一条（顺带覆盖环形回绕路径）。 */
        while (!lq_push(&q, (int)i)) {
            int v;
            if (lq_pop(&q, &v)) RECORD(v);
        }
        fprintf(plog, "P %ld\n", i);
        pushed++;
        /* 每 64 次推送排空一次，让队列在容量 8 的环上反复回绕。 */
        if ((i & 63) == 63) {
            int v;
            while (lq_pop(&q, &v)) RECORD(v);
        }
    }
    int v;
    while (lq_pop(&q, &v)) RECORD(v); /* 收尾排空 */

    double elapsed = q2_now_s() - t0;
    #undef RECORD

    fclose(plog);
    fclose(clog);
    long db_rows = q2db_close(&db);
    q2_write_snapshot(psnap, "producer", pushed, N - 1);
    q2_write_snapshot(csnap, "consumer", consumed, consumed - 1);

    long diff = pushed - consumed;
    int ok = (pushed == N && consumed == N && db_rows == N &&
              diff == 0 && seq_errors == 0);
    printf("FUNC_SINGLE N=%ld prod_log=%ld cons_log=%ld db_rows=%ld "
           "seq_errors=%ld diff=%ld elapsed_ms=%.4f result=%s\n",
           N, pushed, consumed, db_rows, seq_errors, diff,
           elapsed * 1e3, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
