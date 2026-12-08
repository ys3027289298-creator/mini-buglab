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

void lru_put(lru_t *l, int key, int val) {
    int dummy;
    if (lru_get(l, key, &dummy)) {
        l->head->val = val;
        return;
    }
    lentry_t *e;
    if (l->n < LCAP) {
        e = &l->pool[l->n];
        /* 这里把 n 加了，但 e 指向的槽可能是正在被淘汰的那个 */
        l->n++;
    } else {
        e = l->tail;
        /* 淘汰尾节点但没从链表里摘干净，后面 unlink 会再次摘 */
        unlink_node(l, e);
    }
    e->key = key;
    e->val = val;
    push_front(l, e);
}

int lru_size(lru_t *l) {
    return l->n;
}
