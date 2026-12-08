#include <stddef.h>

/* 计数器组：按名字找槽位，增减。 */
#define CMAX 16

typedef struct {
    char name[16];
    long val;
    int used;
    unsigned gen;   /* 回收一次加一，旧句柄对不上即失效 */
} cslot_t;

/* 调用方持有句柄而不是槽位指针：槽位回收后旧句柄写不到任何槽 */
typedef struct {
    int idx;
    unsigned gen;
} cslot_ref_t;

typedef struct {
    cslot_t s[CMAX];
    unsigned long allocs;  /* 新增次数 */
    unsigned long reuses;  /* 其中复用回收槽的次数 */
} counter_t;

void counter_init(counter_t *c);
cslot_ref_t counter_slot(counter_t *c, const char *name);
void counter_add(counter_t *c, const char *name, long d);
long counter_get(counter_t *c, const char *name);
void counter_drop(counter_t *c, const char *name);

/* 句柄路径：增减不走名字查找，旧句柄为 no-op */
void counter_add_ref(counter_t *c, cslot_ref_t r, long d);
long counter_get_ref(counter_t *c, cslot_ref_t r);
