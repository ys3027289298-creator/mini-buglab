/* bench_latency.c — 第四项之外的延迟指标：逐个计时 htab_get（上层查询
 * 接口），每个阶段采集大量单次查询纳秒样本，排序后取分位统计。
 * 用法: bench_latency [samples_per_phase] [json_path|-]
 * 阶段: 初始 8 桶 / 4 连扩后 128 桶（复现原故障场景）/ 8 连扩后 2048 桶。
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "hashtab.h"

#define NKEYS 64

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static double percentile(const uint64_t *s, int n, double q) {
    /* 最近秩法 */
    size_t idx = (size_t)(q * (double)(n - 1) + 0.5);
    if (idx >= (size_t)n) idx = (size_t)n - 1;
    return (double)s[idx];
}

static void measure_phase(htab_t *t, int samples, const char *phase,
                         FILE *jf, int first) {
    uint64_t *s = malloc((size_t)samples * sizeof(uint64_t));
    if (!s) { perror("malloc"); exit(2); }

    volatile int sink = 0;
    int v;
    /* 预热：把表和代码路径带进缓存/分支预测 */
    for (int i = 0; i < 20000; i++) {
        if (htab_get(t, i % NKEYS, &v)) sink += v;
    }
    /* 随机化访问键，避免循环模式被预测；用确定性 LCG 保证可复现 */
    uint32_t state = 0x12345678u;
    for (int i = 0; i < samples; i++) {
        state = state * 1664525u + 1013904223u;
        int key = (int)((state >> 8) % NKEYS);
        uint64_t a = now_ns();
        int found = htab_get(t, key, &v);
        uint64_t b = now_ns();
        s[i] = b - a;
        if (found) sink += v;
    }
    if (sink == 0x7fffffff) printf("sink\n"); /* 防优化 */

    qsort(s, (size_t)samples, sizeof(uint64_t), cmp_u64);

    double mean = 0;
    int over300 = 0, over350 = 0;
    for (int i = 0; i < samples; i++) {
        mean += (double)s[i];
        if (s[i] > 300) over300++;
        if (s[i] > 350) over350++;
    }
    mean /= samples;

    double p50 = percentile(s, samples, 0.50);
    double p90 = percentile(s, samples, 0.90);
    double p95 = percentile(s, samples, 0.95);
    double p99 = percentile(s, samples, 0.99);
    double p999 = percentile(s, samples, 0.999);
    double p9999 = percentile(s, samples, 0.9999);
    uint64_t mn = s[0], mx = s[samples - 1];

    printf("latency[%s] buckets_n=%d samples=%d | min=%llu p50=%.0f p90=%.0f "
           "p95=%.0f p99=%.0f p99.9=%.0f p99.99=%.0f max=%llu mean=%.1f ns | "
           "samples>300ns: %d (%.4f%%)  >350ns: %d (%.4f%%)\n",
           phase, t->buckets_n, samples, (unsigned long long)mn, p50, p90, p95,
           p99, p999, p9999, (unsigned long long)mx, mean,
           over300, 100.0 * over300 / samples,
           over350, 100.0 * over350 / samples);

    if (jf) {
        if (!first) fputs(",\n", jf);
        fprintf(jf,
            "    {\"phase\": \"%s\", \"buckets_n\": %d, \"samples\": %d, "
            "\"min_ns\": %llu, \"p50_ns\": %.0f, \"p90_ns\": %.0f, \"p95_ns\": %.0f, "
            "\"p99_ns\": %.0f, \"p999_ns\": %.0f, \"p9999_ns\": %.0f, \"max_ns\": %llu, "
            "\"mean_ns\": %.1f, \"over_300ns\": %d, \"over_350ns\": %d}",
            phase, t->buckets_n, samples, (unsigned long long)mn, p50, p90, p95,
            p99, p999, p9999, (unsigned long long)mx, mean, over300, over350);
    }
    free(s);
}

int main(int argc, char **argv) {
    int samples = argc > 1 ? atoi(argv[1]) : 1000000;
    const char *json_path = argc > 2 ? argv[2] : "-";
    if (samples < 1000) samples = 1000;

    htab_t *t = calloc(1, sizeof(*t));
    if (!t) { perror("calloc"); return 2; }
    htab_init(t);
    for (int i = 0; i < NKEYS; i++)
        if (htab_put(t, i, i * 2) != 1) { fprintf(stderr, "put failed\n"); return 1; }
    if (htab_verify(t) != 0) { fprintf(stderr, "verify failed\n"); return 1; }

    FILE *jf = NULL;
    if (strcmp(json_path, "-") != 0) {
        jf = fopen(json_path, "w");
        if (!jf) { perror("fopen json"); return 2; }
        fputs("{\n  \"metric\": \"query_latency_per_get_ns\",\n"
              "  \"tool\": \"clock_gettime(CLOCK_MONOTONIC)\",\n"
              "  \"phases\": [\n", jf);
    }

    measure_phase(t, samples, "initial_8buckets", jf, 1);
    for (int k = 0; k < 4; k++) htab_grow(t);
    if (htab_verify(t) != 0) { fprintf(stderr, "verify after grow4 failed\n"); return 1; }
    measure_phase(t, samples, "after_4_grows_128buckets", jf, 0);
    for (int k = 0; k < 4; k++) htab_grow(t);
    if (htab_verify(t) != 0) { fprintf(stderr, "verify after grow8 failed\n"); return 1; }
    measure_phase(t, samples, "after_8_grows_2048buckets", jf, 0);

    if (jf) fputs("\n  ]\n}\n", jf);
    if (jf) fclose(jf);
    free(t);
    return 0;
}
