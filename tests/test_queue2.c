#include <pthread.h>
#include <stdio.h>
#include "queue2.h"

/*
 * queue2 的双线程驱动（题目口径）：
 *   单生产者把 0..N-1 共 N=360000 个序号推入 SPSC 队列（满则重试），
 *   单消费者逐个弹出并校验第 k 个弹出值必须等于 k（FIFO 且无丢失/重复）。
 *   结束时打印两侧计数与差值；任何计数不等或序号错乱都以非零码退出。
 * 更完整的“两侧日志 + 数据库快照”验收在 acceptance/ 下。
 */
#define Q2_STRESS_N 360000

static lq_t q;
static long nprod;     /* 仅生产者写 */
static long ncons;     /* 仅消费者写 */
static long seq_errors;

static void *producer(void *arg) {
    (void)arg;
    for (int i = 0; i < Q2_STRESS_N; i++) {
        while (!lq_push(&q, i)) {
            /* 队列满：自旋等待消费者取走槽位，推送必须成功后才计数 */
        }
        nprod++;
    }
    return NULL;
}

static void *consumer(void *arg) {
    (void)arg;
    int v;
    while (ncons < Q2_STRESS_N) {
        if (lq_pop(&q, &v)) {
            /* 第 ncons 个被弹出的元素，其序号必须恰好是 ncons */
            if (v != (int)ncons)
                seq_errors++;
            ncons++;
        }
    }
    return NULL;
}

int main(void) {
    lq_init(&q);
    pthread_t a, b;
    if (pthread_create(&a, NULL, producer, NULL) != 0 ||
        pthread_create(&b, NULL, consumer, NULL) != 0) {
        fprintf(stderr, "queue2: pthread_create failed\n");
        return 2;
    }
    pthread_join(a, NULL);
    pthread_join(b, NULL);

    long diff = nprod - ncons;
    unsigned left = lq_size(&q);
    printf("queue2: prod=%ld cons=%ld diff=%ld size=%u seq_errors=%ld\n",
           nprod, ncons, diff, left, seq_errors);

    int ok = (nprod == Q2_STRESS_N && ncons == Q2_STRESS_N &&
              diff == 0 && left == 0 && seq_errors == 0);
    printf("queue2: %s (N=%d)\n", ok ? "PASS" : "FAIL", Q2_STRESS_N);
    return ok ? 0 : 1;
}
