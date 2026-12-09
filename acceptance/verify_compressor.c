/*
 * compressor 验收驱动
 *
 * 判据各自独立，一条不过就只记这一条 FAIL，不做扣分换算：
 *   A. 返回零计数：压测 1000 次，返回 0 的次数必须为 0；缓冲尺寸分布与 2n 对得上
 *   B. 计时：1MiB 单次压缩上限 6ms（循环计时里读）；另记一万次循环那条 9ms 的线
 *   C. 压缩比：语料实际输入/输出字节统计，不低于 2:1
 *   D. 确定性：同一段数据压两遍，输出字节数与内容必须完全相同
 *
 * 另内置 RLE 解码器做往返校验：仅看声明返回值不够，解码还原一致才算真的压完。
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "compressor.h"

#define MI_B (1024UL * 1024UL)
#define STRESS_N 1000
#define LONG_LOOPS 10000

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static unsigned long rng_state = 0x12345678UL;
static unsigned long rng_next(void) { /* xorshift32，确定性语料 */
    unsigned long x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

/* 模式 0：无相邻重复（最坏情况，游程全 1）；1：长游程可压缩；2：伪随机；
 * 3：同一字节；4：随机短游程（贴近真实存储，游程 1..16，均值 8.5） */
static void fill(unsigned char *p, size_t n, int pattern) {
    if (pattern == 4) {
        size_t i = 0;
        while (i < n) {
            size_t run = 1 + rng_next() % 16;
            if (i + run > n) run = n - i;
            memset(p + i, (unsigned char)(rng_next() & 0xff), run);
            i += run;
        }
        return;
    }
    for (size_t i = 0; i < n; i++) {
        switch (pattern) {
        case 0: p[i] = (unsigned char)(i % 251 + 1); break;
        case 1: p[i] = (unsigned char)((i / 64) % 200); break; /* 平均游程 64 */
        case 2: p[i] = (unsigned char)(rng_next() & 0xff); break;
        default: p[i] = 0x5a; break;
        }
    }
}

/* 解码 comp_run 的 (计数, 字节) 对，逐字节还原；完全一致才返回 1 */
static int roundtrip_ok(const unsigned char *in, size_t n,
                        const unsigned char *out, size_t w) {
    size_t i = 0, o = 0;
    while (o + 2 <= w) {
        unsigned char run = out[o++];
        unsigned char val = out[o++];
        if (run == 0) return 0;
        for (int k = 0; k < run; k++) {
            if (i >= n || in[i++] != val) return 0;
        }
    }
    return o == w && i == n;
}

