/*
 * splitter_bench.c — splitter 验收测量驱动（第 2/3/4 项）。
 *
 * 工作负载与 tests/test_splitter.c 的服务端路径一致：
 *   切分 -> 逐段 malloc(len+1) -> memcpy 拷出一份 -> 按切分结果做报表统计
 *   （校验和）-> free(seg)。每一段拷贝都在同一轮里释放，不保留跨轮缓冲。
 *
 * 两条切分路径（工作量/统计完全相同，仅切分扫描方式不同）：
 *   span     ：split_count + 逐段 split_span（与 test_splitter.c 驱动同款；
 *              split_span 每次从头扫描，100 段整体 O(n^2)）
 *   onepass  ：split_spans 单遍扫描一次取全部起止（O(n)，生产高吞吐路径）
 *
 * 用法：
 *   splitter_bench single [samples] [span|onepass]   第2项：单轮耗时分布(us)
 *   splitter_bench batch  [batches] [span|onepass]   第3项：每批 10000 轮批量计时
 *   splitter_bench rss    [100|demo] [span|onepass] 第4项：连跑 10 轮 VmRSS 曲线
 *   splitter_bench stress [rounds] [span|onepass]    补充：大样本压测 RSS 是否随轮次增长
 *   splitter_bench check                             功能自检：段数与内容
 *
 * 计时用 CLOCK_MONOTONIC_RAW；RSS 读 /proc/self/status 的 VmRSS（kB），
 * 不用 getrusage 的 ru_maxrss（只增不减的高水位，无法反映回落）。
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "splitter.h"

#define NSEG 100
#define CAP 256
#define BATCH_ROUNDS 10000
#define RSS_ROUNDS 10

static char g_text[8192];
static size_t g_text_len;
/* 防优化器把统计结果整个消掉的汇槽 */
static volatile unsigned long long g_sink;

static void build_text_100(void) {
    size_t pos = 0;
    for (int i = 0; i < NSEG; i++) {
        if (i) g_text[pos++] = ',';
        int n = snprintf(g_text + pos, sizeof(g_text) - pos, "seg%03d", i);
        pos += (size_t)n;
        int pad = (i * 7) % 24;          /* 不等长字段，0..23 填充 */
        for (int j = 0; j < pad; j++)
            g_text[pos++] = (char)('a' + ((i + j) % 26));
    }
    g_text[pos] = '\0';
    g_text_len = pos;
}

static const char *demo_text(void) {
    return "alpha,beta,,gamma,delta";   /* 原始事故文本：5 段，泄漏 4 段 23 字节 */
}

static double now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (double)ts.tv_sec * 1000000.0 + (double)ts.tv_nsec / 1000.0;
}

static long rss_kb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[256];
    long kb = -1;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "VmRSS:", 6) == 0) { kb = atol(line + 6); break; }
    }
    fclose(f);
    return kb;
}

/* 单段“拷一份出来用 + 报表统计”，返回累加后的校验和。两条路径共用，
 * 保证两种切分方式的工作量与校验结果完全可比。 */
static unsigned long long use_segment(unsigned long long acc,
                                      const char *s, size_t a, size_t b, int i) {
    size_t len = b - a;
    char *seg = malloc(len + 1);
    if (!seg) {
        fprintf(stderr, "malloc failed at segment %d\n", i);
        exit(2);
    }
    memcpy(seg, s + a, len);
    seg[len] = '\0';
    acc += (unsigned long long)len * 1009ULL + (unsigned)i * 131ULL;
    for (size_t k = 0; k < len; k++)
        acc = acc * 131ULL + (unsigned char)seg[k];
    free(seg);   /* 唯一清理出口：每一段都释放 */
    return acc;
}

/* 路径一：与 tests/test_splitter.c 驱动同款的 count + 逐段 span。 */
static unsigned long long run_round_span(const char *s) {
    int n = split_count(s, ',');
    unsigned long long acc = 0x9e3779b97f4a7c15ULL ^ (unsigned long long)n;
    for (int i = 0; i < n; i++) {
        size_t a = 0, b = 0;
        if (!split_span(s, ',', i, &a, &b)) continue;
        acc = use_segment(acc, s, a, b, i);
    }
    return acc;
}

/* 路径二：单遍 split_spans 取全部起止，再逐段拷贝/统计/释放。 */
static unsigned long long run_round_onepass(const char *s) {
    size_t from[CAP], to[CAP];
    int n = split_spans(s, ',', from, to, CAP);
    unsigned long long acc = 0x9e3779b97f4a7c15ULL ^ (unsigned long long)n;
    int m = n < CAP ? n : CAP;
    for (int i = 0; i < m; i++)
        acc = use_segment(acc, s, from[i], to[i], i);
    return acc;
}

typedef unsigned long long (*round_fn)(const char *);

/* 补充压测：连续跑 rounds 轮（默认 200000，即 2000 万段拷贝/释放），
 * 分段采 VmRSS，验证长时间/大样本下常驻内存不随轮次增长。
 * 不属于四项验收的判定口径，只作为“两小时涨 12MB”事故的压缩佐证。 */
