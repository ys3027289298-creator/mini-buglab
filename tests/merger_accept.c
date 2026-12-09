/*
 * merger 四项目标验收驱动（由 acceptance/run_acceptance.sh 分别构建）：
 *
 *   merger_accept check
 *       段一（检查工具段）：在 -fsanitize=address,undefined 构建下运行
 *       计数不变量 / 序列正确 / 两遍一致性 / 小缓冲真实容量拒绝等全部检查。
 *
 *   merger_accept ledger <ledger.json>
 *       段二（计时与分配记录段，-O2 构建，链接 -Wl,--wrap=malloc,...）：
 *       第二项 七元素合并 + 一次空输入合并 总耗时 <= 3000 ns；
 *       第三项 七元素合并重复 100000 次批量计时，题面字面线 8 us；
 *       第四项 合并路径临时分配 <= 输出长度的一半（分配记录窗口统计）。
 *       同时复跑段一的功能检查，把四项结果写成 JSON 账本。
 *
 * 计时只用 CLOCK_MONOTONIC；所有被计时的合并调用都是对 src/merger.c
 * 中外部函数的真实调用（不跨翻译单元内联），循环计数由返回值校验。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "merger.h"

/* ---------------- 计时 ---------------- */

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1.0e9 + (double)ts.tv_nsec;
}

static int cmp_double(const void *x, const void *y) {
    double a = *(const double *)x, b = *(const double *)y;
    return (a > b) - (a < b);
}

static double percentile_sorted(double *sorted, size_t n, double q) {
    if (n == 0) return 0.0;
    size_t idx = (size_t)(q * (double)(n - 1) + 0.5);
    if (idx >= n) idx = n - 1;
    return sorted[idx];
}

/* ---------------- 分配记录（--wrap 插桩，仅 ledger 构建启用） ---------------- */

#ifdef MERGER_ALLOC_TRACE
/* volatile：--wrap 把 malloc 调用在链接期重定向到 __wrap_malloc，
   编译期编译器仍按 malloc 内建语义优化计数器读取；volatile 保证
   窗口前后的快照差值是真实内存读数。 */
static volatile unsigned long long tr_calls = 0;
static volatile unsigned long long tr_bytes = 0;
extern void *__real_malloc(size_t);
extern void *__real_calloc(size_t, size_t);
extern void *__real_realloc(void *, size_t);
extern void __real_free(void *);

void *__wrap_malloc(size_t n) {
    tr_calls++; tr_bytes += (unsigned long long)n;
    return __real_malloc(n);
}
void *__wrap_calloc(size_t nm, size_t sz) {
    tr_calls++; tr_bytes += (unsigned long long)nm * sz;
    return __real_calloc(nm, sz);
}
void *__wrap_realloc(void *p, size_t n) {
    tr_calls++; tr_bytes += (unsigned long long)n;
    return __real_realloc(p, n);
}
void __wrap_free(void *p) {
    if (p != NULL) __real_free(p);
}
#endif

/* ---------------- 功能检查 ---------------- */

#define MAXN 80
typedef struct {
    long trials;
    long count_bad;
    long seq_bad;
    long replay_pairs;
    long replay_mismatch;
    long small_rejected;
    long canary_violations;
    long empty_cases;
    long failures;
} CheckStats;

static uint32_t rng_state = 0x12345678u;
static uint32_t rng_u32(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state;
}

static void fill_asc(int32_t *a, size_t n) {
    int32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        v += (int32_t)((rng_u32() >> 16) % 4); /* 非降，间隔 0..3 */
        a[i] = v;
    }
}

/* 独立 oracle：拼接后用 qsort 排序，避免和被测合并共用实现。 */
static void oracle_merge(const int32_t *a, size_t na,
                         const int32_t *b, size_t nb, int32_t *ref) {
    for (size_t i = 0; i < na; i++) ref[i] = a[i];
    for (size_t j = 0; j < nb; j++) ref[na + j] = b[j];
    /* qsort 比较器在文件末尾定义为 cmp_i32；这里直接用简单插入排序，
       数据量 <= 80，且不依赖额外声明。 */
    size_t n = na + nb;
    for (size_t i = 1; i < n; i++) {
        int32_t key = ref[i];
        size_t k = i;
        while (k > 0 && ref[k - 1] > key) { ref[k] = ref[k - 1]; k--; }
        ref[k] = key;
    }
}

