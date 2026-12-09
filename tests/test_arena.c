#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "arena.h"

/* 同尺寸 C 类型的自然对齐（arena 最小补位粒度为 4），必须与 arena 内部规则一致 */
static size_t natural_align(size_t n) {
    size_t a = 1;
    while ((a << 1) <= n && a < 16) a <<= 1;
    return a < 4 ? 4 : a;
}

/* 固定的混合大小请求序列：奇数字节与 8 字节类型交替，专打偏移推歪 */
static const size_t SIZES[] = {
    3, 8, 8, 1, 4, 2, 16, 7, 3, 8, 5, 8, 1, 16, 2, 4,
    8, 3, 6, 8, 9, 4, 8, 11, 1, 8, 16, 2, 7, 8, 3, 4
};
#define NREQ (sizeof(SIZES) / sizeof(SIZES[0]))

static void run_sequence(arena_t *a, size_t *offsets, size_t *addrs) {
    for (size_t i = 0; i < NREQ; i++) {
        unsigned char *p = arena_alloc(a, SIZES[i]);
        assert(p != NULL);
        offsets[i] = (size_t)(p - a->base);
        addrs[i] = (size_t)p;

        size_t want = natural_align(SIZES[i]);
        /* 逐个检查地址模数：合格率必须 100% */
        assert((size_t)p % want == 0);
        assert(offsets[i] % want == 0);

        /* 按对齐类型实际写入并回读，UBSan/ASan 会现场抓不对齐写 */
        memset(p, (int)(0x30 + i), SIZES[i]);
        if (SIZES[i] == 8) {
            double *d = (void *)p;
            *d = 3.141592653589793238 + (double)i;
            double back;
            memcpy(&back, d, sizeof back);
            assert(back == *d);
            uint64_t *u = (void *)p;
            *u = 0x1122334455667788ull ^ i;
            uint64_t back64;
            memcpy(&back64, u, sizeof back64);
            assert(back64 == *u);
        }
    }
}

int main(void) {
    static unsigned char mem[4096];
    arena_t a;
    arena_init(&a, mem, sizeof mem);

    /* 复现原始缺陷路径：先 3 字节，再 double 和 8 字节整数 */
    char *s = arena_alloc(&a, 3);
    assert(s);
    strcpy(s, "abc");
    double *d = arena_alloc(&a, sizeof(double));
    unsigned long long *u = arena_alloc(&a, sizeof(unsigned long long));
    assert(d && u);
    *d = 3.14159265358979;
    *u = 0x1122334455667788ull;
    assert((size_t)d % 8 == 0);
    assert((size_t)u % 8 == 0);
    printf("arena: d=%p u=%p d%%8=%d u%%8=%d used=%zu\n",
           (void *)d, (void *)u, (int)((size_t)d % 8),
           (int)((size_t)u % 8), arena_used(&a));

    /* 第一段：混合类型全量分配，逐个模数验对齐 + 回读 */
    size_t off1[NREQ], addr1[NREQ];
    run_sequence(&a, off1, addr1);

    /* 第二段：同一组分大小交替请求重跑，偏移序列必须完全一致 */
    arena_t a2;
    static unsigned char mem2[4096];
    arena_init(&a2, mem2, sizeof mem2);
    (void)arena_alloc(&a2, 3); /* 与第一个 arena 相同的前缀 */
    double *d2 = arena_alloc(&a2, sizeof(double));
    unsigned long long *u2 = arena_alloc(&a2, sizeof(unsigned long long));
    assert(d2 && u2);
    size_t off2[NREQ], addr2[NREQ];
    run_sequence(&a2, off2, addr2);

    for (size_t i = 0; i < NREQ; i++) {
        if (off1[i] != off2[i]) {
            printf("arena: MISMATCH req %zu size %zu off %zu vs %zu\n",
                   i, SIZES[i], off1[i], off2[i]);
            return 1;
        }
    }
    assert(arena_used(&a) == arena_used(&a2));

    /* 耗尽：池满后必须返回 NULL，而不是越界写 */
    arena_t tiny;
    static unsigned char small[64];
    arena_init(&tiny, small, sizeof small);
    int got_null = 0;
    for (int i = 0; i < 64; i++) {
        if (arena_alloc(&tiny, 8) == NULL) { got_null = 1; break; }
    }
    assert(got_null);

    printf("arena: %zu mixed allocs, all aligned, offsets deterministic, used=%zu PASS\n",
           NREQ, arena_used(&a));
    return 0;
}
