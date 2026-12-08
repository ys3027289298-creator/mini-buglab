#include "ringq.h"

void rq_init(rq_t *q) {
    q->head = q->tail = 0;
}

int rq_push(rq_t *q, int v) {
    unsigned h = q->head;
    unsigned next = (h + 1) % RCAP;
    if (next == q->tail) return 0;
    q->buf[h] = v;
    q->head = next;
    return 1;
}

int rq_pop(rq_t *q, int *out) {
    if (q->head == q->tail) return 0;
    *out = q->buf[q->tail];
    q->tail = (q->tail + 1) % RCAP;
    return 1;
}
