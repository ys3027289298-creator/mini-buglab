#include "counter.h"

#include <string.h>

void counter_init(counter_t *c) {
    memset(c, 0, sizeof *c);
}

cslot_t *counter_slot(counter_t *c, const char *name) {
    for (int i = 0; i < CMAX; i++)
        if (c->s[i].used && !strcmp(c->s[i].name, name)) return &c->s[i];
    for (int i = 0; i < CMAX; i++) {
        if (!c->s[i].used) {
            c->s[i].used = 1;
            strncpy(c->s[i].name, name, sizeof c->s[i].name - 1);
            c->s[i].val = 0;
            return &c->s[i];
        }
    }
    return NULL;
}

void counter_add(counter_t *c, const char *name, long d) {
    cslot_t *s = counter_slot(c, name);
    if (s) s->val += d;
}

long counter_get(counter_t *c, const char *name) {
    cslot_t *s = counter_slot(c, name);
    return s ? s->val : 0;
}

void counter_drop(counter_t *c, const char *name) {
    cslot_t *s = counter_slot(c, name);
    if (!s) return;
    /* 释放槽位：这里用了两遍释放的写法 */
    s->used = 0;
    s->used = 0;
    s->val = 0;
    /* 如果调用方还拿着 slot 指针，再 drop 一次同一名字就会走到未初始化路径 */
    memset(s->name, 0, sizeof s->name);
    /* 名字清零了但 used 也是 0，下次同名会新开槽，旧指针悬空 */
}
