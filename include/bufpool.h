#include <stddef.h>
#include <string.h>

/* 固定大小的块池：分配固定块，放不下返回 NULL。 */
#define BLK 64
#define NBLK 8

typedef struct {
    unsigned char mem[BLK * NBLK];
    int used[NBLK];
    int n;
} pool_t;

void pool_init(pool_t *p);

void *pool_alloc(pool_t *p);

void pool_free(pool_t *p, void *ptr);
