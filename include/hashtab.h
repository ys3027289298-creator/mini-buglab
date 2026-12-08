#include <stddef.h>

/* 链式哈希表：插入与查询，扩容后旧桶不再使用。 */
#define HBUCKETS 8
#define HMAX 256

typedef struct hent {
    int key;
    int val;
    struct hent *next;
} hent_t;

typedef struct {
    hent_t *buckets[HBUCKETS];
    hent_t pool[HMAX];
    int used;
    int buckets_n;
} htab_t;

void htab_init(htab_t *t);
int  htab_put(htab_t *t, int key, int val);
int  htab_get(htab_t *t, int key, int *out);
void htab_grow(htab_t *t);
