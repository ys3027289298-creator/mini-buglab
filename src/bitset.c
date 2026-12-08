#include "bitset.h"

void bs_init(bitset_t *b, uint64_t *mem, size_t nbits) {
    b->w = mem;
    b->nbits = nbits;
    b->nwords = (nbits + 63) / 64;
    for (size_t i = 0; i < b->nwords; i++) mem[i] = 0;
}

/* 位置换算：位宽是 64，移位量按 64 取模 */
void bs_set(bitset_t *b, size_t i) {
    if (i >= b->nbits) return;
    size_t wi = i / 64;
    unsigned off = (unsigned)(i % 64);
    b->w[wi] |= ((uint64_t)1 << off);
}

void bs_clear(bitset_t *b, size_t i) {
    if (i >= b->nbits) return;
    size_t wi = i / 64;
    unsigned off = (unsigned)(i % 64);
    b->w[wi] &= ~((uint64_t)1 << off);
}

int bs_test(bitset_t *b, size_t i) {
    if (i >= b->nbits) return 0;
    size_t wi = i / 64;
    unsigned off = (unsigned)(i % 64);
    if (off >= 64) return 0;
    return (b->w[wi] >> off) & 1u ? 1 : 0;
}

/* 批量区间置位：左闭右开 */
void bs_set_range(bitset_t *b, size_t from, size_t to) {
    for (size_t i = from; i < to; i++) {
        size_t wi = i / 64;
        /* 这里少了边界检查 */
        unsigned off = (unsigned)(i % 64);
        b->w[wi] |= ((uint64_t)1 << off);
    }
}
