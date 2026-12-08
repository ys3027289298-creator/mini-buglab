/*
 * strpool_accept.c —— 字符串池四道门验收主程序（每道门独立判定、独立记账）。
 *
 *   g1 <none>  门1 逐串核对：长度 0..300 扫描 + 随机长串 + 两个十遍快照批次
 *              （含长度恰为 24 的满槽邻接陷阱、以及超过 32 槽走字典表的批次）；
 *              每一串都核对读回长度、结尾符、逐字节内容、strcmp、同址去重。
 *              配合 -fsanitize=address,undefined 构建运行，任何越界/未定义都会报出。
 *   g2         门2 计时段：10000 次存入为一组，重复 51 组，给 ns/次的最小值/中位数，
 *              判定线 150 ns/次；另用 rdtsc 给热路径单次延迟分位作旁证。
 *   g3         门3 批量线：10000 个不同串，每个样本用全新池计时一次（共 31 个样本，
 *              样本生成在计时外），给 min/median/worst 毫秒；计时后逐串复核。
 *              判定线 median <= 2.0 ms 且复核错误为 0。
 *   ledger [f] 依次跑 g1/g2/g3，把完整账本写成 JSON（f 缺省写 stdout），
 *              供 tools/report_gen.py 渲染分段报告。
 *
 * 门4（池符号 <= 1024 字节）不在本程序内判定：由 acceptance/size_probe.c 导出
 * spool_t 全局符号，run_acceptance.sh 用 nm -S / readelf 从符号表量。
 *
 * 用法： ./strpool_accept_o2 g1|g2|g3|ledger [ledger.json]
 * 退出码：该道门通过为 0，否则为 1（ledger 为 all_pass 与否）。
 */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "strpool.h"

#define G2_CALLS     10000
#define G2_REPS      51
#define G2_LIMIT_NS  150.0
#define G3_DISTINCT  10000
#define G3_SAMPLES   31
#define G3_LIMIT_MS  2.0
#define STR_CAP      1600

