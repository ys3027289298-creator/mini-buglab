#include <assert.h>
#include <stdio.h>
#include "hashtab.h"

/* 验收驱动（第一段/第二段共用的仓库内驱动）：
 * 64 个键写入后连续扩容 8 次，每一轮都打印桶数与数组容量，
 * 并用 htab_verify 检查写入位置/链/计数不变量，再逐个走上层
 * 查询接口 htab_get 核对键值集合。任何一轮少键即 assert 失败。 */
#define NKEYS 64
#define GROWS 8

int main(void) {
    static htab_t t;
    htab_init(&t);
    printf("hashtab: sizeof(htab_t)=%zu bytes (%.2f KiB), "
           "bucket array capacity=%d, initial buckets_n=%d\n",
           sizeof(t), sizeof(t) / 1024.0, htab_bucket_cap(), t.buckets_n);

    for (int i = 0; i < NKEYS; i++)
        assert(htab_put(&t, i, i * 2) == 1);
    assert(htab_count(&t) == NKEYS);
    assert(htab_verify(&t) == 0);

    int v;
    assert(htab_get(&t, 42, &v) && v == 84);

    for (int k = 1; k <= GROWS; k++) {
        int before = t.buckets_n;
        htab_grow(&t);
        int rc = htab_verify(&t);
        int got = 0, badval = 0;
        for (int i = 0; i < NKEYS; i++) {
            if (htab_get(&t, i, &v)) {
                got++;
                if (v != i * 2) badval++;
            }
        }
        printf("hashtab: grow #%d: buckets_n %d -> %d (capacity=%d), "
               "verify=%d, found=%d/%d, badval=%d\n",
               k, before, t.buckets_n, htab_bucket_cap(), rc, got, NKEYS, badval);
        assert(rc == 0);
        assert(got == NKEYS);
        assert(badval == 0);
        assert(t.buckets_n <= htab_bucket_cap());
    }

    printf("hashtab: %d/%d survived %d grows; key set identical after every grow\n",
           NKEYS, NKEYS, GROWS);
    return 0;
}
