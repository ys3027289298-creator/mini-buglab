#include <stddef.h>

/* 无锁队列：单生产单消费，用序号标记槽位状态。 */
#define QCAP 8

typedef struct {
    int data[QCAP];
    unsigned head;
    unsigned tail;
} lq_t;

void lq_init(lq_t *q);
int  lq_push(lq_t *q, int v);
int  lq_pop(lq_t *q, int *out);
unsigned lq_size(const lq_t *q);
