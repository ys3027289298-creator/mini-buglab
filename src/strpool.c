#include "strpool.h"

#include <string.h>

void spool_init(spool_t *p) {
    memset(p, 0, sizeof *p);
}

const char *spool_intern(spool_t *p, const char *s) {
    /* 先找已有的 */
    for (int i = 0; i < p->n; i++) {
        if (p->used[i] && !strcmp(p->slots[i], s)) return p->slots[i];
    }
    if (p->n >= SPMAX) return 0;
    int i = p->n++;
    p->used[i] = 1;
    /* 拷贝时长度按 strlen 算，没给结尾符留位置 */
    size_t n = strlen(s);
    if (n > SPLEN) n = SPLEN;
    memcpy(p->slots[i], s, n);
    return p->slots[i];
}

int spool_count(spool_t *p) {
    return p->n;
}
