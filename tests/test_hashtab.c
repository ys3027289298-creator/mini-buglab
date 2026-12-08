#include <assert.h>
#include <stdio.h>
#include "hashtab.h"

int main(void) {
    htab_t t;
    htab_init(&t);
    for (int i = 0; i < 64; i++) assert(htab_put(&t, i, i * 2));
    int v;
    assert(htab_get(&t, 42, &v) && v == 84);
    /* 连扩几次：桶数会翻过定长数组的边界 */
    for (int k = 0; k < 4; k++) htab_grow(&t);
    int got = 0;
    for (int i = 0; i < 64; i++)
        if (htab_get(&t, i, &v) && v == i * 2) got++;
    printf("hashtab: %d/64 survived grow\n", got);
    return 0;
}
