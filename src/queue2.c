#include "queue2.h"

/* 初始化只在任何线程启动之前进行，relaxed 存储即可。 */
void lq_init(lq_t *q) {
    atomic_store_explicit(&q->head, 0u, memory_order_relaxed);
    atomic_store_explicit(&q->tail, 0u, memory_order_relaxed);
}

unsigned lq_size(const lq_t *q) {
    /* 诊断用：两侧索引都以 acquire 读，拿到的是已发布的快照。 */
    unsigned h = atomic_load_explicit(&q->head, memory_order_acquire);
    unsigned t = atomic_load_explicit(&q->tail, memory_order_acquire);
    return h - t;
}

int lq_push(lq_t *q, int v) {
    /* head 是本线程拥有的索引，relaxed 读即可。 */
    unsigned h = atomic_load_explicit(&q->head, memory_order_relaxed);
    /* tail 由消费者发布，acquire 读：看到的 tail 对应已被取走的槽位。 */
    unsigned t = atomic_load_explicit(&q->tail, memory_order_acquire);
    if (h - t >= QCAP) return 0; /* 队列满：调用方重试，绝不覆盖未消费槽位 */

    /* 先写槽位数据（relaxed），随后用 release 发布 head。 */
    atomic_store_explicit(&q->data[h % QCAP], v, memory_order_relaxed);
    atomic_store_explicit(&q->head, h + 1u, memory_order_release);
    return 1;
}

int lq_pop(lq_t *q, int *out) {
    /* tail 是本线程拥有的索引，relaxed 读即可。 */
    unsigned t = atomic_load_explicit(&q->tail, memory_order_relaxed);
    /* head 由生产者 release 发布，acquire 读：非空时槽位数据已完整。 */
    unsigned h = atomic_load_explicit(&q->head, memory_order_acquire);
    if (h == t) return 0; /* 队列空：调用方重试 */

    *out = atomic_load_explicit(&q->data[t % QCAP], memory_order_relaxed);
    /* release 发布 tail：告知生产者该槽位已取走、可以复用。 */
    atomic_store_explicit(&q->tail, t + 1u, memory_order_release);
    return 1;
}
