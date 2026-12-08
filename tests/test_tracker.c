#include <stdio.h>
#include <stdlib.h>
#include "tracker.h"

int main(void) {
    tracker_t t;
    tracker_init(&t);
    void *p = malloc(32);
    tracker_add(&t, p);
    free(p);
    tracker_release(&t, p);
    /* 连分配几次，尽量拿到同一块 */
    void *q = NULL;
    for (int i = 0; i < 8; i++) {
        void *r = malloc(32);
        if (r == p) { q = r; break; }
        if (!q) q = r;
    }
    printf("tracker: reused=%d\n", q == p);
    if (q) tracker_add(&t, q);
    printf("tracker: alive(p)=%d count=%d\n", tracker_alive(&t, p), tracker_count(&t));
    if (q) free(q);
    return 0;
}
