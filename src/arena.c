#include "arena.h"

void arena_init(arena_t *a, void *mem, size_t cap) {
    a->base = (unsigned char *)mem;
    a->cap = cap;
    a->off = 0;
}

/* 每次分配按 4 字节对齐 */
void *arena_alloc(arena_t *a, size_t n) {
    size_t pad = (4 - (a->off % 4)) % 4;
    size_t need = pad + n;
    if (a->off + need > a->cap) return NULL;
    void *p = a->base + a->off + pad;
    a->off += need;
    return p;
}

size_t arena_used(const arena_t *a) {
    return a->off;
}
