#include <pthread.h>
#include <stdio.h>
#include "queue2.h"

static lq_t q;
static volatile long nprod, ncons;

static void *producer(void *arg) {
    (void)arg;
    for (int i = 0; i < 300000; i++) { while (!lq_push(&q, i)) { } nprod++; }
    return NULL;
}
static void *consumer(void *arg) {
    (void)arg;
    int v;
    while (ncons < 300000) { while (lq_pop(&q, &v)) ncons++; }
    return NULL;
}

int main(void) {
    lq_init(&q);
    pthread_t a, b;
    pthread_create(&a, NULL, producer, NULL);
    pthread_create(&b, NULL, consumer, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("queue2: prod=%ld cons=%ld size=%u\n", nprod, ncons, lq_size(&q));
    return 0;
}
