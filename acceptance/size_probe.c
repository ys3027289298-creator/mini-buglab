/*
 * bufpool 尺寸验收：定义一个全局池实例 pool_size_probe。
 * 链接后用 nm -S / readelf -s 量该符号的尺寸，即为 pool_t 的 sizeof；
 * 硬上限 640 字节（符号表尺寸，不看源码估算）。
 */
#include <stdio.h>
#include "bufpool.h"

/* 全局强符号：符号表里带 OBJECT 大小，nm -S 可直接读出字节数。 */
pool_t pool_size_probe;

int main(void) {
    printf("symbol_name=pool_size_probe\n");
    printf("sizeof_pool_t=%zu\n", sizeof(pool_t));
    printf("blkN=%d block_bytes=%d mem_bytes=%d used_array_bytes=%zu n_bytes=%zu\n",
           NBLK, BLK, BLK * NBLK, sizeof(((pool_t *)0)->used), sizeof(((pool_t *)0)->n));
    printf("size_limit_bytes=640\n");
    return sizeof(pool_t) <= 640 ? 0 : 1;
}
