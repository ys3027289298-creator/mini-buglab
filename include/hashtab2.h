#include <stddef.h>

/* 开放寻址哈希表：线性探测，删除用墓碑；查询与删除遇到墓碑继续探测。 */
#define HCAP 32

typedef struct {
    int key;
    int val;
    int state;   /* 0 空 1 占用 2 墓碑 */
} hslot_t;

typedef struct {
    hslot_t s[HCAP];
    int n;
    /* 探测统计：查询时累加步数，用于计算平均探测链长 */
    unsigned long probe_steps;
    unsigned long probe_queries;
} htab2_t;

void htab2_init(htab2_t *t);
int  htab2_put(htab2_t *t, int key, int val);
int  htab2_get(htab2_t *t, int key, int *out);
int  htab2_del(htab2_t *t, int key);
