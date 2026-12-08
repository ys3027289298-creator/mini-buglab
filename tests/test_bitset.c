#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "bitset.h"

int main(void) {
    uint64_t mem[4];
    bitset_t b;
    bs_init(&b, mem, 256);
    bs_set(&b, 3);
    assert(bs_test(&b, 3) == 1);
    bs_clear(&b, 3);
    assert(bs_test(&b, 3) == 0);
    /* 区间置位越过 nbits */
    bs_set_range(&b, 200, 300);
    int set = 0;
    for (size_t i = 0; i < 256; i++) set += bs_test(&b, i);
    printf("bitset: %d bits set\n", set);
    return 0;
}
