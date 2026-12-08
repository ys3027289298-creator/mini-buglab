#include "hashtab2.h"

static unsigned h2(int k) {
    return (unsigned)k % HCAP;
}

void htab2_init(htab2_t *t) {
    for (int i = 0; i < HCAP; i++) t->s[i].state = 0;
    t->n = 0;
    t->probe_steps = 0;
    t->probe_queries = 0;
}

int htab2_put(htab2_t *t, int key, int val) {
    unsigned b = h2(key);
    int first_tomb = -1; /* 记住探测链上第一个墓碑，键确实不存在时复用它 */
    for (int i = 0; i < HCAP; i++) {
        unsigned idx = (b + (unsigned)i) % HCAP;
        if (t->s[idx].state == 1) {
            /* 占用槽：同名则更新；不同名继续往后探，避免把新键插到
               更靠近桶首的墓碑上、导致同名键出现两份 */
            if (t->s[idx].key == key) { t->s[idx].val = val; return 1; }
        } else if (t->s[idx].state == 2) {
            if (first_tomb < 0) first_tomb = (int)idx;
        } else { /* 空槽：链在此终止，键不存在 */
            if (first_tomb >= 0) idx = (unsigned)first_tomb;
            t->s[idx].key = key;
            t->s[idx].val = val;
            t->s[idx].state = 1;
            t->n++;
            return 1;
        }
    }
    /* 整张表没有空槽，只有墓碑可复用 */
    if (first_tomb >= 0) {
        unsigned idx = (unsigned)first_tomb;
        t->s[idx].key = key;
        t->s[idx].val = val;
        t->s[idx].state = 1;
        t->n++;
        return 1;
    }
    return 0;
}

int htab2_get(htab2_t *t, int key, int *out) {
    unsigned b = h2(key);
    int found = 0;
    for (int i = 0; i < HCAP; i++) {
        unsigned idx = (b + (unsigned)i) % HCAP;
        t->probe_steps++;
        if (t->s[idx].state == 0) break; /* 空槽才是探测链的终点 */
        if (t->s[idx].state == 1 && t->s[idx].key == key) {
            *out = t->s[idx].val;
            found = 1;
            break;
        }
        /* state == 2（墓碑）：键可能还在后面，继续探测 */
    }
    t->probe_queries++;
    return found;
}

/* 删除后若墓碑串一直延伸到空槽，把这些墓碑都收回成空槽。
   被收回的槽后面没有占用槽，缩短探测链不会让任何键失去可达路径。 */
static void htab2_trim_tail(htab2_t *t, unsigned idx) {
    if (t->s[(idx + 1) % HCAP].state != 0) return;
    unsigned j = idx;
    for (;;) {
        t->s[j].state = 0;
        unsigned prev = (j + HCAP - 1) % HCAP;
        if (t->s[prev].state != 2 || prev == idx) break;
        j = prev;
    }
}

int htab2_del(htab2_t *t, int key) {
    unsigned b = h2(key);
    for (int i = 0; i < HCAP; i++) {
        unsigned idx = (b + (unsigned)i) % HCAP;
        if (t->s[idx].state == 0) return 0; /* 墓碑不算终点，继续 */
        if (t->s[idx].state == 1 && t->s[idx].key == key) {
            t->s[idx].state = 2;
            t->n--;
            htab2_trim_tail(t, idx);
            return 1;
        }
    }
    return 0;
}
