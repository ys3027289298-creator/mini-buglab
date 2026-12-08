#include "lru.h"

static void unlink_node(lru_t *l, lentry_t *e) {
    if (e->prev) e->prev->next = e->next; else l->head = e->next;
    if (e->next) e->next->prev = e->prev; else l->tail = e->prev;
    e->prev = e->next = 0;
}

static void push_front(lru_t *l, lentry_t *e) {
    e->prev = 0;
    e->next = l->head;
    if (l->head) l->head->prev = e;
    l->head = e;
    if (!l->tail) l->tail = e;
}

void lru_init(lru_t *l) {
    for (int i = 0; i < LCAP; i++) { l->pool[i].prev = l->pool[i].next = 0; l->pool[i].key = -1; }
    l->head = l->tail = 0;
    l->n = 0;
}

int lru_get(lru_t *l, int key, int *out) {
    for (lentry_t *e = l->head; e; e = e->next) {
        if (e->key == key) {
            unlink_node(l, e);
            push_front(l, e);
            *out = e->val;
            return 1;
        }
    }
    return 0;
}

/* 取一个空闲槽位：容量未满时扫到第一个不在链上的池条目。
 * 槽位是否被占用只看它是否挂在链表上，不依赖下标，淘汰摘链后该槽自然回到空闲集。 */
static lentry_t *acquire_slot(lru_t *l) {
    if (l->n < LCAP) {
        for (int i = 0; i < LCAP; i++) {
            lentry_t *cand = &l->pool[i];
            int on_list = 0;
            for (lentry_t *e = l->head; e; e = e->next)
                if (e == cand) { on_list = 1; break; }
            if (!on_list) return cand;
        }
    }
    /* 容量已满：淘汰尾节点，先完整摘链再复用它的槽位 */
    lentry_t *victim = l->tail;
    unlink_node(l, victim);
    victim->key = -1;
    l->n--;
    return victim;
}

void lru_put(lru_t *l, int key, int val) {
    int dummy;
    if (lru_get(l, key, &dummy)) {
        l->head->val = val;
        return;
    }
    lentry_t *e = acquire_slot(l);
    e->key = key;
    e->val = val;
    push_front(l, e);
    l->n++;
}

int lru_size(lru_t *l) {
    return l->n;
}
