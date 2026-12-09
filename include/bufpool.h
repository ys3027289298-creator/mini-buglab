#ifndef BUFPOOL_H
#define BUFPOOL_H

#include <stddef.h>
#include <string.h>

/* 固定大小的块池：容量 NBLK 块，每块 BLK 字节；放不下返回 NULL。 */
#define BLK 64
#define NBLK 8

/* 池结构本身的尺寸由符号表中的全局实例量出：512 + 32 + 4 = 548 字节，
   上限 640 字节，不随占用记录扩容。 */
typedef struct {
    unsigned char mem[BLK * NBLK];
    int used[NBLK];
    int n;
} pool_t;

void pool_init(pool_t *p);

void *pool_alloc(pool_t *p);

void pool_free(pool_t *p, void *ptr);

#endif /* BUFPOOL_H */
