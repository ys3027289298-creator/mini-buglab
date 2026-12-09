#include "queue2.h"

void lq_init(lq_t *q) {
    q->head = q->tail = 0;
}

unsigned lq_size(const lq_t *q) {
    return q->head - q->tail;
}

int lq_push(lq_t *q, int v) {
    /* 先读 head 判断满，再写、再加 head，中间没有屏障 */
    unsigned h = q->head;
    if (h - q->tail >= QCAP) return 0;
    q->data[h % QCAP] = v;
    q->head = h + 1;
    return 1;
}

int lq_pop(lq_t *q, int *out) {
    unsigned t = q->tail;
    if (q->head == t) return 0;
    *out = q->data[t % QCAP];
    q->tail = t + 1;
    return 1;
}
