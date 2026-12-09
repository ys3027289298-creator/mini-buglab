#ifndef HASHTAB_H
#define HASHTAB_H

#include <stddef.h>

/* 链式哈希表：元素放在定长池中，桶数组内嵌在表结构里。
 *
 * 容量关系（扩容不变量）：
 *   buckets_n 是“当前正在使用的桶数”，每次 htab_grow 翻倍；
 *   buckets[] 的声明容量是 HTAB_BUCKET_CAP，任何时刻都必须满足
 *   0 < buckets_n <= HTAB_BUCKET_CAP，重挂下标 b 必须落在
 *   [0, buckets_n) 内。
 *
 * 验收要求同一批键连续扩容 8 次：HBUCKETS_INIT=8，翻倍 8 次后
 *   8 -> 16 -> 32 -> 64 -> 128 -> 256 -> 512 -> 1024 -> 2048，
 * 所以桶数组上限取 2048。该内嵌数组 2048*sizeof(hent_t*)=16KiB，
 * 连同元素池一起 htab_t 约 20.0KiB，低于 24KiB 的结构尺寸上限。
 * 可用 -DHTAB_BUCKET_CAP=... 覆盖上限，用于量尺寸/耗时的权衡曲线。
 */
#define HBUCKETS_INIT 8
#define HBUCKETS HBUCKETS_INIT /* 兼容旧驱动中的宏名：初始桶数 */
#define HMAX 256
#define HTAB_GROW_STEPS 8

#ifndef HTAB_BUCKET_CAP
#define HTAB_BUCKET_CAP (HBUCKETS_INIT << HTAB_GROW_STEPS) /* 2048 */
#endif

typedef struct hent {
    int key;
    int val;
    struct hent *next;
} hent_t;

typedef struct {
    hent_t *buckets[HTAB_BUCKET_CAP]; /* 桶数组：声明容量恒为 HTAB_BUCKET_CAP */
    hent_t pool[HMAX];                /* 元素池：所有已插入元素都在这里 */
    int used;                         /* 池中已占用的元素数，也是存活键数 */
    int buckets_n;                    /* 当前桶数（哈希取模的模数） */
} htab_t;

void htab_init(htab_t *t);
int  htab_put(htab_t *t, int key, int val);
int  htab_get(htab_t *t, int key, int *out);
void htab_grow(htab_t *t);

/* 验收/自检接口：统计存活元素数；校验桶下标、挂载位置、环与容量不变量。
 * htab_verify 返回 0 表示全部一致，非 0 为首个违例编号：
 *  -1 桶数越界；-2 链上出现环；-3 元素挂错桶；-4 未使用桶槽非空；
 *  -5 链上元素总数与 used 不符。 */
int  htab_count(const htab_t *t);
int  htab_verify(const htab_t *t);
int  htab_bucket_cap(void);

#endif /* HASHTAB_H */
