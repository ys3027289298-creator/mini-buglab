/*
 * test_strpool.c —— 字符串池回归驱动（随 Makefile 的三种模式构建运行）。
 *
 * 原始场景：放入一个长度恰好等于槽宽 SPLEN(=24) 的串，旧实现不写结尾符，
 * strlen 读到 24（恰好等于槽宽），再 intern 同一串时 strcmp 会把相邻槽的
 * 字节算进来，偶发误判。
 *
 * 这里把症状固化成断言：
 *   1. 长度恰好 24 的串读回 strlen == 24，且 r[24] == '\0'，内容逐字节一致；
 *   2. 再次 intern 同一串返回同一地址（去重成立，比较不再越槽）；
 *   3. 长度 0..SPLEN 的逐串核对全部正确（错误计数必须为 0）；
 *   4. 同一批串连存 10 遍，每遍结束后整个 slots 镜像与第一遍逐字节相同；
 *   5. 超过 SPLEN / SPMAX 的串走字典表路径，同样带结尾符、长度正确。
 * 任一断言失败返回非零，供 `make MODE=plain|asan|tsan run` 与验收脚本使用。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "strpool.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond, label) do { \
    checks++; \
    if (!(cond)) { printf("FAIL: %s\n", label); failures++; } \
    else         { printf("ok: %s\n", label); } \
} while (0)

/* 生成确定性的长度 len 测试串：可打印字符、不含 '\0' */
static void make_string(char *buf, size_t cap, size_t len, unsigned seed) {
    for (size_t i = 0; i < len; i++) {
        unsigned x = (unsigned)(seed * 1103515245u + i * 2654435761u + 0x9e3779b9u);
        buf[i] = (char)('a' + (x % 26));
        if (buf[i] == '\0') buf[i] = 'a';
    }
    if (cap > len) buf[len] = '\0';
}

int main(void) {
    static spool_t p;
    spool_init(&p);
    printf("strpool: sizeof(spool_t)=%zu SPMAX=%d SPLEN=%d slot_bytes=%d\n",
           sizeof p, SPMAX, SPLEN, SP_SLOT_BYTES);
    printf("strpool: a=%s\n", spool_intern(&p, "alpha"));

    /* ---- 原始症状：长度正好等于槽宽的 24 个 'x' ---- */
    char buf[SPLEN + 1];
    memset(buf, 'x', SPLEN);
    buf[SPLEN] = '\0';
    const char *r = spool_intern(&p, buf);
    printf("strpool: len=%zu (expect %d)\n", strlen(r), SPLEN);
    printf("strpool: n=%d slots_used=%d count=%d\n",
           spool_count(&p), spool_slots_used(&p), spool_count(&p));
    CHECK(strlen(r) == (size_t)SPLEN, "len-24 string reads back length 24");
    CHECK(r[SPLEN] == '\0', "len-24 string has terminator at slot end");
    CHECK(memcmp(r, buf, SPLEN) == 0, "len-24 content byte-identical");
    CHECK(spool_intern(&p, buf) == r, "re-interning len-24 returns same address");
    CHECK(spool_find(&p, buf) == r, "spool_find locates len-24 string");

    /* 相邻槽放一个首字节非零的串：旧代码在比较 24 满槽时会读到它 */
    const char *neighbor = spool_intern(&p, "neighbor-slot-001");
    CHECK(neighbor != r, "neighbor string is a distinct interned entry");
    CHECK(spool_intern(&p, buf) == r, "len-24 hit stable with occupied neighbor");

    /* ---- 长度 0..SPLEN 逐串核对：错误次数必须为 0 ---- */
    int bad = 0;
    for (size_t len = 0; len <= (size_t)SPLEN; len++) {
        char s[SPLEN + 1];
        make_string(s, sizeof s, len, (unsigned)len + 1u);
        const char *got = spool_intern(&p, s);
        if (got == NULL || strlen(got) != len || got[len] != '\0' ||
            memcmp(got, s, len) != 0 || spool_compare(got, s) != 0) {
            printf("  bad length=%zu got=%p\n", len, (void *)got);
            bad++;
        }
        /* 再存一次必须同址 */
        if (spool_intern(&p, s) != got) { printf("  dedup fail length=%zu\n", len); bad++; }
    }
    CHECK(bad == 0, "every length 0..SPLEN round-trips with terminator (bad=0)");

    /* ---- 十遍连存：每遍结束后 slots 镜像必须完全相同 ---- */
    enum { M = 28 };
    char batch[M][SPLEN + 1];
    const char *refs[M];
    for (int i = 0; i < M; i++) {
        size_t len;
        if (i % 3 == 0) {
            len = SPLEN;                 /* 多个满槽串，且彼此相邻 */
            memset(batch[i], (char)('A' + (i % 26)), len);
        } else if (i % 3 == 1) {
            len = (size_t)(i % (SPLEN + 1)); /* 0..24 变化 */
            make_string(batch[i], sizeof batch[i], len, 100u + (unsigned)i);
        } else {
            len = 1 + (size_t)(i % (SPLEN - 1));
            make_string(batch[i], sizeof batch[i], len, 200u + (unsigned)i);
        }
        batch[i][len] = '\0';
        refs[i] = spool_intern(&p, batch[i]);
        CHECK(refs[i] != NULL && strlen(refs[i]) == strlen(batch[i]),
              "batch string stored correctly");
    }

    unsigned char snap0[sizeof p.slots];
    memcpy(snap0, p.slots, sizeof p.slots);
    int identity_bad = 0;
    for (int pass = 1; pass <= 10; pass++) {
        for (int i = 0; i < M; i++) {
            const char *q = spool_intern(&p, batch[i]);
            if (q != refs[i]) { identity_bad++; printf("  pass%d dup mismatch i=%d\n", pass, i); }
        }
        unsigned char snap[sizeof p.slots];
        memcpy(snap, p.slots, sizeof snap);
        if (memcmp(snap0, snap, sizeof snap) != 0) {
            identity_bad++;
            printf("  pass %d slots snapshot differs from pass 1\n", pass);
        }
    }
    CHECK(identity_bad == 0, "10 passes: slot contents identical and refs stable");
    CHECK(spool_slots_used(&p) <= SPMAX, "slot occupancy within SPMAX");

    /* ---- 字典表路径：超长串 + 超过槽数的不同串 ---- */
    int long_bad = 0;
    for (size_t len = SPLEN + 1; len <= 512; len += 7) {
        char *s = (char *)malloc(len + 1);
        if (!s) break;
        make_string(s, len + 1, len, (unsigned)len * 13u + 7u);
        const char *got = spool_intern(&p, s);
        if (got == NULL || strlen(got) != len || got[len] != '\0' ||
            memcmp(got, s, len) != 0 || spool_intern(&p, s) != got) long_bad++;
        free(s);
    }
    CHECK(long_bad == 0, "long strings (>SPLEN) via dictionary round-trip");

    spool_stats_t st;
    spool_stats(&p, &st);
    printf("strpool: stats slots=%d/%d interned=%d pool_bytes=%zu dict_bytes=%zu\n",
           st.slots_used, st.slots_total, st.interned_total,
           st.pool_bytes, st.dict_bytes);
    CHECK(st.pool_bytes <= 1024, "spool_t symbol size <= 1024 bytes");

    spool_fini(&p);
    printf("strpool: checks=%d failures=%d\n", checks, failures);
    if (failures == 0) printf("test_strpool: ALL CHECKS PASSED\n");
    return failures == 0 ? 0 : 1;
}