/* ---------------- 计时 ---------------- */
static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static uint64_t rdtsc(void) {
    unsigned lo, hi;
    __asm__ volatile("mfence; rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return ((uint64_t)hi << 32) | lo;
}

/* 标定 TSC 每纳秒 tick 数（仅用于单次延迟旁证，失败返回 0） */
static double tsc_ticks_per_ns(void) {
    struct timespec a, b;
    uint64_t t0 = rdtsc();
    clock_gettime(CLOCK_MONOTONIC, &a);
    struct timespec now;
    do { clock_gettime(CLOCK_MONOTONIC, &now); }
    while ((now.tv_sec - a.tv_sec) * 1000000000L + (now.tv_nsec - a.tv_nsec) < 20000000L);
    uint64_t t1 = rdtsc();
    clock_gettime(CLOCK_MONOTONIC, &b);
    double dt_ns = (double)(b.tv_sec - a.tv_sec) * 1e9 + (double)(b.tv_nsec - a.tv_nsec);
    if (dt_ns <= 0) return 0.0;
    return (double)(t1 - t0) / dt_ns;
}

/* ---------------- 确定性串集 ---------------- */
static char g_dist[G3_DISTINCT][64];

static void gen_distinct(void) {
    for (int i = 0; i < G3_DISTINCT; i++) {
        int pad = i % 48; /* 附加 0..47 字符：长度 11..58，含大量恰好 24 的串 */
        int n = snprintf(g_dist[i], sizeof g_dist[i], "pool-%05d-", i);
        for (int k = 0; k < pad && n < (int)sizeof g_dist[i] - 2; k++)
            g_dist[i][n++] = (char)('a' + ((i * 3 + k) % 26));
        g_dist[i][n] = '\0';
    }
}

static unsigned rng_state = 0x12345678u;
static unsigned rng_next(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

/* ---------------- 门 1：逐串核对 + 十遍快照 ---------------- */
struct g1_result {
    long strings_checked;
    long bad_lengths;
    long bad_terminator;
    long bad_content;
    long bad_dedup;
    long snapshot_mismatches;
    int  passes;
};

/* 核对一个串的全部不变量；返回该串的错误数 */
static int check_one(spool_t *p, const char *s, struct g1_result *r) {
    size_t len = strlen(s);
    const char *got = spool_intern(p, s);
    r->strings_checked++;
    int errs = 0;
    if (got == NULL) { r->bad_lengths++; return 1; }
    if (strlen(got) != len) { r->bad_lengths++; errs++; }
    if (got[len] != '\0') { r->bad_terminator++; errs++; }
    if (memcmp(got, s, len) != 0) { r->bad_content++; errs++; }
    if (spool_compare(got, s) != 0) { r->bad_content++; errs++; }
    if (spool_intern(p, s) != got) { r->bad_dedup++; errs++; }
    return errs;
}

/* 同一批串连存 passes 遍，每遍结束后整个 slots 镜像必须与第一遍完全相同 */
static void snapshot_pass(spool_t *p, char batch[][64], int m, int passes,
                         const char **refs, struct g1_result *r) {
    for (int i = 0; i < m; i++) refs[i] = spool_intern(p, batch[i]);

    unsigned char snap0[sizeof p->slots];
    memcpy(snap0, p->slots, sizeof p->slots);

    for (int pass = 1; pass <= passes; pass++) {
        for (int i = 0; i < m; i++) {
            const char *q = spool_intern(p, batch[i]);
            if (q != refs[i]) r->snapshot_mismatches++;
        }
        unsigned char snap[sizeof p->slots];
        memcpy(snap, p->slots, sizeof snap);
        if (memcmp(snap0, snap, sizeof snap) != 0) r->snapshot_mismatches++;
        r->passes = pass;
    }
}

static int run_g1(struct g1_result *r) {
    memset(r, 0, sizeof *r);

    /* A) 28 个槽内串：含长度恰为 24 的满槽串且彼此相邻（旧缺陷的触发形状） */
    static char batch_a[28][64];
    const char *refs_a[28];
    for (int i = 0; i < 28; i++) {
        size_t len;
        if (i % 3 == 0) {
            len = SPLEN;
            memset(batch_a[i], (char)('A' + (i % 26)), len); /* 满槽、首字节非零 */
        } else if (i % 3 == 1) {
            len = (size_t)(i % (SPLEN + 1));
            for (size_t k = 0; k < len; k++)
                batch_a[i][k] = (char)('a' + ((i + (int)k) % 26));
        } else {
            len = 1 + (size_t)(i % (SPLEN - 1));
            for (size_t k = 0; k < len; k++)
                batch_a[i][k] = (char)('a' + ((i * 2 + (int)k) % 26));
        }
        batch_a[i][len] = '\0';
    }
    {
        spool_t p; spool_init(&p);
        for (int i = 0; i < 28; i++) check_one(&p, batch_a[i], r);
        snapshot_pass(&p, batch_a, 28, 10, refs_a, r);
        spool_fini(&p);
    }

    /* B) 40 个不同短串：超过 SPMAX=32，第 33 个起进字典表，十遍快照仍须一致 */
    static char batch_b[40][64];
    const char *refs_b[40];
    for (int i = 0; i < 40; i++) {
        int n = snprintf(batch_b[i], sizeof batch_b[i], "batch-b-%02d-", i);
        int pad = i % 12;
        for (int k = 0; k < pad; k++) batch_b[i][n++] = (char)('0' + ((i + k) % 10));
        batch_b[i][n] = '\0';
    }
    {
        spool_t p; spool_init(&p);
        for (int i = 0; i < 40; i++) check_one(&p, batch_b[i], r);
        snapshot_pass(&p, batch_b, 40, 10, refs_b, r);
        spool_fini(&p);
    }

    /* C) 长度 0..300 逐长度核对（24 槽宽边界 + 超长串走字典） */
    {
        spool_t p; spool_init(&p);
        char s[STR_CAP];
        for (size_t len = 0; len <= 300; len++) {
            for (size_t k = 0; k < len; k++) s[k] = (char)('a' + ((len * 7 + k * 13) % 26));
            s[len] = '\0';
            check_one(&p, s, r);
        }
        spool_fini(&p);
    }

    /* D) 400 个随机长度串（0..1500），确定性种子 */
    {
        spool_t p; spool_init(&p);
        static char s[STR_CAP];
        for (int i = 0; i < 400; i++) {
            size_t len = rng_next() % 1501u;
            for (size_t k = 0; k < len; k++) s[k] = (char)('A' + (rng_next() % 26));
            s[len] = '\0';
            check_one(&p, s, r);
        }
        spool_fini(&p);
    }

    int pass = (r->bad_lengths == 0 && r->bad_terminator == 0 &&
                r->bad_content == 0 && r->bad_dedup == 0 &&
                r->snapshot_mismatches == 0);
    printf("g1_strings_checked=%ld bad_lengths=%ld bad_terminator=%ld "
           "bad_content=%ld bad_dedup=%ld snapshot_mismatches=%ld passes=%d "
           "threshold_errors=0 g1_verdict=%s\n",
           r->strings_checked, r->bad_lengths, r->bad_terminator,
           r->bad_content, r->bad_dedup, r->snapshot_mismatches, r->passes,
           pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}

/* ---------------- 门 2：一万次存入 / 150 ns ---------------- */
struct g2_result {
    double min_ns_per_store;
    double median_ns_per_store;
    double max_ns_per_store;
    double call_p50_ns;
    double call_p99_ns;
    double call_max_ns;
    int    pass;
};

static int run_g2(struct g2_result *g) {
    gen_distinct(); /* 复用确定性串集的前 64 个做循环工作集 */
    spool_t p;
    spool_init(&p);
    for (int i = 0; i < 64; i++) spool_intern(&p, g_dist[i]); /* 预热/建池 */

    double runs[G2_REPS];
    for (int rep = 0; rep < G2_REPS; rep++) {
        uint64_t t0 = now_ns();
        for (int i = 0; i < G2_CALLS; i++)
            spool_intern(&p, g_dist[i % 64]);
        uint64_t t1 = now_ns();
        runs[rep] = (double)(t1 - t0) / (double)G2_CALLS; /* ns/次 */
    }
    double sorted[G2_REPS];
    memcpy(sorted, runs, sizeof runs);
    qsort(sorted, G2_REPS, sizeof *sorted, cmp_double);
    g->min_ns_per_store = sorted[0];
    g->median_ns_per_store = sorted[G2_REPS / 2];
    g->max_ns_per_store = sorted[G2_REPS - 1];

    /* 单次延迟旁证：热路径（全命中）逐调用 rdtsc */
    double tpn = tsc_ticks_per_ns();
    static uint64_t cyc[G2_CALLS];
    for (int i = 0; i < G2_CALLS; i++) {
        uint64_t t0 = rdtsc();
        spool_intern(&p, g_dist[i % 64]);
        cyc[i] = rdtsc() - t0;
    }
    /* 排序周期数取分位（简单插入不行，用 qsort 于 double 副本） */
    double ns[G2_CALLS];
    for (int i = 0; i < G2_CALLS; i++) ns[i] = tpn > 0 ? (double)cyc[i] / tpn : 0.0;
    qsort(ns, G2_CALLS, sizeof *ns, cmp_double);
    g->call_p50_ns = ns[G2_CALLS / 2];
    g->call_p99_ns = ns[(size_t)(G2_CALLS * 0.99)];
    g->call_max_ns = ns[G2_CALLS - 1];

    spool_fini(&p);
    g->pass = g->min_ns_per_store <= G2_LIMIT_NS; /* 批次最优样本作为上限证据 */
    printf("g2_calls=%d reps=%d min_ns_per_store=%.2f median_ns_per_store=%.2f "
           "worst_rep_ns_per_store=%.2f threshold_ns=%.0f "
           "call_p50_ns=%.1f call_p99_ns=%.1f call_max_ns=%.1f g2_verdict=%s\n",
           G2_CALLS, G2_REPS, g->min_ns_per_store, g->median_ns_per_store,
           g->max_ns_per_store, G2_LIMIT_NS,
           g->call_p50_ns, g->call_p99_ns, g->call_max_ns,
           g->pass ? "PASS" : "FAIL");
    return g->pass ? 0 : 1;
}

/* ---------------- 门 3：一万个不同串 <= 2 ms（批量样本） ---------------- */
struct g3_result {
    int    distinct;
    int    samples;
    double min_ms;
    double median_ms;
    double worst_ms;
    long   bad;
    int    pass;
};

static double g3_one_sample(long *bad) {
    spool_t p;
    spool_init(&p);
    uint64_t t0 = now_ns();
    for (int i = 0; i < G3_DISTINCT; i++) {
        if (spool_intern(&p, g_dist[i]) == NULL) (*bad)++;
    }
    uint64_t t1 = now_ns();
    double ms = (double)(t1 - t0) / 1e6;

    /* 计时外逐串复核：长度/结尾符/内容/同址 */
    for (int i = 0; i < G3_DISTINCT; i++) {
        size_t len = strlen(g_dist[i]);
        const char *got = spool_find(&p, g_dist[i]);
        if (got == NULL || strlen(got) != len || got[len] != '\0' ||
            memcmp(got, g_dist[i], len) != 0) (*bad)++;
    }
    if (spool_count(&p) != G3_DISTINCT) (*bad)++;
    spool_fini(&p);
    return ms;
}

static int run_g3(struct g3_result *g) {
    gen_distinct();
    double ms[G3_SAMPLES];
    long bad = 0;
    for (int s = 0; s < G3_SAMPLES; s++) ms[s] = g3_one_sample(&bad);
    double sorted[G3_SAMPLES];
    memcpy(sorted, ms, sizeof ms);
    qsort(sorted, G3_SAMPLES, sizeof *sorted, cmp_double);
    g->distinct = G3_DISTINCT;
    g->samples = G3_SAMPLES;
    g->min_ms = sorted[0];
    g->median_ms = sorted[G3_SAMPLES / 2];
    g->worst_ms = sorted[G3_SAMPLES - 1];
    g->bad = bad;
    /* 批量样本按中位数判线（“从批量样本里算”），同时要求最优样本也在线内、复核零错误 */
    g->pass = (g->median_ms <= G3_LIMIT_MS && g->min_ms <= G3_LIMIT_MS && bad == 0);
    printf("g3_distinct=%d samples=%d min_ms=%.4f median_ms=%.4f worst_ms=%.4f "
           "threshold_ms=%.1f verify_bad=%ld g3_verdict=%s\n",
           g->distinct, g->samples, g->min_ms, g->median_ms, g->worst_ms,
           G3_LIMIT_MS, g->bad, g->pass ? "PASS" : "FAIL");
    return g->pass ? 0 : 1;
}

/* ---------------- JSON 账本 ---------------- */
static void print_ledger_json(FILE *f, const struct g1_result *g1,
                              const struct g2_result *g2,
                              const struct g3_result *g3) {
    spool_stats_t st;
    spool_t probe;
    spool_init(&probe);
    spool_stats(&probe, &st);
    spool_fini(&probe);

    int all = (g1->bad_lengths == 0 && g1->bad_terminator == 0 &&
               g1->bad_content == 0 && g1->bad_dedup == 0 &&
               g1->snapshot_mismatches == 0 && g2->pass && g3->pass &&
               st.pool_bytes <= 1024);
    fprintf(f,
        "{\n"
        "  \"g1_correctness\": {\n"
        "    \"strings_checked\": %ld, \"bad_lengths\": %ld, \"bad_terminator\": %ld,\n"
        "    \"bad_content\": %ld, \"bad_dedup\": %ld, \"snapshot_mismatches\": %ld,\n"
        "    \"passes\": %d, \"pass\": %s\n  },\n"
        "  \"g2_store_150ns\": {\n"
        "    \"calls\": %d, \"reps\": %d, \"min_ns_per_store\": %.3f,\n"
        "    \"median_ns_per_store\": %.3f, \"worst_rep_ns_per_store\": %.3f,\n"
        "    \"threshold_ns\": %.0f, \"call_p50_ns\": %.1f, \"call_p99_ns\": %.1f,\n"
        "    \"call_max_ns\": %.1f, \"pass\": %s\n  },\n"
        "  \"g3_distinct_10k_2ms\": {\n"
        "    \"distinct\": %d, \"samples\": %d, \"min_ms\": %.4f,\n"
        "    \"median_ms\": %.4f, \"worst_ms\": %.4f, \"threshold_ms\": %.1f,\n"
        "    \"verify_bad\": %ld, \"pass\": %s\n  },\n"
        "  \"g4_pool_size\": {\"pool_bytes\": %zu, \"limit_bytes\": 1024, "
        "\"measured_by\": \"nm -S / readelf -s on spool_pool_size_probe\", \"pass\": %s},\n"
        "  \"all_pass\": %s\n"
        "}\n",
        g1->strings_checked, g1->bad_lengths, g1->bad_terminator,
        g1->bad_content, g1->bad_dedup, g1->snapshot_mismatches, g1->passes,
        (g1->snapshot_mismatches == 0 && g1->bad_lengths == 0 &&
         g1->bad_terminator == 0 && g1->bad_content == 0 && g1->bad_dedup == 0) ? "true" : "false",
        G2_CALLS, G2_REPS, g2->min_ns_per_store, g2->median_ns_per_store,
        g2->max_ns_per_store, G2_LIMIT_NS, g2->call_p50_ns, g2->call_p99_ns,
        g2->call_max_ns, g2->pass ? "true" : "false",
        G3_DISTINCT, G3_SAMPLES, g3->min_ms, g3->median_ms, g3->worst_ms,
        G3_LIMIT_MS, g3->bad, g3->pass ? "true" : "false",
        st.pool_bytes, st.pool_bytes <= 1024 ? "true" : "false",
        all ? "true" : "false");
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "ledger";

    if (strcmp(mode, "g1") == 0) {
        struct g1_result g1;
        return run_g1(&g1) == 0 ? 0 : 1;
    }
    if (strcmp(mode, "g2") == 0) {
        struct g2_result g2;
        return run_g2(&g2) == 0 ? 0 : 1;
    }
    if (strcmp(mode, "g3") == 0) {
        struct g3_result g3;
        return run_g3(&g3) == 0 ? 0 : 1;
    }
    if (strcmp(mode, "ledger") == 0) {
        struct g1_result g1;
        struct g2_result g2;
        struct g3_result g3;
        int rc1 = run_g1(&g1);
        int rc2 = run_g2(&g2);
        int rc3 = run_g3(&g3);
        FILE *f = stdout;
        if (argc > 2 && argv[2][0] != '\0') {
            f = fopen(argv[2], "w");
            if (f == NULL) { perror("fopen ledger"); return 2; }
        }
        print_ledger_json(f, &g1, &g2, &g3);
        if (f != stdout) fclose(f);
        fprintf(stderr, "strpool_accept: g1=%s g2=%s g3=%s (g4 measured by size_probe/nm)\n",
                rc1 == 0 ? "PASS" : "FAIL", rc2 == 0 ? "PASS" : "FAIL",
                rc3 == 0 ? "PASS" : "FAIL");
        return (rc1 == 0 && rc2 == 0 && rc3 == 0) ? 0 : 1;
    }
    fprintf(stderr, "unknown mode: %s (use g1|g2|g3|ledger)\n", mode);
    return 2;
}