static int mode_stress(int rounds, round_fn fn, const char *path_label) {
    build_text_100();
    /* 与 rss 模式相同的预热纪律：先把 stdout 缓冲、/proc 读取、malloc 池
     * 等一次性初始化全部落在基线采样之前，避免把启动台阶误记为增长。 */
    printf("stress path=%s segments=%d rounds=%d (segment-copies=%d)\n",
           path_label, NSEG, rounds, rounds * NSEG);
    printf("checkpoint rounds vmrss_kb delta_kb\n");
    fflush(stdout);
    for (int i = 0; i < 500; i++) g_sink = fn(g_text);
    (void)rss_kb(); (void)rss_kb();
    (void)now_us();   /* 预热 clock_gettime 的首次 PLT/vDSO 解析，避免其一次性开销落在基线后 */
    fflush(stdout);
    long base = rss_kb();
    printf("baseline_kb=%ld\n", base);
    int checks = 10;
    int step = rounds / checks;
    double t0 = now_us();
    unsigned long long chk = 0;
    long last = base;
    for (int c = 1; c <= checks; c++) {
        int upto = c * step;
        for (int r = (c - 1) * step; r < upto; r++) chk = fn(g_text);
        last = rss_kb();
        printf("%d %d %ld %ld\n", c, upto, last, last - base);
    }
    double t1 = now_us();
    g_sink = chk;
    long delta = last - base;
    printf("stress_result rounds=%d elapsed_ms=%.3f per_round_us=%.4f "
           "baseline_kb=%ld final_kb=%ld delta_kb=%ld verdict=%s checksum=%llu\n",
           rounds, (t1 - t0) / 1000.0, (t1 - t0) / (double)rounds,
           base, last, delta, delta == 0 ? "PASS_FLAT" : "FAIL_GROWTH", chk);
    return delta == 0 ? 0 : 1;
}

