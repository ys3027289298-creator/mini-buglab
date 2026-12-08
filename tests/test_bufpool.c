#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bufpool.h"

int main(void) {
    pool_t p;
    pool_init(&p);
    void *blocks[NBLK];
    for (int i = 0; i < NBLK; i++) {
        blocks[i] = pool_alloc(&p);
        assert(blocks[i] != NULL);
        memset(blocks[i], 0xab, BLK);
    }
    /* 池已满，再要一块 */
    void *extra = pool_alloc(&p);
    printf("extra = %p\n", extra);
    if (extra) memset(extra, 0xcd, BLK); /* 越界写 */
    printf("pool: done\n");
    return 0;
}
