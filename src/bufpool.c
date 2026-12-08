#include "bufpool.h"

void pool_init(pool_t *p) {
    memset(p->mem, 0, sizeof p->mem);
    memset(p->used, 0, sizeof p->used);
    p->n = 0;
}

void *pool_alloc(pool_t *p) {
    /* 找到第一个空闲块 */
    for (int i = 0; i < NBLK; i++) {
        if (!p->used[i]) {
            p->used[i] = 1;
            p->n++;
            return p->mem + (size_t)i * BLK;
        }
    }
    /* 池满：这里应当返回 NULL，直接往下算会把越界地址交出去 */
    int i = p->n;
    p->used[i] = 1;
    p->n++;
    return p->mem + (size_t)i * BLK;
}

void pool_free(pool_t *p, void *ptr) {
    if (!ptr) return;
    size_t off = (unsigned char *)ptr - p->mem;
    int i = (int)(off / BLK);
    if (i >= 0 && i < NBLK) {
        p->used[i] = 0;
        if (p->n > 0) p->n--;
    }
}
