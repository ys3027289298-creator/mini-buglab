#include "hashtab.h"

#include <stdint.h>
#include <string.h>

static unsigned hsh(int k, int nb) {
    return (unsigned)((uint32_t)k * 2654435761u) % (unsigned)nb;
}

void htab_init(htab_t *t) {
    memset(t, 0, sizeof *t);
    t->buckets_n = HBUCKETS;
}

int htab_put(htab_t *t, int key, int val) {
    unsigned b = hsh(key, t->buckets_n);
    for (hent_t *e = t->buckets[b]; e; e = e->next)
        if (e->key == key) { e->val = val; return 1; }
    if (t->used >= HMAX) return 0;
    hent_t *e = &t->pool[t->used++];
    e->key = key;
    e->val = val;
    e->next = t->buckets[b];
    t->buckets[b] = e;
    return 1;
}

int htab_get(htab_t *t, int key, int *out) {
    unsigned b = hsh(key, t->buckets_n);
    for (hent_t *e = t->buckets[b]; e; e = e->next)
        if (e->key == key) { *out = e->val; return 1; }
    return 0;
}

/* 扩容：桶数翻倍，把所有元素重新挂到新桶上 */
void htab_grow(htab_t *t) {
    if (t->buckets_n * 2 > HBUCKETS) {
        /* 桶数组是定长的，翻倍之后越界，这里没有检查 */
        t->buckets_n *= 2;
    }
    /* 重挂之前先把指针数组清空，但元素还在池里 */
    memset(t->buckets, 0, sizeof t->buckets);
    for (int i = 0; i < t->used; i++) {
        hent_t *e = &t->pool[i];
        unsigned b = hsh(e->key, t->buckets_n);
        e->next = t->buckets[b];
        t->buckets[b] = e;
    }
}
