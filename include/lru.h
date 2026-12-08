#include <stddef.h>

/* LRU 缓存：容量固定，满了淘汰最久未用的。 */
#define LCAP 8

typedef struct le {
    int key;
    int val;
    struct le *prev, *next;
} lentry_t;

typedef struct {
    lentry_t pool[LCAP];
    lentry_t *head, *tail;
    int n;
} lru_t;

void lru_init(lru_t *l);
int  lru_get(lru_t *l, int key, int *out);
void lru_put(lru_t *l, int key, int val);
int  lru_size(lru_t *l);
