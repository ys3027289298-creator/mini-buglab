#include <stdatomic.h>
#include <stddef.h>

/*
 * 无锁队列：单生产者单消费者（SPSC），环形缓冲，容量固定。
 *
 * 同步约定（C11 内存模型）——原实现的缺陷是 head/tail/data 全部是
 * 普通访问，push 里“写槽位 -> 写 head”、pop 里“读 head -> 读槽位
 * -> 写 tail”之间既没有原子性也没有顺序保证，两个线程交错时消费者
 * 可能读到生产者正在写的槽位，元素在交错中丢失（ThreadSanitizer
 * 定位在 src/queue2.c 的 push 写 data/head 与 pop 读 head/data）。
 *
 * 修复后的发布协议：
 *   - head 只由生产者写、消费者读；tail 只由消费者写、生产者读。
 *   - 生产者先以 relaxed 写好槽位数据，再以 release 发布 head；
 *     消费者以 acquire 读 head，与该 release 构成 happens-before，
 *     因而读到的槽位数据一定完整。
 *   - 消费者取走槽位后以 release 发布 tail；生产者以 acquire 读 tail，
 *     保证槽位被真正取走后才会被复用（满/空判断不会用旧值覆盖）。
 *   - 槽位 data[] 的访问本身用 relaxed：其顺序已由 head/tail 的
 *     release/acquire 对担保，不需要额外屏障。
 *
 * 在 x86-64 上 acquire/release 分别映射为普通 load/store（TSO），
 * 热路径不产生 LOCK 前缀或 mfence；弱内存序架构上才生成屏障。
 */
#define QCAP 8

typedef struct {
    _Atomic int data[QCAP]; /* 环形槽位，顺序由 head/tail 同步 */
    _Atomic unsigned head;  /* 下一个待写位置（生产者拥有） */
    _Atomic unsigned tail;  /* 下一个待读位置（消费者拥有） */
} lq_t;

void lq_init(lq_t *q);
int  lq_push(lq_t *q, int v);   /* 满返回 0 */
int  lq_pop(lq_t *q, int *out); /* 空返回 0 */
unsigned lq_size(const lq_t *q);
