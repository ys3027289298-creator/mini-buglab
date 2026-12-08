#include "queue2.h"

void lq_init(lq_t *q) {
    /* 初始化阶段没有其他线程，relaxed 即可 */
    atomic_store_explicit(&q->head, 0u, memory_order_relaxed);
    atomic_store_explicit(&q->tail, 0u, memory_order_relaxed);
}

unsigned lq_size(const lq_t *q) {
    unsigned h = atomic_load_explicit(&q->head, memory_order_acquire);
    unsigned t = atomic_load_explicit(&q->tail, memory_order_acquire);
    return h - t;
}

int lq_push(lq_t *q, int v) {
    unsigned h = atomic_load_explicit(&q->head, memory_order_relaxed);
    unsigned t = atomic_load_explicit(&q->tail, memory_order_acquire);
    if (h - t >= QCAP) return 0;                /* 队列满 */
    atomic_store_explicit(&q->data[h % QCAP], v, memory_order_relaxed);
    /* release：把槽位数据的写入随 head 一起发布给消费者 */
    atomic_store_explicit(&q->head, h + 1, memory_order_release);
    return 1;
}

int lq_pop(lq_t *q, int *out) {
    unsigned t = atomic_load_explicit(&q->tail, memory_order_relaxed);
    unsigned h = atomic_load_explicit(&q->head, memory_order_acquire);
    if (h == t) return 0;                       /* 队列空 */
    /* acquire 与 push 的 release 配对，此处一定能看到已发布的槽位数据 */
    *out = atomic_load_explicit(&q->data[t % QCAP], memory_order_relaxed);
    /* release：通知生产者该槽位已被取走、可以复用 */
    atomic_store_explicit(&q->tail, t + 1, memory_order_release);
    return 1;
}
