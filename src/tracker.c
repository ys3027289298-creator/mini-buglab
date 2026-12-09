#include "tracker.h"

void tracker_init(tracker_t *t) {
    for (int i = 0; i < TMAX; i++) {
        t->s[i].ptr = NULL;
        t->s[i].alive = 0;
    }
    t->n = 0;
}

int tracker_add(tracker_t *t, void *p) {
    int free_slot = -1;
    for (int i = 0; i < TMAX; i++) {
        if (t->s[i].alive) {
            /* 同一指针已在存活槽中：幂等成功，不再占第二个槽，
               从根上保证同一个对象不会在表里出现两次。 */
            if (t->s[i].ptr == p) return 1;
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }
    if (free_slot < 0) return 0;
    t->s[free_slot].ptr = p;
    t->s[free_slot].alive = 1;
    t->n++;
    return 1;
}

void tracker_release(tracker_t *t, void *p) {
    for (int i = 0; i < TMAX; i++) {
        if (t->s[i].alive && t->s[i].ptr == p) {
            /* 销号必须把指针字段一起清空：槽位会被下次登记复用，
               若只清 alive 而保留 ptr，同一块地址被重新分配后，
               旧槽里的残留指针仍可能被按地址查到，造成旧地址“还存活”。 */
            t->s[i].ptr = NULL;
            t->s[i].alive = 0;
            if (t->n > 0) t->n--;
            return;
        }
    }
}

int tracker_alive(tracker_t *t, void *p) {
    /* 只承认存活槽里的指针；死槽即使残留过指针也一律不算。 */
    for (int i = 0; i < TMAX; i++) {
        if (t->s[i].alive && t->s[i].ptr == p) return 1;
    }
    return 0;
}

int tracker_count(tracker_t *t) {
    return t->n;
}
