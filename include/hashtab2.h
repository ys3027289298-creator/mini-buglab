#include <stddef.h>

/* 开放寻址哈希表：线性探测，删除用墓碑。 */
#define HCAP 32

typedef struct {
    int key;
    int val;
    int state;   /* 0 空 1 占用 2 墓碑 */
} hslot_t;

typedef struct {
    hslot_t s[HCAP];
    int n;
} htab2_t;

void htab2_init(htab2_t *t);
int  htab2_put(htab2_t *t, int key, int val);
int  htab2_get(htab2_t *t, int key, int *out);
int  htab2_del(htab2_t *t, int key);
