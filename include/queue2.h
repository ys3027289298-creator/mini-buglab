#include <stdatomic.h>
#include <stddef.h>

/*
 * 无锁队列：单生产者单消费者（SPSC），环形缓冲，容量固定。
 *
 * 同步约定（C11 内存模型）：
 *   - head 只由生产者写、消费者读；tail 只由消费者写、生产者读。
 *   - 生产者写好槽位后以 release 发布 head，消费者以 acquire 读 head，
 *     二者构成 happens-before，保证消费者读到的是完整数据而非半成品。
 *   - 消费者取走槽位后以 release 发布 tail，生产者以 acquire 读 tail，
 *     保证槽位被读走之后才会被复用。
 *   - 槽位 data[] 的访问本身用 relaxed：顺序由 head/tail 的
 *     release/acquire 对保证，槽位访问不需要额外屏障。
 * 在 x86-64 上 acquire/release 映射为普通 mov，无 fence 开销；
 * 在弱内存序架构上才会生成屏障，属于为正确性付出的必要代价。
 */
#define QCAP 8

typedef struct {
    _Atomic int data[QCAP];
    _Atomic unsigned head; /* 下一个待写位置 */
    _Atomic unsigned tail; /* 下一个待读位置 */
} lq_t;

void lq_init(lq_t *q);
int  lq_push(lq_t *q, int v);
int  lq_pop(lq_t *q, int *out);
unsigned lq_size(const lq_t *q);
