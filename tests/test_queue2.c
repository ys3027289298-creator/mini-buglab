#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "queue2.h"

#define NITER 300000

static lq_t q;
static atomic_long nprod, ncons;
static atomic_int done;   /* 生产者完成标志：只有生产结束才置 1 */

/* 队列在服务端内存：生产者侧日志只记自己的推送计数 */
static void *producer(void *arg) {
    FILE *log = fopen(arg, "w");
    if (!log) { perror("producer log"); exit(2); }
    for (int i = 0; i < NITER; i++) {
        while (!lq_push(&q, i)) { }            /* 满则自旋，不丢元素 */
        atomic_fetch_add_explicit(&nprod, 1, memory_order_relaxed);
    }
    fprintf(log, "produced=%ld\n", atomic_load(&nprod));
    fclose(log);
    atomic_store_explicit(&done, 1, memory_order_release);
    return NULL;
}

/* 消费记录落库（此处用消费者侧日志模拟数据库落盘） */
static void *consumer(void *arg) {
    FILE *log = fopen(arg, "w");
    if (!log) { perror("consumer log"); exit(2); }
    int v;
    for (;;) {
        while (lq_pop(&q, &v)) {
            atomic_fetch_add_explicit(&ncons, 1, memory_order_relaxed);
        }
        /* 队列暂时为空不能退出：生产者可能还在推，先确认结束标志 */
        if (atomic_load_explicit(&done, memory_order_acquire)) {
            /* 置标志后再排空一次，处理标志发布前已入队的残余元素 */
            while (lq_pop(&q, &v))
                atomic_fetch_add_explicit(&ncons, 1, memory_order_relaxed);
            break;
        }
    }
    fprintf(log, "consumed=%ld\n", atomic_load(&ncons));
    fclose(log);
    return NULL;
}

int main(void) {
    lq_init(&q);
    atomic_init(&nprod, 0);
    atomic_init(&ncons, 0);
    atomic_init(&done, 0);

    pthread_t a, b;
    pthread_create(&a, NULL, producer,
                   (void *)"artifacts/logs/queue2_producer.log");
    pthread_create(&b, NULL, consumer,
                   (void *)"artifacts/logs/queue2_consumer.log");
    pthread_join(a, NULL);
    pthread_join(b, NULL);

    long p = atomic_load(&nprod);
    long c = atomic_load(&ncons);
    long diff = p > c ? p - c : c - p;
    printf("queue2: prod=%ld cons=%ld size=%u diff_abs=%ld\n",
           p, c, lq_size(&q), diff);
    return diff == 0 ? 0 : 1;   /* 计数不等直接非零退出，便于闸门脚本判定 */
}
