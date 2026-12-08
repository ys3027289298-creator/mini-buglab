#include <stddef.h>

/* 单生产者单消费者环形队列，容量固定。 */
#define RCAP 16

typedef struct {
    int buf[RCAP];
    unsigned head;
    unsigned tail;
} rq_t;

void rq_init(rq_t *q);
int  rq_push(rq_t *q, int v);   /* 满返回 0 */
int  rq_pop(rq_t *q, int *out); /* 空返回 0 */
