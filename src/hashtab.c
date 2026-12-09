#include "hashtab.h"

#include <stdint.h>
#include <string.h>

static unsigned hsh(int k, int nb) {
    return (unsigned)((uint32_t)k * 2654435761u) % (unsigned)nb;
}

void htab_init(htab_t *t) {
    memset(t, 0, sizeof *t);
    t->buckets_n = HBUCKETS_INIT;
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

/* 扩容：桶数翻倍（受内嵌桶数组容量 HTAB_BUCKET_CAP 约束），
 * 清空桶指针数组后把池里的每个元素按新桶数重新挂链。
 *
 * 旧实现的两处缺陷：
 *  1) 扩容条件写反——`buckets_n*2 > HBUCKETS` 时才翻倍，且翻倍后
 *     从不检查是否超出定长 buckets[8]，第 1 次扩容就会写下标 8，
 *     越界踩踏相邻的 pool[]，污染键值与链指针，导致丢键/死循环/崩溃，
 *     并被 UBSan(-fsanitize=bounds) 直接拦下；
 *  2) 桶数与数组容量是两个脱节的量：buckets_n 一路涨到 128，
 *     而声明容量始终是 8。
 * 这里让 buckets_n 永远不超过数组声明容量，重挂下标因此必然合法；
 * 桶数组与元素池是结构体内互不重叠的两个字段，重挂不会再踩踏元素。 */
void htab_grow(htab_t *t) {
    int nb = t->buckets_n * 2;
    if (nb > HTAB_BUCKET_CAP) nb = HTAB_BUCKET_CAP;
    t->buckets_n = nb;

    /* 整段清空：旧桶链全部作废，元素仍稳坐在 pool[] 中，按池下标
     * 逐个重挂即可。每个元素只访问一次，不沿旧链遍历，因此不存在
     * 重挂过程中链被改写导致的丢元素问题。 */
    memset(t->buckets, 0, sizeof t->buckets);
    for (int i = 0; i < t->used; i++) {
        hent_t *e = &t->pool[i];
        unsigned b = hsh(e->key, t->buckets_n);
        e->next = t->buckets[b];
        t->buckets[b] = e;
    }
}

int htab_count(const htab_t *t) {
    return t->used;
}

int htab_bucket_cap(void) {
    return HTAB_BUCKET_CAP;
}

int htab_verify(const htab_t *t) {
    if (t->buckets_n < 1 || t->buckets_n > HTAB_BUCKET_CAP) return -1;

    int seen = 0;
    for (int i = 0; i < t->buckets_n; i++) {
        int hops = 0;
        for (const hent_t *e = t->buckets[i]; e; e = e->next) {
            if (++hops > t->used + 1) return -2; /* 链上成环 */
            if (hsh(e->key, t->buckets_n) != (unsigned)i) return -3;
            seen++;
        }
    }
    for (int i = t->buckets_n; i < HTAB_BUCKET_CAP; i++)
        if (t->buckets[i] != NULL) return -4;

    return seen == t->used ? 0 : -5;
}