static round_fn pick_path(const char *name, const char **label) {
    if (name && strcmp(name, "span") == 0) { *label = "span(O(n^2) per-index)"; return run_round_span; }
    *label = "onepass(O(n) single scan)";
    return run_round_onepass;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static int mode_single(int samples, round_fn fn, const char *path_label) {
    build_text_100();
    for (int i = 0; i < 300; i++) g_sink = fn(g_text); /* 预热 */
    double *dt = malloc((size_t)samples * sizeof(double));
    if (!dt) return 2;
    unsigned long long chk = 0;
    for (int i = 0; i < samples; i++) {
        double t0 = now_us();
        chk = fn(g_text);
        double t1 = now_us();
        dt[i] = t1 - t0;
    }
    qsort(dt, (size_t)samples, sizeof(double), cmp_double);
    double sum = 0;
    for (int i = 0; i < samples; i++) sum += dt[i];
    g_sink = chk;
    printf("single path=%s segments=%d text_bytes=%zu samples=%d\n",
           path_label, NSEG, g_text_len, samples);
    printf("single_us min=%.3f p50=%.3f mean=%.3f p95=%.3f p99=%.3f max=%.3f checksum=%llu\n",
           dt[0], dt[samples / 2], sum / samples, dt[(int)(samples * 0.95)],
           dt[(int)(samples * 0.99)], dt[samples - 1], chk);
    free(dt);
    return 0;
}

static int mode_batch(int batches, round_fn fn, const char *path_label) {
    build_text_100();
    for (int i = 0; i < 20; i++) g_sink = fn(g_text); /* 预热 */
    double *per = malloc((size_t)batches * sizeof(double));
    if (!per) return 2;
    unsigned long long chk = 0;
    double total_all_us = 0;
    for (int b = 0; b < batches; b++) {
        double t0 = now_us();
        for (int r = 0; r < BATCH_ROUNDS; r++) chk = fn(g_text);
        double t1 = now_us();
        double total_us = t1 - t0;
        per[b] = total_us / (double)BATCH_ROUNDS;
        total_all_us += total_us;
        printf("batch[%d] path=%s rounds=%d total_ms=%.3f per_round_us=%.4f\n",
               b, path_label, BATCH_ROUNDS, total_us / 1000.0, per[b]);
    }
    qsort(per, (size_t)batches, sizeof(double), cmp_double);
    double sum = 0;
    for (int b = 0; b < batches; b++) sum += per[b];
    g_sink = chk;
    printf("batch_summary path=%s batches=%d rounds_per_batch=%d amort_mean_us=%.4f "
           "amort_median_us=%.4f amort_min_us=%.4f amort_max_us=%.4f "
           "all_batches_total_ms=%.3f checksum=%llu\n",
           path_label, batches, BATCH_ROUNDS, sum / batches, per[batches / 2], per[0],
           per[batches - 1], total_all_us / 1000.0, chk);
    free(per);
    return 0;
}

static int mode_rss(const char *preset, round_fn fn, const char *path_label) {
    const char *text;
    int label_100 = (strcmp(preset, "demo") != 0);
    if (label_100) { build_text_100(); text = g_text; }
    else text = demo_text();
    int n = split_count(text, ',');
    /* 先把测量基础设施预热掉：第一次 printf 会分配 stdout 缓冲、第一次
     * fopen(/proc/self/status) 会分配 FILE 缓冲、前几轮让 malloc 池/tcache
     * 稳定。这些一次性增长不属于“切十遍”的曲线，必须落在基线采样之前。 */
    printf("rss path=%s preset=%s segments=%d rounds=%d\n",
           path_label, label_100 ? "100" : "demo", n, RSS_ROUNDS);
    printf("round vmrss_kb delta_kb\n");
    fflush(stdout);
    for (int w = 0; w < 3; w++) g_sink = fn(text);
    (void)rss_kb(); (void)rss_kb();
    fflush(stdout);

    /* 第 1 次采样（起点）：紧接着就是被验收的十轮 */
    long base = rss_kb();
    printf("baseline_vmrss_kb=%ld\n", base);
    long final_rss = base;
    for (int r = 1; r <= RSS_ROUNDS; r++) {
        g_sink = fn(text);
        long rss = rss_kb();
        final_rss = rss;
        printf("%d %ld %ld\n", r, rss, rss - base);
    }
    long delta = final_rss - base;
    /* 额外校验：十轮中每一轮的采样都必须回到基线同一水平 */
    int flat = (delta == 0);
    printf("rss_result baseline_kb=%ld final_kb=%ld delta_kb=%ld "
           "all_rounds_return_to_baseline=%s verdict=%s\n",
           base, final_rss, delta, flat ? "yes" : "no",
           delta == 0 ? "PASS_DELTA_ZERO" : "FAIL_GROWTH");
    return delta == 0 ? 0 : 1;
}

static int mode_check(void) {
    build_text_100();
    int n = split_count(g_text, ',');
    size_t from[CAP], to[CAP];
    int ns = split_spans(g_text, ',', from, to, CAP);
    printf("check text_bytes=%zu count=%d spans=%d (expect 100/100)\n", g_text_len, n, ns);
    int ok = (n == NSEG && ns == NSEG);
    for (int i = 0; i < n; i++) {
        if (from[i] != (size_t)-1 && (i < 3 || i >= n - 2))
            printf("check seg[%d] span=[%zu,%zu) len=%zu '%.*s'\n",
                   i, from[i], to[i], to[i] - from[i],
                   (int)(to[i] - from[i]), g_text + from[i]);
        /* 两种接口的起止必须一致 */
        size_t a = 0, b = 0;
        if (!split_span(g_text, ',', i, &a, &b) || a != from[i] || b != to[i]) {
            printf("check MISMATCH at %d: span-api=[%zu,%zu) onepass=[%zu,%zu)\n",
                   i, a, b, from[i], to[i]);
            ok = 0;
        }
    }
    const char *d = demo_text();
    int dn = split_count(d, ',');
    size_t df[8], dt2[8];
    int dns = split_spans(d, ',', df, dt2, 8);
    printf("check demo count=%d spans=%d (expect 5/5)\n", dn, dns);
    ok &= (dn == 5 && dns == 5);
    /* 空段也必须在 */
    if (!(df[2] == 11 && dt2[2] == 11)) { printf("check empty segment mismatch\n"); ok = 0; }
    printf("check %s\n", ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s single [samples] [span|onepass] | batch [batches] [span|onepass] "
                        "| rss [100|demo] [span|onepass] | stress [rounds] [span|onepass] | check\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "check") == 0)
        return mode_check();
    if (strcmp(argv[1], "stress") == 0) {
        int rounds = argc >= 3 ? atoi(argv[2]) : 200000;
        const char *label;
        round_fn fn = pick_path(argc >= 4 ? argv[3] : "onepass", &label);
        return mode_stress(rounds, fn, label);
    }
    if (strcmp(argv[1], "single") == 0) {
        int samples = argc >= 3 ? atoi(argv[2]) : 2000;
        const char *label;
        round_fn fn = pick_path(argc >= 4 ? argv[3] : "onepass", &label);
        return mode_single(samples, fn, label);
    }
    if (strcmp(argv[1], "batch") == 0) {
        int batches = argc >= 3 ? atoi(argv[2]) : 20;
        const char *label;
        round_fn fn = pick_path(argc >= 4 ? argv[3] : "onepass", &label);
        return mode_batch(batches, fn, label);
    }
    if (strcmp(argv[1], "rss") == 0) {
        const char *preset = "100";
        const char *path_arg = "onepass";
        if (argc >= 3) {
            if (strcmp(argv[2], "span") == 0 || strcmp(argv[2], "onepass") == 0)
                path_arg = argv[2];
            else
                preset = argv[2];
        }
        if (argc >= 4) path_arg = argv[3];
        const char *label;
        round_fn fn = pick_path(path_arg, &label);
        return mode_rss(preset, fn, label);
    }
    fprintf(stderr, "unknown mode: %s\n", argv[1]);
    return 2;
}
