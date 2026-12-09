#include "bufpool.h"

void pool_init(pool_t *p) {
    memset(p->mem, 0, sizeof p->mem);
    memset(p->used, 0, sizeof p->used);
    p->n = 0;
}

void *pool_alloc(pool_t *p) {
    /* n 始终等于已占用块数：池满时失败路径只做一次比较就返回 NULL，
       不能再用 p->n 当下标去写 used[NBLK]，也不能返回 mem 末尾之后的地址。 */
    if (p->n >= NBLK)
        return NULL;
    /* 找到第一个空闲块 */
    for (int i = 0; i < NBLK; i++) {
        if (!p->used[i]) {
            p->used[i] = 1;
            p->n++;
            return p->mem + (size_t)i * BLK;
        }
    }
    /* 按不变量 n < NBLK 时必有空闲块；走到这里只说明状态被外部破坏，
       同样返回 NULL，绝不能交出池外指针。 */
    return NULL;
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
