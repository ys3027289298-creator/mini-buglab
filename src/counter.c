#include "counter.h"

#include <string.h>

void counter_init(counter_t *c) {
    memset(c, 0, sizeof *c);
}

/* 句柄解析：槽位不在用、或代数对不上，都视为已失效 */
static cslot_t *resolve(counter_t *c, cslot_ref_t r) {
    if (r.idx < 0 || r.idx >= CMAX) return NULL;
    cslot_t *s = &c->s[r.idx];
    if (!s->used || s->gen != r.gen) return NULL;
    return s;
}

cslot_ref_t counter_slot(counter_t *c, const char *name) {
    for (int i = 0; i < CMAX; i++)
        if (c->s[i].used && !strcmp(c->s[i].name, name))
            return (cslot_ref_t){ i, c->s[i].gen };
    for (int i = 0; i < CMAX; i++) {
        if (!c->s[i].used) {
            cslot_t *s = &c->s[i];
            c->allocs++;
            if (s->gen) c->reuses++;  /* gen>0 说明这个槽回收过，本次算复用 */
            s->used = 1;
            strncpy(s->name, name, sizeof s->name - 1);
            s->val = 0;
            return (cslot_ref_t){ i, s->gen };
        }
    }
    return (cslot_ref_t){ -1, 0 };
}

void counter_add(counter_t *c, const char *name, long d) {
    counter_add_ref(c, counter_slot(c, name), d);
}

long counter_get(counter_t *c, const char *name) {
    return counter_get_ref(c, counter_slot(c, name));
}

void counter_drop(counter_t *c, const char *name) {
    for (int i = 0; i < CMAX; i++) {
        cslot_t *s = &c->s[i];
        if (s->used && !strcmp(s->name, name)) {
            unsigned g = s->gen + 1;  /* 代数加一，旧句柄全部失效 */
            memset(s, 0, sizeof *s);  /* 回收时整块清零，不留残值 */
            s->gen = g;               /* 只保留代数，用于拒绝旧句柄 */
            return;
        }
    }
}

void counter_add_ref(counter_t *c, cslot_ref_t r, long d) {
    cslot_t *s = resolve(c, r);
    if (s) s->val += d;
}

long counter_get_ref(counter_t *c, cslot_ref_t r) {
    cslot_t *s = resolve(c, r);
    return s ? s->val : 0;
}
