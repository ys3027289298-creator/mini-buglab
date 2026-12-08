#include "hashtab2.h"

static unsigned h2(int k) {
    return (unsigned)(k < 0 ? -k : k) % HCAP;
}

void htab2_init(htab2_t *t) {
    for (int i = 0; i < HCAP; i++) t->s[i].state = 0;
    t->n = 0;
}

int htab2_put(htab2_t *t, int key, int val) {
    unsigned b = h2(key);
    for (int i = 0; i < HCAP; i++) {
        unsigned idx = (b + (unsigned)i) % HCAP;
        if (t->s[idx].state != 1) {
            t->s[idx].key = key;
            t->s[idx].val = val;
            t->s[idx].state = 1;
            t->n++;
            return 1;
        }
        if (t->s[idx].key == key) { t->s[idx].val = val; return 1; }
    }
    return 0;
}

int htab2_get(htab2_t *t, int key, int *out) {
    unsigned b = h2(key);
    for (int i = 0; i < HCAP; i++) {
        unsigned idx = (b + (unsigned)i) % HCAP;
        /* 遇到空槽就停，但墓碑不算空，这里把墓碑也当停止条件了 */
        if (t->s[idx].state == 0) return 0;
        if (t->s[idx].state == 1 && t->s[idx].key == key) { *out = t->s[idx].val; return 1; }
        if (t->s[idx].state == 2) return 0;
    }
    return 0;
}

int htab2_del(htab2_t *t, int key) {
    unsigned b = h2(key);
    for (int i = 0; i < HCAP; i++) {
        unsigned idx = (b + (unsigned)i) % HCAP;
        if (t->s[idx].state == 0) return 0;
        if (t->s[idx].state == 1 && t->s[idx].key == key) {
            t->s[idx].state = 2;
            t->n--;
            return 1;
        }
    }
    return 0;
}