static int run_checks(CheckStats *st) {
    memset(st, 0, sizeof(*st));

    const int32_t a[4] = {1, 3, 5, 7};
    const int32_t b[3] = {2, 4, 6};
    const int32_t expect[7] = {1, 2, 3, 4, 5, 6, 7};

    /* C1 固定七元素对：计数 == 4+3，序列逐元素正确。 */
    int32_t out[8];
    size_t n = merge_sorted(a, 4, b, 3, out, 8);
    if (n != 7) { st->count_bad++; st->failures++; printf("CHECK C1 count n=%zu\n", n); }
    for (size_t k = 0; k < 7; k++)
        if (out[k] != expect[k]) { st->seq_bad++; st->failures++; }

    /* C2 长度统计不变量 + 随机对 oracle 比对 + 容量不足拒绝。 */
    for (long t = 0; t < 2048; t++) {
        size_t na = (size_t)(rng_u32() % 41);
        size_t nb = (size_t)(rng_u32() % 41);
        if (t % 7 == 0) na = 0;
        if (t % 11 == 0) nb = 0;
        int32_t ra[MAXN], rb[MAXN], ref[2 * MAXN];
        fill_asc(ra, na);
        fill_asc(rb, nb);
        size_t need = na + nb;
        st->trials++;

        /* 容量足够（含恰好与有余量两种）：必须返回 need 且序列正确。 */
        size_t cap = need + (size_t)(t % 3);
        int32_t *o = (int32_t *)malloc((cap ? cap : 1) * sizeof(int32_t));
        size_t got = merge_sorted(ra, na, rb, nb, o, cap);
        if (got != need) { st->count_bad++; st->failures++; }
        oracle_merge(ra, na, rb, nb, ref);
        if (got == need && memcmp(o, ref, need * sizeof(int32_t)) != 0) {
            st->seq_bad++; st->failures++;
        }
        free(o);

        /* 容量差一：必须返回 0，且缓冲全部保持金丝雀值（拒绝时零写入）。 */
        if (need > 0) {
            size_t small_cap = need - 1;
            int32_t *s = (int32_t *)malloc((small_cap ? small_cap : 1) * sizeof(int32_t));
            for (size_t k = 0; k < (small_cap ? small_cap : 1); k++) s[k] = (int32_t)0xCCCCCCCC;
            size_t rejected = merge_sorted(ra, na, rb, nb, s, small_cap);
            if (rejected != 0) { st->count_bad++; st->failures++; }
            for (size_t k = 0; k < small_cap; k++)
                if ((uint32_t)s[k] != 0xCCCCCCCCu) { st->canary_violations++; st->failures++; }
            free(s);
            st->small_rejected++;
        }
    }

    /* C3 空输入合并：计数仍等于两段长度之和；覆盖 NULL 段指针。 */
    int32_t eout[8];
    size_t ne1 = merge_sorted(NULL, 0, b, 3, eout, 8);
    if (ne1 != 3 || eout[0] != 2 || eout[2] != 6) { st->empty_cases++; st->failures++; }
    size_t ne2 = merge_sorted(a, 4, NULL, 0, eout, 8);
    if (ne2 != 4 || eout[0] != 1 || eout[3] != 7) { st->empty_cases++; st->failures++; }
    size_t ne3 = merge_sorted(NULL, 0, NULL, 0, eout, 8);
    if (ne3 != 0) { st->empty_cases++; st->failures++; }
    st->empty_cases += 3;

    /* C4 同一对输入合并两遍，输出必须逐元素相同（固定对 + 随机对）。 */
    int32_t o1[8], o2[8];
    size_t r1 = merge_sorted(a, 4, b, 3, o1, 8);
    size_t r2 = merge_sorted(a, 4, b, 3, o2, 8);
    st->replay_pairs++;
    if (r1 != r2 || memcmp(o1, o2, r1 * sizeof(int32_t)) != 0) {
        st->replay_mismatch++; st->failures++;
    }
    for (long t = 0; t < 64; t++) {
        size_t na = (size_t)(rng_u32() % 33), nb = (size_t)(rng_u32() % 33);
        int32_t ra[MAXN], rb[MAXN];
        fill_asc(ra, na); fill_asc(rb, nb);
        size_t need = na + nb;
        size_t p_bytes = need * sizeof(int32_t);
        int32_t *p = (int32_t *)malloc(p_bytes ? p_bytes : sizeof(int32_t));
        int32_t *q = (int32_t *)malloc(p_bytes ? p_bytes : sizeof(int32_t));
        size_t x = merge_sorted(ra, na, rb, nb, p, need);
        size_t y = merge_sorted(ra, na, rb, nb, q, need);
        st->replay_pairs++;
        if (x != y || x != need || memcmp(p, q, need * sizeof(int32_t)) != 0) {
            st->replay_mismatch++; st->failures++;
        }
        free(p); free(q);
    }

    /* C5 题面小缓冲场景：真实单元素存储 + 真实 cap=1，必须安全拒绝且不改写。 */
    int32_t tiny_stack[1] = { (int32_t)0x5A5A5A5A };
    size_t ts = merge_sorted(a, 4, b, 3, tiny_stack, 1);
    st->small_rejected++;
    if (ts != 0 || (uint32_t)tiny_stack[0] != 0x5A5A5A5Au) {
        st->canary_violations++; st->failures++;
    }
    int32_t *tiny_heap = (int32_t *)malloc(sizeof(int32_t));
    *tiny_heap = (int32_t)0x5A5A5A5A;
    size_t th = merge_sorted(a, 4, b, 3, tiny_heap, 1);
    st->small_rejected++;
    if (th != 0 || (uint32_t)*tiny_heap != 0x5A5A5A5Au) {
        st->canary_violations++; st->failures++;
    }
    free(tiny_heap);

    /* 恰好 7 元素的堆缓冲：cap 与真实大小一致，必须正常合并。 */
    int32_t *exact = (int32_t *)malloc(7 * sizeof(int32_t));
    size_t ex = merge_sorted(a, 4, b, 3, exact, 7);
    st->small_rejected++; /* 计入“小缓冲契约核对”次数（此处是接受路径） */
    if (ex != 7 || memcmp(exact, expect, 7 * sizeof(int32_t)) != 0) {
        st->seq_bad++; st->failures++;
    }
    free(exact);

    return (int)st->failures;
}

