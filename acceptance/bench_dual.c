/* 验收压测：双线程各取放 100000 次。
 * 两侧（两个线程）各自统计 get/put 次数并各自输出一行日志，
 * 计数从两侧日志汇总；主程序只负责总耗时计时。 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "refcnt.h"

#define ITERS 100000

static obj_t *shared;

typedef struct {
    long tid;
    long gets;
    long puts;
} side_log_t;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1.0e6;
}

static void *worker(void *arg) {
    side_log_t *log = arg;
    for (int i = 0; i < ITERS; i++) {
        obj_get(shared);
        log->gets++;
        obj_put(shared);
        log->puts++;
    }
    /* 压测的计数从两侧日志统计 */
    printf("side%ld: gets=%ld puts=%ld\n", log->tid, log->gets, log->puts);
    return NULL;
}

int main(void) {
    shared = calloc(1, sizeof *shared);
    shared->rc = 1;
    shared->id = 7;

    side_log_t logs[2] = {{0, 0, 0}, {1, 0, 0}};
    pthread_t th[2];

    double t0 = now_ms();
    pthread_create(&th[0], NULL, worker, &logs[0]);
    pthread_create(&th[1], NULL, worker, &logs[1]);
    pthread_join(th[0], NULL);
    pthread_join(th[1], NULL);
    double t1 = now_ms();

    int final_rc = atomic_load(&shared->rc);
    long total_gets = logs[0].gets + logs[1].gets;
    long total_puts = logs[0].puts + logs[1].puts;
    printf("elapsed_ms=%.3f total_gets=%ld total_puts=%ld final_rc=%d\n",
           t1 - t0, total_gets, total_puts, final_rc);
    /* final_rc 必须回到初始值 1；对象未被释放（初始引用仍持有） */
    return (final_rc == 1 && total_gets == 2L * ITERS &&
            total_puts == 2L * ITERS) ? 0 : 2;
}
