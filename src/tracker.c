#include "tracker.h"

void tracker_init(tracker_t *t) {
    for (int i = 0; i < TMAX; i++) { t->s[i].ptr = 0; t->s[i].alive = 0; }
    t->n = 0;
}

int tracker_add(tracker_t *t, void *p) {
    for (int i = 0; i < TMAX; i++) {
        if (!t->s[i].alive) {
            t->s[i].ptr = p;
            t->s[i].alive = 1;
            t->n++;
            return 1;
        }
    }
    return 0;
}

void tracker_release(tracker_t *t, void *p) {
    for (int i = 0; i < TMAX; i++) {
        if (t->s[i].alive && t->s[i].ptr == p) {
            /* 只把 alive 置零，ptr 留着方便调试 */
            t->s[i].alive = 0;
            if (t->n > 0) t->n--;
            return;
        }
    }
}

int tracker_alive(tracker_t *t, void *p) {
    for (int i = 0; i < TMAX; i++)
        if (t->s[i].ptr == p) return t->s[i].alive;
    return 0;
}

int tracker_count(tracker_t *t) {
    return t->n;
}
