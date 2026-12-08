#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "ringq.h"

static rq_t q;
static volatile long produced, consumed;

static void *producer(void *arg) {
    (void)arg;
    for (int i = 0; i < 500000; i++) {
        while (!rq_push(&q, i)) { }
        produced++;
    }
    return NULL;
}

static void *consumer(void *arg) {
    (void)arg;
    int v;
    while (consumed < 500000) {
        while (rq_pop(&q, &v)) consumed++;
    }
    return NULL;
}

int main(void) {
    rq_init(&q);
    pthread_t a, b;
    pthread_create(&a, NULL, producer, NULL);
    pthread_create(&b, NULL, consumer, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("ringq: produced=%ld consumed=%ld\n", produced, consumed);
    return 0;
}