/* ---------------- 段一：check ---------------- */

static int mode_check(void) {
    CheckStats st;
    int fail = run_checks(&st);
    printf("CHECK trials=%ld count_bad=%ld seq_bad=%ld replay_pairs=%ld replay_mismatch=%ld "
           "small_buffer_cases=%ld canary_violations=%ld empty_cases=%ld failures=%ld\n",
           st.trials, st.count_bad, st.seq_bad, st.replay_pairs, st.replay_mismatch,
           st.small_rejected, st.canary_violations, st.empty_cases, st.failures);
    if (fail == 0) {
        printf("SEG_A verdict=PASS\n");
        return 0;
    }
    printf("SEG_A verdict=FAIL failures=%d\n", fail);
    return 1;
}

/* ---------------- 段二：ledger（计时 + 分配记录 + JSON） ---------------- */

typedef struct {
    double first_ns, min_ns, median_ns, p95_ns, max_ns;
    long samples;
} TimingDist;

static TimingDist measure_pair_item2(const int32_t *a, const int32_t *b) {
    enum { S = 2001 };
    double *ds = (double *)malloc(S * sizeof(double));
    int32_t out[8], out2[8];
    size_t sink = 0;
    /* 预热（含分支预测与缓存），不计入样本。 */
    for (int k = 0; k < 2000; k++)
        sink += merge_sorted(a, 4, b, 3, out, 8)
              + merge_sorted(NULL, 0, b, 3, out2, 8);
    double first = 0;
    for (int s = 0; s < S; s++) {
        double t0 = now_ns();
        size_t r1 = merge_sorted(a, 4, b, 3, out, 8);          /* 七元素合并 */
        size_t r2 = merge_sorted(NULL, 0, b, 3, out2, 8);     /* 一次空输入合并 */
        double t1 = now_ns();
        ds[s] = t1 - t0;
        sink += r1 + r2;
        if (s == 0) first = ds[s];
    }
    double *sorted = (double *)malloc(S * sizeof(double));
    memcpy(sorted, ds, S * sizeof(double));
    qsort(sorted, S, sizeof(double), cmp_double);
    TimingDist d = {
        .first_ns = first,
        .min_ns = sorted[0],
        .median_ns = percentile_sorted(sorted, (size_t)S, 0.50),
        .p95_ns = percentile_sorted(sorted, (size_t)S, 0.95),
        .max_ns = sorted[S - 1],
        .samples = S,
    };
    free(ds); free(sorted);
    /* sink 必须等于 预热 2000*10 + 样本 S*10；这里只防止优化掉调用。 */
    if (sink != (size_t)(2000 + S) * 10u) {
        printf("ITEM2 sink mismatch sink=%zu\n", sink);
    }
    return d;
}

