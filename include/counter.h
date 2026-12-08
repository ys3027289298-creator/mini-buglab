#include <stddef.h>

/* 计数器组：按名字找槽位，增减。 */
#define CMAX 16

typedef struct {
    char name[16];
    long val;
    int used;
} cslot_t;

typedef struct {
    cslot_t s[CMAX];
} counter_t;

void counter_init(counter_t *c);
cslot_t *counter_slot(counter_t *c, const char *name);
void counter_add(counter_t *c, const char *name, long d);
long counter_get(counter_t *c, const char *name);
void counter_drop(counter_t *c, const char *name);
