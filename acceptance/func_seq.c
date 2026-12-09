/*
 * bufpool 验收样本（功能两项共用同一段取用序列）：
 *   第一项：8 块取满后再取，pool_alloc 必须返回 NULL（只有 通过/不通过 两档）。
 *   第二项：已经取走的 8 个块、每块 BLK 字节，整块比对，一个字节都不能被改动。
 *
 * 同一段序列在同一个池上跑两遍（第二遍先 pool_init 复位），
 * 两次的绝对块地址序列必须完全一致；脚本还会另起进程比对偏移序列。
 *
 * 输出全部为 key=value / 明确的 VERDICT 行，供 run_acceptance.sh 解析。
 * 退出码：所有功能判定通过为 0，否则为 1。
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "bufpool.h"

/* 块内每个字节的确定性图案：块号 + 字节位置共同决定，任何一字节被踩都能发现。 */
static unsigned char expected_byte(int b, int j) {
    return (unsigned char)(0x5Au ^ (unsigned char)(b * 0x11)
                         ^ (unsigned char)(j * 0x13)
                         ^ (unsigned char)(j >> 2)
                         ^ (unsigned char)(b << 3));
}

typedef struct {
    void *addr[NBLK];
    unsigned long off[NBLK];
    void *extra;
    int extra_null;
    unsigned long mismatch_bytes;
    int mismatch_blocks;
    unsigned long fingerprint;
    int fatal;
} seq_result;

static void run_sequence(pool_t *p, int run_id, seq_result *r) {
    pool_init(p); /* 第二遍在同一个池存储上复位，地址序列应当与第一遍逐一对上 */
    memset(r, 0, sizeof(*r));

    printf("FUNC_RUN_BEGIN id=%d pool=%p sizeof_pool_t=%zu\n",
           run_id, (void *)p, sizeof(*p));

    for (int b = 0; b < NBLK; b++) {
        unsigned char *blk = (unsigned char *)pool_alloc(p);
        r->addr[b] = blk;
        if (blk == NULL) {
            printf("FATAL: 第 %d 块（前 %d 块之内）分配返回 NULL\n", b + 1, b);
            r->fatal = 1;
            return;
        }
        r->off[b] = (unsigned long)(blk - p->mem);
        for (int j = 0; j < BLK; j++)
            blk[j] = expected_byte(b, j);
    }

    /* 池已满：再取一块 —— 第一项的唯一动作 */
    r->extra = pool_alloc(p);
    r->extra_null = (r->extra == NULL);

    /* 第二项：8 个已取走块整块比对（512 字节） */
    for (int b = 0; b < NBLK; b++) {
        unsigned char *blk = (unsigned char *)r->addr[b];
        int block_bad = 0;
        for (int j = 0; j < BLK; j++) {
            unsigned char want = expected_byte(b, j);
            r->fingerprint = r->fingerprint * 131u + blk[j];
            if (blk[j] != want) {
                r->mismatch_bytes++;
                block_bad = 1;
                if (r->mismatch_bytes <= 8)
                    printf("MISMATCH block=%d byte=%d got=0x%02x want=0x%02x\n",
                           b, j, blk[j], want);
            }
        }
        if (block_bad)
            r->mismatch_blocks++;
    }

    printf("ADDRSEQ_ABS=");
    for (int b = 0; b < NBLK; b++)
        printf("%s%p", b == 0 ? "" : ",", r->addr[b]);
    printf("\n");
    printf("ADDRSEQ_OFF=");
    for (int b = 0; b < NBLK; b++)
        printf("%s%lu", b == 0 ? "" : ",", r->off[b]);
    printf("\n");
    printf("EXTRA_PTR=%p EXTRA_NULL=%d n=%d\n", r->extra, r->extra_null, p->n);
    printf("PATTERN_BYTES_CHECKED=%d MISMATCH_BYTES=%lu MISMATCH_BLOCKS=%d "
           "FINGERPRINT=%016lx\n",
           NBLK * BLK, r->mismatch_bytes, r->mismatch_blocks, r->fingerprint);
    printf("FUNC_RUN_END id=%d\n", run_id);
}

/* 附加不变量：释放后再取应拿回同一块，且不影响其它块。 */
static int free_realloc_check(void) {
    pool_t p;
    pool_init(&p);
    void *a[NBLK];
    for (int i = 0; i < NBLK; i++) {
        a[i] = pool_alloc(&p);
        if (!a[i]) { printf("FREECHECK=FAIL alloc\n"); return 0; }
        memset(a[i], 0x77, BLK);
    }
    void *victim = a[3];
    pool_free(&p, victim);
    void *again = pool_alloc(&p);
    int ok = (again == victim);
    /* 其余 7 块的 0x77 图案必须还在 */
    for (int i = 0; i < NBLK; i++) {
        if (i == 3) continue;
        unsigned char *b = (unsigned char *)a[i];
        for (int j = 0; j < BLK; j++)
            if (b[j] != 0x77) { ok = 0; printf("FREECHECK corrupt block %d\n", i); }
    }
    if (again) memset(again, 0x77, BLK);
    printf("FREECHECK_REALLOC_SAME_ADDR=%d FREECHECK_VERDICT=%s\n",
           again == victim, ok ? "PASS" : "FAIL");
    return ok;
}

int main(void) {
    pool_t p;
    seq_result r1, r2;

    run_sequence(&p, 1, &r1);
    if (r1.fatal) {
        printf("ITEM1_VERDICT=FAIL\nITEM2_VERDICT=FAIL\nDET_VERDICT=FAIL\n");
        return 1;
    }
    run_sequence(&p, 2, &r2);
    if (r2.fatal) {
        printf("ITEM1_VERDICT=FAIL\nITEM2_VERDICT=FAIL\nDET_VERDICT=FAIL\n");
        return 1;
    }

    int abs_match = 1, off_match = 1;
    for (int b = 0; b < NBLK; b++) {
        if (r1.addr[b] != r2.addr[b]) abs_match = 0;
        if (r1.off[b] != r2.off[b]) off_match = 0;
    }
    int extra_match = r1.extra_null && r2.extra_null;
    int fp_match = (r1.fingerprint == r2.fingerprint);

    int item1 = r1.extra_null && r2.extra_null;
    int item2 = (r1.mismatch_bytes == 0 && r2.mismatch_bytes == 0 &&
                 r1.mismatch_blocks == 0 && r2.mismatch_blocks == 0);
    int det = abs_match && off_match && extra_match && fp_match;
    int freeok = free_realloc_check();

    printf("DET_INPROC_ABS_ADDR_MATCH=%d\n", abs_match);
    printf("DET_INPROC_OFF_MATCH=%d\n", off_match);
    printf("DET_EXTRA_NULL_MATCH=%d\n", extra_match);
    printf("DET_FINGERPRINT_MATCH=%d\n", fp_match);
    printf("FREECHECK_OK=%d\n", freeok);
    printf("ITEM1_VERDICT=%s\n", item1 ? "PASS" : "FAIL");
    printf("ITEM2_VERDICT=%s\n", item2 ? "PASS" : "FAIL");
    printf("DET_VERDICT=%s\n", det ? "PASS" : "FAIL");

    return (item1 && item2 && det && freeok) ? 0 : 1;
}