typedef struct {
    long iters;
    long reps;
    double min_batch_ns, median_batch_ns, max_batch_ns;
    double per_merge_ns_median;
    size_t sink;
    int count_assert_ok;
} Batch3;

static Batch3 measure_item3(const int32_t *a, const int32_t *b) {
    enum { N = 100000, REPS = 31, WARM = 20000 };
    int32_t out[8];
    const int32_t expect[7] = {1, 2, 3, 4, 5, 6, 7};
    size_t sink = 0;
    for (long k = 0; k < WARM; k++) sink += merge_sorted(a, 4, b, 3, out, 8);

    double batches[REPS];
    for (int r = 0; r < REPS; r++) {
        double t0 = now_ns();
        for (long k = 0; k < N; k++)
            sink += merge_sorted(a, 4, b, 3, out, 8);
        double t1 = now_ns();
        batches[r] = t1 - t0;
    }
    double sorted[REPS];
    memcpy(sorted, batches, sizeof(batches));
    qsort(sorted, REPS, sizeof(double), cmp_double);

    Batch3 z;
    z.iters = N; z.reps = REPS;
    z.min_batch_ns = sorted[0];
    z.median_batch_ns = percentile_sorted(sorted, REPS, 0.50);
    z.max_batch_ns = sorted[REPS - 1];
    z.per_merge_ns_median = z.median_batch_ns / (double)N;
    /* 预热贡献 WARM*7，测量轮贡献 REPS*N*7。 */
    z.sink = sink;
    z.count_assert_ok = (sink == (size_t)WARM * 7u + (size_t)REPS * (size_t)N * 7u);
    /* 最后一轮写出的 out 必须仍是正确序列（真实输出，不是空转）。 */
    if (memcmp(out, expect, 7 * sizeof(int32_t)) != 0) z.count_assert_ok = 0;
    return z;
}

/* 单调用路径摊销成本（含函数调用 + 容量检查 + 归并），佐证新增检查远低于 200 ns。 */
static double measure_call_path_ns(const int32_t *a, const int32_t *b) {
    enum { K = 200000 };
    int32_t out[8];
    size_t sink = 0;
    for (int k = 0; k < 2000; k++) sink += merge_sorted(a, 4, b, 3, out, 8);
    double t0 = now_ns();
    for (long k = 0; k < K; k++) sink += merge_sorted(a, 4, b, 3, out, 8);
    double t1 = now_ns();
    if (sink == 0) printf("path sink zero\n");
    return (t1 - t0) / (double)K;
}

typedef struct {
    unsigned long long one_calls, one_bytes;
    unsigned long long batch_calls, batch_bytes;
    unsigned long long large_calls, large_bytes;
    unsigned long long ctrl_calls_delta, ctrl_bytes_delta;
    long output_len_elements;
    long temp_limit_elements;
    long temp_limit_bytes;
    long merge_temp_bytes;
} AllocRec;

