#include "arena.h"

#define ARENA_MAX_ALIGN 16u

void arena_init(arena_t *a, void *mem, size_t cap) {
    unsigned char *raw = (unsigned char *)mem;
    /* 调用方给的存储本身可能不对齐，先把基址抬到最大对齐边界 */
    size_t base_pad = ARENA_MAX_ALIGN - ((size_t)raw % ARENA_MAX_ALIGN);
    if (base_pad == ARENA_MAX_ALIGN) base_pad = 0;
    if (cap < base_pad) {
        /* 容量连基址对齐都不够：标记为空池，任何分配都返回 NULL，
           不能做无符号减法，否则 cap 会回绕成巨大值 */
        a->base = raw;
        a->cap = 0;
        a->off = 0;
        return;
    }
    a->base = raw + base_pad;
    a->cap = cap - base_pad;
    a->off = 0;
}

/*
 * 对齐 = 不超过 n 的最大 2 的幂，并夹在 [4, 16] 区间：
 * 1/2/3 字节的小请求一律按 4 对齐（保持最小补位粒度为 4，
 * 否则奇偏移会让后续 8 字节请求的补位算不正），
 * 4/8/16 字节及以上的请求按 4/8/16 对齐——与同尺寸 C 类型一致。
 */
void *arena_alloc(arena_t *a, size_t n) {
    /*
     * 不超过 n 的最大 2 的幂（n>=1）：把最高位以下全部填 1，
     * 再减去右移一位即得。n=0 按最小粒度处理。
     */
    size_t align;
    if (n == 0) {
        align = 4;
    } else {
        size_t x = n;
        x |= x >> 1; x |= x >> 2; x |= x >> 4;
        x |= x >> 8; x |= x >> 16;
        if (sizeof(size_t) > 4) x |= x >> 32;
        align = x - (x >> 1);
        if (align < 4) align = 4;        /* 最小补位粒度 4 */
        if (align > ARENA_MAX_ALIGN) align = ARENA_MAX_ALIGN;
    }

    size_t mask = align - 1;
    /* 通用向上取整：off 不保证是 align 的倍数，不能只用低位掩码 */
    size_t aligned = (a->off + mask) & ~mask;
    size_t pad = aligned - a->off;
    if (aligned > a->cap || n > a->cap - aligned) return NULL;

    void *p = a->base + a->off + pad;
    a->off += pad + n;
    return p;
}

size_t arena_used(const arena_t *a) {
    return a->off;
}
