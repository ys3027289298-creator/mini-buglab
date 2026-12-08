#include <stdio.h>
#include "lru.h"

int main(void) {
    static lru_t l;
    lru_init(&l);
    for (int i = 0; i < LCAP; i++) lru_put(&l, i, i * 10);
    printf("lru: size=%d\n", lru_size(&l));
    int v;
    printf("lru: hit=%d v=%d\n", lru_get(&l, 3, &v), v);
    /* 超容量，开始淘汰 */
    for (int i = LCAP; i < LCAP * 3; i++) lru_put(&l, i, i * 10);
    printf("lru: size=%d\n", lru_size(&l));
    int hits = 0;
    for (int i = 0; i < LCAP * 3; i++) if (lru_get(&l, i, &v)) hits++;
    printf("lru: hits=%d\n", hits);
    return 0;
}
