#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "refcnt.h"

static obj_t *shared;

static void *worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 100000; i++) {
        obj_get(shared);
        obj_put(shared);
    }
    return NULL;
}

int main(void) {
    shared = calloc(1, sizeof *shared);
    shared->rc = 1;
    shared->id = 7;
    pthread_t a, b;
    pthread_create(&a, NULL, worker, NULL);
    pthread_create(&b, NULL, worker, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("refcnt: final rc=%d\n", shared ? shared->rc : -1);
    return 0;
}
