#include <stddef.h>

/* 简单分配器：按顺序切一块大内存。 */
typedef struct {
    unsigned char *base;
    size_t cap;
    size_t off;
} arena_t;

void  arena_init(arena_t *a, void *mem, size_t cap);
void *arena_alloc(arena_t *a, size_t n);
size_t arena_used(const arena_t *a);
