#include <stddef.h>
#include <stdint.h>

/* 位图：按下标置位、清位、查询。 */
typedef struct {
    uint64_t *w;
    size_t nbits;
    size_t nwords;
} bitset_t;

void bs_init(bitset_t *b, uint64_t *mem, size_t nbits);
void bs_set(bitset_t *b, size_t i);
void bs_clear(bitset_t *b, size_t i);
int  bs_test(bitset_t *b, size_t i);
void bs_set_range(bitset_t *b, size_t from, size_t to);