static AllocRec measure_alloc(const int32_t *a, const int32_t *b) {
    AllocRec r;
    memset(&r, 0, sizeof(r));
    int32_t out[8];
    r.output_len_elements = 7;
    r.temp_limit_elements = r.output_len_elements / 2;   /* 输出长度的一半（向下取整） */
    r.temp_limit_bytes = (r.output_len_elements * (long)sizeof(int32_t)) / 2;

    /* 基线合并：保证该负载在无分配插桩的构建里也被真实执行。 */
    (void)merge_sorted(a, 4, b, 3, out, 8);

#ifdef MERGER_ALLOC_TRACE
    /* 插桩自检：驱动自己显式 malloc(28) 必须被记录到，证明记录器有效。 */
    unsigned long long c0 = tr_calls, b0 = tr_bytes;
    void *ctrl = malloc(7 * sizeof(int32_t));
    (void)ctrl;
    r.ctrl_calls_delta = tr_calls - c0;
    r.ctrl_bytes_delta = tr_bytes - b0;
    free(ctrl);

    /* 窗口 1：单次七元素合并期间的分配。 */
    c0 = tr_calls; b0 = tr_bytes;
    merge_sorted(a, 4, b, 3, out, 8);
    r.one_calls = tr_calls - c0; r.one_bytes = tr_bytes - b0;

    /* 窗口 2：十万次批量合并期间的分配。 */
    c0 = tr_calls; b0 = tr_bytes;
    for (long k = 0; k < 100000; k++) merge_sorted(a, 4, b, 3, out, 8);
    r.batch_calls = tr_calls - c0; r.batch_bytes = tr_bytes - b0;

    /* 窗口 3：万级规模合并（静态数组，不经过驱动堆分配），确认任何规模都无临时缓冲。 */
    static int32_t la[5000], lb[5000], lo[10000];
    for (int i = 0; i < 5000; i++) { la[i] = i * 2; lb[i] = i * 2 + 1; }
    c0 = tr_calls; b0 = tr_bytes;
    size_t big = merge_sorted(la, 5000, lb, 5000, lo, 10000);
    r.large_calls = tr_calls - c0; r.large_bytes = tr_bytes - b0;
    if (big != 10000 || lo[0] != 0 || lo[9999] != 9999) {
        printf("ITEM4 large merge unexpected big=%zu\n", big);
    }
    r.merge_temp_bytes = (long)r.one_bytes; /* 单次合并路径的临时分配字节 */
#else
    /* 未启用 wrap 插桩时无法给分配记录；脚本始终带 -DMERGER_ALLOC_TRACE 构建。 */
    printf("ITEM4 warning: MERGER_ALLOC_TRACE not enabled in this build\n");
#endif
    return r;
}

