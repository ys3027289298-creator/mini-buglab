#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <string.h>
#include "lru.h"

#define NKEYS 27

/* 遍历统计段共用：把链表从头到尾走一遍，返回链上节点数，
 * 同时校验双向指针一致性，发现断裂返回 -1。 */
static int walk_list(lru_t *l) {
    int nodes = 0;
    lentry_t *last = 0;
    for (lentry_t *e = l->head; e; e = e->next) {
        if (e->prev != last) return -1;
        last = e;
        nodes++;
    }
    if (l->tail != last) return -1;
    int back = 0;
    lentry_t *nxt = 0;
    for (lentry_t *e = l->tail; e; e = e->prev) {
        if (e->next != nxt) return -1;
        nxt = e;
        back++;
    }
    if (l->head != nxt || back != nodes) return -1;
    return nodes;
}

static void fill(lru_t *l) {
    for (int i = 0; i < NKEYS; i++) lru_put(l, i, i * 10);
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

/* 记录一段塞入跑完后实际可查的键集合，用于两遍一致性比对。 */
static void key_set(lru_t *l, char seen[NKEYS]) {
    int v;
    for (int i = 0; i < NKEYS; i++) seen[i] = lru_get(l, i, &v) ? 1 : 0;
}

int main(void) {
    static lru_t l;
    int v;

    /* ---- 第一段：遍历统计可查条数，必须等于容量 ---- */
    lru_init(&l);
    fill(&l);
    int findable = 0;
    for (int i = 0; i < NKEYS; i++) if (lru_get(&l, i, &v)) findable++;
    printf("[1] findable-after-full: findable=%d capacity=%d -> %s\n",
           findable, LCAP, findable == LCAP ? "PASS" : "FAIL");

    /* ---- 第二段：查不到的条数必须为零（对全部应在缓存内的条目遍历统计） ---- */
    lru_init(&l);
    fill(&l);
    int missing = 0;
    for (int i = 0; i < LCAP; i++)
        if (l.pool[i].key != -1 && !lru_get(&l, l.pool[i].key, &v)) missing++;
    printf("[2] missing-entries: missing=%d -> %s\n",
           missing, missing == 0 ? "PASS" : "FAIL");

    /* ---- 第三段：塞满再查一万次，整批不超过 3ms；单查不超过 250ns ---- */
    lru_init(&l);
    for (int i = 0; i < LCAP; i++) lru_put(&l, 100 + i, i);
    uint64_t t0 = now_ns();
    long hits = 0;
    for (int q = 0; q < 10000; q++) hits += lru_get(&l, 100 + (q % LCAP), &v);
    uint64_t batch_ns = now_ns() - t0;
    double per_get_ns = (double)batch_ns / 10000.0;
    int batch_ok = batch_ns <= 3000000ull && per_get_ns <= 250.0 && hits == 10000;
    printf("[3] lookup-timing: batch_10k_ns=%llu per_get_ns=%.1f hits=%ld -> %s\n",
           (unsigned long long)batch_ns, per_get_ns, hits, batch_ok ? "PASS" : "FAIL");

    /* ---- 第四段：链表节点数必须等于可查条数，整条链表走一遍数 ---- */
    lru_init(&l);
    fill(&l);
    int nodes = walk_list(&l);
    int cur_findable = 0;
    for (int i = 0; i < NKEYS; i++) if (lru_get(&l, i, &v)) cur_findable++;
    int list_ok = nodes == cur_findable && nodes == LCAP;
    printf("[4] list-node-count: nodes=%d findable=%d -> %s\n",
           nodes, cur_findable, list_ok ? "PASS" : "FAIL");

    /* ---- 附：同一段塞入序列跑两遍，可查键集合必须一致（断链检测） ---- */
    static lru_t a, b;
    char sa[NKEYS], sb[NKEYS];
    lru_init(&a); fill(&a); key_set(&a, sa);
    lru_init(&b); fill(&b); key_set(&b, sb);
    int same = memcmp(sa, sb, NKEYS) == 0;
    printf("[5] deterministic-keyset-two-runs: -> %s\n", same ? "PASS" : "FAIL");

    return (findable == LCAP && missing == 0 && batch_ok && list_ok && same) ? 0 : 1;
}
