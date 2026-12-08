/* 验收压测：单线程取放 1000000 次，与双线程那组分开计时。 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "refcnt.h"

#define ITERS 1000000

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1.0e6;
}

int main(void) {
    obj_t *o = calloc(1, sizeof *o);
    o->rc = 1;
    o->id = 7;

    long gets = 0, puts = 0;
    double t0 = now_ms();
    for (int i = 0; i < ITERS; i++) {
        obj_get(o);
        gets++;
        obj_put(o);
        puts++;
    }
    double t1 = now_ms();

    int final_rc = atomic_load(&o->rc);
    printf("elapsed_ms=%.3f gets=%ld puts=%ld final_rc=%d\n",
           t1 - t0, gets, puts, final_rc);
    return (final_rc == 1 && gets == ITERS && puts == ITERS) ? 0 : 2;
}