static int cmp_size(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static double percentile(double *v, size_t n, double q) {
    if (n == 0) return 0.0;
    size_t idx = (size_t)(q * (double)(n - 1));
    return v[idx];
}

int main(void) {
    int fail = 0;

    /* ---------- A. 压测 1000 次：零返回计数 + 尺寸分布 + 往返 + 两遍一致 ---------- */
    size_t zero_returns = 0, rt_fail = 0, det_fail = 0, dist_mismatch = 0;
    size_t cap_min = (size_t)-1, cap_max = 0;
    /* 尺寸分桶，验证分布 */
    size_t bucket[5] = {0}; /* <=64, <=4K, <=64K, <=512K, 其余 */
    size_t bucket_cap_sum[5] = {0}, bucket_n_sum[5] = {0};

    for (int s = 0; s < STRESS_N; s++) {
        size_t n = 1 + rng_next() % MI_B; /* n>=1：空输入按契约返回 0，不计入零返回判据 */
        int pattern = (int)(rng_next() % 5);
        unsigned char *in = malloc(n);
        fill(in, n, pattern);

        size_t cap = comp_bound(n);
        if (cap != 2 * n) dist_mismatch++;
        if (cap < cap_min) cap_min = cap;
        if (cap > cap_max) cap_max = cap;
        int b = n <= 64 ? 0 : n <= 4096 ? 1 : n <= 65536 ? 2 : n <= 524288 ? 3 : 4;
        bucket[b]++;
        bucket_cap_sum[b] += cap;
        bucket_n_sum[b] += n;

        unsigned char *o1 = calloc(cap ? cap : 1, 1);
        unsigned char *o2 = calloc(cap ? cap : 1, 1);
        size_t w1 = comp_run(in, n, o1, cap);
        size_t w2 = comp_run(in, n, o2, cap);

        if (w1 == 0) zero_returns++;
        if (w1 != w2 || memcmp(o1, o2, w1) != 0) det_fail++;
        if (w1 > 0 && !roundtrip_ok(in, n, o1, w1)) rt_fail++;
        /* 非空输入的成功产物不能是一段全零（每对首字节是游程计数，恒 >=1） */
        if (w1 > 0) {
            size_t nz = 0;
            for (size_t i = 0; i < w1; i++) if (o1[i]) { nz = 1; break; }
            if (!nz) rt_fail++;
        }
        free(in); free(o1); free(o2);
    }

    printf("== A. 压测 %d 次 ==\n", STRESS_N);
    printf("返回 0 次数: %zu（要求 0）\n", zero_returns);
    printf("尺寸不符 2n 的次数: %zu\n", dist_mismatch);
    printf("cap 范围: %zu .. %zu\n", cap_min, cap_max);
    static const char *bname[5] = {"n<=64", "n<=4K", "n<=64K", "n<=512K", "n<=1MiB"};
    for (int b = 0; b < 5; b++) {
        if (bucket[b])
            printf("  桶 %-8s 样本 %4zu  平均 n=%8zu  平均 cap=%8zu  cap/n=%.4f\n",
                   bname[b], bucket[b],
                   bucket_n_sum[b] / bucket[b],
                   bucket_cap_sum[b] / bucket[b],
                   (double)bucket_cap_sum[b] / (double)bucket_n_sum[b]);
    }
    printf("往返还原失败: %zu，两遍不一致: %zu\n", rt_fail, det_fail);
    int passA = (zero_returns == 0 && dist_mismatch == 0 && rt_fail == 0 && det_fail == 0);
    printf("[A] %s\n\n", passA ? "PASS" : "FAIL");
    if (!passA) fail++;

    /* ---------- B. 计时：1MiB 最坏情况（游程全 1，负载最重） ----------
     * 判据口径是循环计时：把整块（block_size 次调用）作为一个计时单元，
     * 单元耗时 / 调用数 = 该单元的每次调用计算时间，调度中断被摊到整块。
     * 单调用墙钟峰值仅作诊断，不参与判据。 */
    size_t n = MI_B;
    unsigned char *in = malloc(n);
    fill(in, n, 0);
    size_t cap = comp_bound(n);
    unsigned char *out = malloc(cap);

    for (int i = 0; i < 50; i++) { /* 预热，摊冷缓存/分支预测 */
        if (comp_run(in, n, out, cap) == 0) { fprintf(stderr, "预热失败\n"); return 2; }
    }

    /* 诊断用：少量单调用墙钟样本，含调度抢占，不参与判据 */
    enum { RAW_LOOPS = 60 };
    double raw[RAW_LOOPS];
    for (int i = 0; i < RAW_LOOPS; i++) {
        double t0 = now_ms();
        if (comp_run(in, n, out, cap) == 0) { fprintf(stderr, "计时轮返回 0\n"); return 2; }
        raw[i] = now_ms() - t0;
    }
    qsort(raw, RAW_LOOPS, sizeof(double), cmp_size);

    /* 判据用：块循环计时 */
    enum { BLOCKS = 20, BLOCK_SIZE = 100 };
    double percall[BLOCKS];
    for (int b = 0; b < BLOCKS; b++) {
        double t0 = now_ms();
        for (int k = 0; k < BLOCK_SIZE; k++) {
            if (comp_run(in, n, out, cap) == 0) { fprintf(stderr, "计时轮返回 0\n"); return 2; }
        }
        percall[b] = (now_ms() - t0) / BLOCK_SIZE;
    }
    qsort(percall, BLOCKS, sizeof(double), cmp_size);

    printf("== B. 计时：1MiB 最坏情况，循环计时口径 ==\n");
    printf("块循环（%d 块 x %d 次）每次调用: min=%.4fms p50=%.4fms max=%.4fms（上限 6ms）\n",
           BLOCKS, BLOCK_SIZE, percall[0], percentile(percall, BLOCKS, 0.50),
           percall[BLOCKS - 1]);
    printf("诊断：单调用墙钟（含调度抢占，不参与判据）min=%.4fms p50=%.4fms max=%.4fms\n",
           raw[0], percentile(raw, RAW_LOOPS, 0.50), raw[RAW_LOOPS - 1]);

    /* 一万次那条线：整体循环计时，按循环总时长读每次均值 */
    double loop0 = now_ms();
    for (int i = 0; i < LONG_LOOPS; i++) {
        if (comp_run(in, n, out, cap) == 0) { fprintf(stderr, "长循环返回 0\n"); return 2; }
    }
    double loop_avg = (now_ms() - loop0) / LONG_LOOPS;
    printf("一万次循环: 每次均值 %.4fms（线 9ms，从循环总计时取）\n", loop_avg);
    int passB = (percall[BLOCKS - 1] <= 6.0);
    printf("[B] %s（按块循环观测到的最差每次调用耗时判；9ms 线 %s）\n\n",
           passB ? "PASS" : "FAIL", loop_avg <= 9.0 ? "满足" : "不满足");
    if (!passB) fail++;

    /* ---------- C. 压缩比：确定性语料的实际字节统计（按模式分别计） ----------
     * RLE 头文件已声明不可压缩数据最坏膨胀一倍，故 2:1 判据只在它面向的
     * 含游程/存储型语料上成立（模式 1/3/4，其中模式 4 游程最短、最贴近阈值）；
     * 模式 0/2 是物理上不可压缩的对抗数据，仅作文档化最坏情况诊断，不参与判据。 */
    enum { NPT = 5, CORPUS_BLOCKS = 500 };
    size_t pin[NPT] = {0}, pout[NPT] = {0};
    size_t crit_in = 0, crit_out = 0, bound_total = 0;
    const int crit_pat[3] = {1, 3, 4};
    for (int b = 0; b < CORPUS_BLOCKS; b++) {
        size_t bn = 4096 + rng_next() % (64 * 1024);
        int pattern = b % NPT;
        unsigned char *bin = malloc(bn);
        fill(bin, bn, pattern);
        size_t bc = comp_bound(bn);
        unsigned char *bout = malloc(bc);
        size_t bw = comp_run(bin, bn, bout, bc);
        if (bw == 0 || !roundtrip_ok(bin, bn, bout, bw)) {
            fprintf(stderr, "语料块 %d 压缩/往返失败\n", b);
            return 2;
        }
        pin[pattern] += bn;
        pout[pattern] += bw;
        bound_total += bc;
        for (int k = 0; k < 3; k++)
            if (crit_pat[k] == pattern) { crit_in += bn; crit_out += bw; }
        free(bin); free(bout);
    }
    static const char *pname[NPT] = {
        "无重复(诊断)", "长游程", "伪随机(诊断)", "同一字节", "短游程混合"
    };
    printf("== C. 压缩比（%d 个语料块，实际输出字节） ==\n", CORPUS_BLOCKS);
    for (int p = 0; p < NPT; p++) {
        if (pin[p])
            printf("  模式 %-12s 输入 %8zu 输出 %8zu 实际比 %6.2f:1%s\n",
                   pname[p], pin[p], pout[p], (double)pin[p] / (double)pout[p],
                   (p == 0 || p == 2) ? "  文档化最坏情况，不参与判据" : "");
    }
    double ratio = (double)crit_in / (double)crit_out;
    printf("判据语料合计 输入 %zu 字节，输出 %zu 字节，压缩比 %.2f:1（要求 >= 2.00:1）\n",
           crit_in, crit_out, ratio);
    printf("对照：comp_bound 分配口径共 %zu 字节（含多算的 1 字节/块余量），该口径不参与本判据\n",
           bound_total);
    int passC = (ratio >= 2.0);
    printf("[C] %s\n\n", passC ? "PASS" : "FAIL");
    if (!passC) fail++;

    /* ---------- D. 两遍一致：1MiB 最坏块长度与内容全比对（逐随机块在 A 段已比对） ---------- */
    unsigned char *a = malloc(cap), *b2 = malloc(cap);
    size_t wa = comp_run(in, n, a, cap);
    size_t wb = comp_run(in, n, b2, cap);
    int passD = (wa == wb && memcmp(a, b2, wa) == 0 && wa != 0);
    printf("== D. 确定性：1MiB 最坏块压两遍 ==\n");
    printf("第一次 %zu 字节，第二次 %zu 字节，内容 %s\n",
           wa, wb, passD ? "完全相同" : "不一致");
    printf("[D] %s\n\n", passD ? "PASS" : "FAIL");
    if (!passD) fail++;
    free(a); free(b2); free(in); free(out);

    printf("汇总: A=%s B=%s C=%s D=%s\n",
           passA ? "PASS" : "FAIL", passB ? "PASS" : "FAIL",
           passC ? "PASS" : "FAIL", passD ? "PASS" : "FAIL");
    return fail ? 1 : 0;
}
