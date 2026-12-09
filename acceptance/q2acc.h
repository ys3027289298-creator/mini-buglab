/* 验收驱动共用的计时与 SQLite 记账辅助。 */
#ifndef Q2ACC_H
#define Q2ACC_H

#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <sqlite3.h>

static inline double q2_now_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* 消费记录落库：一张 records 表，单次大事务 + 预编译语句。 */
typedef struct {
    sqlite3 *db;
    sqlite3_stmt *ins;
    long rows;
} q2db_t;

static inline int q2db_open(q2db_t *d, const char *path) {
    if (sqlite3_open(path, &d->db) != SQLITE_OK) {
        fprintf(stderr, "q2db: open %s: %s\n", path, sqlite3_errmsg(d->db));
        return -1;
    }
    sqlite3_exec(d->db, "CREATE TABLE IF NOT EXISTS records ("
                         "seq INTEGER PRIMARY KEY, val INTEGER NOT NULL);",
                 NULL, NULL, NULL);
    sqlite3_exec(d->db, "BEGIN;", NULL, NULL, NULL);
    if (sqlite3_prepare_v2(d->db,
            "INSERT INTO records(seq,val) VALUES(?,?);", -1, &d->ins, NULL)
            != SQLITE_OK) {
        fprintf(stderr, "q2db: prepare: %s\n", sqlite3_errmsg(d->db));
        return -1;
    }
    d->rows = 0;
    return 0;
}

static inline int q2db_add(q2db_t *d, int seq, int val) {
    sqlite3_bind_int(d->ins, 1, seq);
    sqlite3_bind_int(d->ins, 2, val);
    int rc = sqlite3_step(d->ins);
    sqlite3_reset(d->ins);
    sqlite3_clear_bindings(d->ins);
    if (rc != SQLITE_DONE) return -1;
    d->rows++;
    return 0;
}

/* 提交并返回库里实际行数；失败返回 -1。 */
static inline long q2db_close(q2db_t *d) {
    sqlite3_finalize(d->ins);
    sqlite3_exec(d->db, "COMMIT;", NULL, NULL, NULL);
    long n = -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->db, "SELECT COUNT(*) FROM records;",
                           -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW)
            n = (long)sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(d->db);
    return n;
}

/* 写一侧末尾快照（压测结束时两侧各一份，供快照对账）。 */
static inline void q2_write_snapshot(const char *path, const char *role,
                                    long count, long last_seq) {
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); return; }
    fprintf(f, "role=%s\ncount=%ld\nlast_seq=%ld\n", role, count, last_seq);
    fclose(f);
}

#endif /* Q2ACC_H */