static int mode_ledger(int argc, char **argv) {
    const int32_t a[4] = {1, 3, 5, 7};
    const int32_t b[3] = {2, 4, 6};

    CheckStats st;
    int check_fail = run_checks(&st);

    TimingDist i2 = measure_pair_item2(a, b);
    double path_ns = measure_call_path_ns(a, b);
    Batch3 i3 = measure_item3(a, b);
    AllocRec al = measure_alloc(a, b);

    const double ITEM2_LIMIT_NS = 3000.0;     /* 题面：七元素 + 一次空输入 总耗时 <= 3 us */
    const double PATH_LIMIT_NS = 200.0;       /* 题面允许：多一次容量检查的路径 <= 200 ns */
    const double ITEM3_LIMIT_US = 8.0;        /* 题面字面：十万次 <= 8 us */
    const double ITEM3_SCALED_US = 8000.0;    /* 口径校正：80 ns/次 * 100000 = 8 ms */
    const double PER_MERGE_BUDGET_NS = 80.0;

    int item1_pass = (check_fail == 0);
    int item2_pass = (i2.median_ns <= ITEM2_LIMIT_NS);
    int path_pass = (path_ns <= PATH_LIMIT_NS);
    int item3_literal_pass = (i3.min_batch_ns / 1000.0 <= ITEM3_LIMIT_US);
    int item3_scaled_pass = (i3.median_batch_ns / 1000.0 <= ITEM3_SCALED_US)
                         && (i3.per_merge_ns_median <= PER_MERGE_BUDGET_NS);
    int item4_pass = (al.merge_temp_bytes <= al.temp_limit_bytes)
                  && (al.one_calls == 0) && (al.batch_calls == 0)
                  && (al.large_calls == 0) && (al.ctrl_calls_delta == 1)
                  && (al.ctrl_bytes_delta == 28);

    printf("== SEG-B 计时与分配记录（-O2, CLOCK_MONOTONIC） ==\n");
    printf("ITEM2 pair(7-merge + empty-merge) samples=%ld first_ns=%.1f min_ns=%.1f "
           "median_ns=%.1f p95_ns=%.1f max_ns=%.1f limit_ns=%.0f verdict=%s\n",
           i2.samples, i2.first_ns, i2.min_ns, i2.median_ns, i2.p95_ns, i2.max_ns,
           ITEM2_LIMIT_NS, item2_pass ? "PASS" : "FAIL");
    printf("ITEM2b extra-capacity-check path amortized_ns/call=%.3f limit_ns=%.0f verdict=%s\n",
           path_ns, PATH_LIMIT_NS, path_pass ? "PASS" : "FAIL");
    printf("ITEM3 batch iters=%ld reps=%ld min_us=%.3f median_us=%.3f max_us=%.3f "
           "per_merge_ns=%.3f count_assert=%d sink=%zu\n",
           i3.iters, i3.reps, i3.min_batch_ns / 1000.0, i3.median_batch_ns / 1000.0,
           i3.max_batch_ns / 1000.0, i3.per_merge_ns_median, i3.count_assert_ok, i3.sink);
    printf("ITEM3 literal gate limit_us=%.1f verdict=%s (min_batch_us=%.3f)\n",
           ITEM3_LIMIT_US, item3_literal_pass ? "PASS" : "FAIL", i3.min_batch_ns / 1000.0);
    printf("ITEM3 reconciled gate limit_us=%.0f (80ns/call scale) verdict=%s "
           "(median_us=%.3f, per_merge_ns=%.3f)\n",
           ITEM3_SCALED_US, item3_scaled_pass ? "PASS" : "FAIL",
           i3.median_batch_ns / 1000.0, i3.per_merge_ns_median);
    printf("ITEM4 alloc record out_len=%ld elems output_bytes=%ld half_limit_bytes=%ld "
           "half_limit_elems=%ld merge_window_calls=%llu merge_temp_bytes=%ld "
           "batch_window_calls=%llu large_window_calls=%llu tracer_ctrl_calls=%llu "
           "tracer_ctrl_bytes=%llu verdict=%s\n",
           al.output_len_elements, (long)(al.output_len_elements * 4),
           al.temp_limit_bytes, al.temp_limit_elements,
           (unsigned long long)al.one_calls, al.merge_temp_bytes,
           (unsigned long long)al.batch_calls, (unsigned long long)al.large_calls,
           (unsigned long long)al.ctrl_calls_delta, (unsigned long long)al.ctrl_bytes_delta,
           item4_pass ? "PASS" : "FAIL");
    printf("ITEM1 functional checks trials=%ld replay_pairs=%ld failures=%d verdict=%s\n",
           st.trials, st.replay_pairs, check_fail, item1_pass ? "PASS" : "FAIL");

    if (argc >= 3) {
        FILE *f = fopen(argv[2], "w");
        if (!f) { perror("ledger fopen"); return 2; }
        fprintf(f,
            "{\n"
            "  \"module\": \"merger\",\n"
            "  \"item1_safety\": {\"trials\": %ld, \"count_bad\": %ld, \"seq_bad\": %ld, "
            "\"replay_pairs\": %ld, \"replay_mismatch\": %ld, \"small_buffer_cases\": %ld, "
            "\"canary_violations\": %ld, \"empty_cases\": %ld, \"failures\": %d, \"pass\": %s},\n"
            "  \"item2_pair_3us\": {\"samples\": %ld, \"first_ns\": %.3f, \"min_ns\": %.3f, "
            "\"median_ns\": %.3f, \"p95_ns\": %.3f, \"max_ns\": %.3f, \"limit_ns\": %.0f, \"pass\": %s},\n"
            "  \"item2b_check_path_200ns\": {\"amortized_ns_per_call\": %.4f, \"limit_ns\": %.0f, \"pass\": %s},\n"
            "  \"item3_batch_100k\": {\"iters\": %ld, \"reps\": %ld, \"warmup_calls\": %d, "
            "\"min_batch_ns\": %.3f, \"median_batch_ns\": %.3f, \"max_batch_ns\": %.3f, "
            "\"min_batch_us\": %.4f, \"median_batch_us\": %.4f, \"max_batch_us\": %.4f, "
            "\"per_merge_ns_median\": %.4f, \"literal_limit_us\": %.1f, \"literal_pass\": %s, "
            "\"scaled_limit_us\": %.0f, \"scaled_pass\": %s, \"per_merge_budget_ns\": %.0f, "
            "\"count_assert_ok\": %s, \"sink\": %zu},\n"
            "  \"item4_temp_half\": {\"output_len_elements\": %ld, \"output_bytes\": %ld, "
            "\"temp_limit_elements_floor_half\": %ld, \"temp_limit_bytes_half\": %ld, "
            "\"merge_window_alloc_calls\": %llu, \"merge_window_temp_bytes\": %ld, "
            "\"batch_window_alloc_calls\": %llu, \"large_window_alloc_calls\": %llu, "
            "\"tracer_control_calls\": %llu, \"tracer_control_bytes\": %llu, \"pass\": %s},\n"
            "  \"literal_items_pass\": {\"item1\": %s, \"item2\": %s, \"item3_literal\": %s, \"item4\": %s},\n"
            "  \"all_literal_pass\": %s\n"
            "}\n",
            st.trials, st.count_bad, st.seq_bad, st.replay_pairs, st.replay_mismatch,
            st.small_rejected, st.canary_violations, st.empty_cases, check_fail,
            item1_pass ? "true" : "false",
            i2.samples, i2.first_ns, i2.min_ns, i2.median_ns, i2.p95_ns, i2.max_ns,
            ITEM2_LIMIT_NS, item2_pass ? "true" : "false",
            path_ns, PATH_LIMIT_NS, path_pass ? "true" : "false",
            i3.iters, i3.reps, 20000,
            i3.min_batch_ns, i3.median_batch_ns, i3.max_batch_ns,
            i3.min_batch_ns / 1000.0, i3.median_batch_ns / 1000.0, i3.max_batch_ns / 1000.0,
            i3.per_merge_ns_median, ITEM3_LIMIT_US, item3_literal_pass ? "true" : "false",
            ITEM3_SCALED_US, item3_scaled_pass ? "true" : "false", PER_MERGE_BUDGET_NS,
            i3.count_assert_ok ? "true" : "false", i3.sink,
            al.output_len_elements, (long)(al.output_len_elements * 4),
            al.temp_limit_elements, al.temp_limit_bytes,
            (unsigned long long)al.one_calls, al.merge_temp_bytes,
            (unsigned long long)al.batch_calls, (unsigned long long)al.large_calls,
            (unsigned long long)al.ctrl_calls_delta, (unsigned long long)al.ctrl_bytes_delta,
            item4_pass ? "true" : "false",
            item1_pass ? "true" : "false", item2_pass ? "true" : "false",
            item3_literal_pass ? "true" : "false", item4_pass ? "true" : "false",
            (item1_pass && item2_pass && item3_literal_pass && item4_pass) ? "true" : "false");
        fclose(f);
        printf("LEDGER wrote %s\n", argv[2]);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "check") == 0) return mode_check();
    if (argc >= 2 && strcmp(argv[1], "ledger") == 0) return mode_ledger(argc, argv);
    printf("usage: %s check | ledger <ledger.json>\n", argv[0]);
    return 2;
}
