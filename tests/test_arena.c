#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "arena.h"

int main(void) {
    static unsigned char mem[1024];
    arena_t a;
    arena_init(&a, mem, sizeof mem);
    /* 先要一个奇数字节，把偏移推歪 */
    char *s = arena_alloc(&a, 3);
    assert(s);
    strcpy(s, "abc");
    /* 再要一个 double 和 uint64，对齐按 4 会不够 */
    double *d = arena_alloc(&a, sizeof(double));
    unsigned long long *u = arena_alloc(&a, sizeof(unsigned long long));
    assert(d && u);
    *d = 3.14159265358979;
    *u = 0x1122334455667788ull;
    printf("arena: d=%p u=%p d%%8=%d u%%8=%d\n", (void *)d, (void *)u,
           (int)((size_t)d % 8), (int)((size_t)u % 8));
    printf("arena: used=%zu\n", arena_used(&a));
    return 0;
}
