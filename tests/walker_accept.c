/*
 * walker_accept.c —— 显式栈遍历的验收主程序（一次跑完四组指标，各自独立记账）
 *
 * 四组指标（破一组只作废一组，不牵连其它）：
 *   m1_deep_chain   一万层深链走完；退出码为 0，且 访问数 - 节点总数 == 0
 *   m2_time_100k    走十万个节点耗时 <= 40 ms（允许到 55 ms 换显式栈，绝不接受栈溢出）
 *   m3_time_10k     走一万个节点耗时 <= 4 ms（与最大规模组分开记）
 *   m4_stack_depth  运行时读栈指针测算，遍历期间真实 C 递归深度 <= 1024 层
 *
 * 另有确定性检查：同一棵树走两遍，两遍访问顺序（含名字与层深）必须完全相同。
 * 结果写到 stdout 的 JSON 账本，人读摘要写到 stderr。
 */
#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "walker.h"
#include "walker_store.h"

#define DEEP_DEPTH   10000
#define N_100K       100000
#define N_10K        10000
#define TIME_REPS    50
#define STACK_LIMIT  1024

/* ---------- 运行时读栈指针 ---------- */
static uintptr_t read_sp(void) {
#if defined(__x86_64__)
    uintptr_t sp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(sp));
    return sp;
#elif defined(__i386__)
    uintptr_t sp;
    __asm__ volatile("mov %%esp, %0" : "=r"(sp));
    return sp;
#else
    return (uintptr_t)__builtin_frame_address(0);
#endif
}

/* ---------- 测试树构造 ---------- */

/* depth 层深链：a/a/.../z，节点总数 = depth + 1 */
static char *make_chain(int depth) {
    /* depth 个 "a/"（2 字节）+ 结尾 'z' + '\0' */
    size_t len = (size_t)depth * 2 + 2;
    char *s = malloc(len);
    if (s == NULL) return NULL;
    size_t o = 0;
    for (int i = 0; i < depth; i++) { s[o++] = 'a'; s[o++] = '/'; }
    s[o++] = 'z';
    s[o] = '\0';
    return s;
}

/* n 个节点的宽树（全部在深度 0..2 上铺开，保证是"扁平表示能走完"的对照形状）：
 * 形如 r/a1,a2,...,ak，节点总数 = 1 + k */
static char *make_wide(size_t n) {
    /* "r/" 2 字节 + (n-1) 个名字，每个最长 "node100000"=10 字节加逗号，再留余量 */
    size_t cap = n * 12 + 16;
    char *s = malloc(cap);
    if (s == NULL) return NULL;
    size_t o = 0;
    s[o++] = 'r'; s[o++] = '/';
    size_t kids = n - 1;
    for (size_t i = 0; i < kids; i++) {
        int w = snprintf(s + o, cap - o, "%snode%zu", i ? "," : "", i);
        if (w < 0 || (size_t)w >= cap - o) { free(s); return NULL; }
        o += (size_t)w;
    }
    s[o] = '\0';
    return s;
}

/* ---------- 回调 ---------- */
struct visit_rec { char *name; int depth; };

struct collector {
    struct visit_rec *recs;
    size_t n, cap;
};

static int collect_cb(const char *name, int depth, void *ctx) {
    struct collector *c = ctx;
    if (c->n == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 1024;
        c->recs = realloc(c->recs, c->cap * sizeof *c->recs);
    }
    c->recs[c->n].name = strdup(name);
    c->recs[c->n].depth = depth;
    c->n++;
    return 0;
}

/* walk_tree 的回调签名是 int(name, depth)，用静态指针转发给带上下文的收集器 */
static struct collector *g_col;
static int collect_trampoline(const char *name, int depth) {
    return collect_cb(name, depth, g_col);
}

static long g_count;
static int count_cb(const char *name, int depth) {
    (void)name; (void)depth;
    g_count++;
    return 0;
}

/* 落盘回调同样用静态存储指针转接 walker_store_append 的上下文参数 */
static struct walker_store *g_store;
static int store_trampoline(const char *name, int depth) {
    return walker_store_append(name, depth, g_store);
}

/* ---------- 计时 ---------- */
static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* 对同一棵树重复 reps 次纯遍历（不含构造、不含 I/O），返回各次毫秒数 */
static double *time_walks(const char *spec, int reps, double *min_out, double *med_out) {
    double *runs = malloc(reps * sizeof *runs);
    for (int i = 0; i < reps; i++) {
        g_count = 0;
        double t0 = now_ms();
        walk_tree(spec, count_cb);
        double t1 = now_ms();
        runs[i] = t1 - t0;
    }
    double *sorted = malloc(reps * sizeof *sorted);
    memcpy(sorted, runs, reps * sizeof *sorted);
    qsort(sorted, reps, sizeof *sorted, cmp_double);
    *min_out = sorted[0];
    *med_out = sorted[reps / 2];
    free(sorted);
    return runs;
}

/* ---------- 栈深度测算：walk_tree 全程的 C 调用栈帧增量 ----------
 * 在回调里读 sp，与 main 入口的基准 sp 相减；再用一次本进程实测的
 * 单帧字节数把字节差换算成层数。显式栈把帧放在堆上，这个差值应恒为小常数。 */
static uintptr_t g_sp_base;
static uintptr_t g_sp_min;

static int sp_cb(const char *name, int depth) {
    (void)name; (void)depth;
    uintptr_t sp = read_sp();
    if (sp < g_sp_min) g_sp_min = sp;
    g_count++;
    return 0;
}

/* 递归探针：走 levels 层，实测每层帧的字节数（sp 差 / 帧数）。
 * 最深一帧的 sp 记到全局，不通过返回值回传指针。 */
static uintptr_t g_probe_sp_deepest;

__attribute__((noinline))
static void rec_probe(int levels) {
    if (levels <= 0) {
        char sink[64];                   /* 模拟业务递归帧的局部量，在最深帧占位 */
        memset(sink, 0, sizeof sink);
        g_probe_sp_deepest = read_sp();
        return;
    }
    rec_probe(levels - 1);
}

int main(void) {
    g_sp_base = read_sp();
    rec_probe(1000);
    double bytes_per_frame =
        (double)(g_sp_base - g_probe_sp_deepest) / 1001.0; /* 1000 次递归 + 末帧 */

    /* ---- m1: 一万层深链，退出码与访问数差 ---- */
    char *chain = make_chain(DEEP_DEPTH);
    long total_nodes = DEEP_DEPTH + 1L;
    g_count = 0;
    uintptr_t sp_before = read_sp();
    int rc = walk_tree(chain, count_cb);
    uintptr_t sp_after = read_sp();
    long m1_visited = g_count;
    long m1_diff = m1_visited - total_nodes;
    int m1_pass = (rc == 0) && (m1_diff == 0);

    /* ---- m4: 深链遍历期间真实 C 栈深度（回调里观测到的最深 sp）---- */
    g_count = 0;
    g_sp_min = g_sp_base;
    walk_tree(chain, sp_cb);
    long stack_bytes_used = (long)(g_sp_base - g_sp_min);
    long observed_frames = bytes_per_frame > 0
        ? (long)round(stack_bytes_used / bytes_per_frame) : -1;
    int m4_pass = observed_frames >= 0 && observed_frames <= STACK_LIMIT;

    /* ---- 确定性：同一棵树走两遍，逐节点比较顺序/名字/层深 ---- */
    struct collector c1 = {0}, c2 = {0};
    g_col = &c1; walk_tree(chain, collect_trampoline);
    g_col = &c2; walk_tree(chain, collect_trampoline);
    int det_pass = (c1.n == c2.n);
    long det_first_diff = -1;
    if (det_pass) {
        for (size_t i = 0; i < c1.n; i++) {
            if (c1.recs[i].depth != c2.recs[i].depth ||
                strcmp(c1.recs[i].name, c2.recs[i].name) != 0) {
                det_pass = 0;
                det_first_diff = (long)i;
                break;
            }
        }
    }

    /* ---- 落盘：节点信息进目录表，层统计另出一份 ---- */
    struct walker_store st;
    int store_rc = walker_store_open(&st, "artifacts/store");
    if (store_rc == 0) {
        g_store = &st;
        walk_tree(chain, store_trampoline);
        walker_store_close(&st);
    }

    /* ---- m2: 十万节点计时 ---- */
    char *wide100k = make_wide(N_100K);
    g_count = 0;
    walk_tree(wide100k, count_cb);
    long m2_visited = g_count;
    double m2_min, m2_med;
    double *m2_runs = time_walks(wide100k, TIME_REPS, &m2_min, &m2_med);
    int m2_pass = (m2_visited == N_100K) && (m2_min <= 40.0);

    /* ---- m3: 一万节点计时（独立记账）---- */
    char *wide10k = make_wide(N_10K);
    g_count = 0;
    walk_tree(wide10k, count_cb);
    long m3_visited = g_count;
    double m3_min, m3_med;
    double *m3_runs = time_walks(wide10k, TIME_REPS, &m3_min, &m3_med);
    int m3_pass = (m3_visited == N_10K) && (m3_min <= 4.0);

    /* ---------- JSON 账本 ---------- */
    printf("{\n");
    printf("  \"bytes_per_native_frame\": %.2f,\n", bytes_per_frame);
    printf("  \"m1_deep_chain\": {\n");
    printf("    \"depth\": %d, \"total_nodes\": %ld, \"visited\": %ld,\n",
           DEEP_DEPTH, total_nodes, m1_visited);
    printf("    \"visited_minus_total\": %ld, \"exit_code\": %d, \"pass\": %s\n  },\n",
           m1_diff, rc, m1_pass ? "true" : "false");
    printf("  \"determinism\": {\"two_passes_equal\": %s, \"first_diff_index\": %ld},\n",
           det_pass ? "true" : "false", det_first_diff);
    printf("  \"m4_stack_depth\": {\n");
    printf("    \"stack_bytes_used\": %ld, \"observed_c_frames\": %ld,\n",
           stack_bytes_used, observed_frames);
    printf("    \"limit\": %d, \"sp_before\": \"0x%lx\", \"sp_after\": \"0x%lx\", \"pass\": %s\n  },\n",
           STACK_LIMIT, (unsigned long)sp_before, (unsigned long)sp_after,
           m4_pass ? "true" : "false");
    printf("  \"m2_time_100k\": {\n");
    printf("    \"nodes\": %d, \"visited\": %ld, \"reps\": %d,\n",
           N_100K, m2_visited, TIME_REPS);
    printf("    \"min_ms\": %.4f, \"median_ms\": %.4f, \"threshold_ms\": 40,\n",
           m2_min, m2_med);
    printf("    \"runs_ms\": [");
    for (int i = 0; i < TIME_REPS; i++)
        printf("%s%.4f", i ? ", " : "", m2_runs[i]);
    printf("],\n    \"pass\": %s\n  },\n", m2_pass ? "true" : "false");
    printf("  \"m3_time_10k\": {\n");
    printf("    \"nodes\": %d, \"visited\": %ld, \"reps\": %d,\n",
           N_10K, m3_visited, TIME_REPS);
    printf("    \"min_ms\": %.4f, \"median_ms\": %.4f, \"threshold_ms\": 4,\n",
           m3_min, m3_med);
    printf("    \"runs_ms\": [");
    for (int i = 0; i < TIME_REPS; i++)
        printf("%s%.4f", i ? ", " : "", m3_runs[i]);
    printf("],\n    \"pass\": %s\n  },\n", m3_pass ? "true" : "false");
    printf("  \"store\": {\"open_ok\": %s},\n", store_rc == 0 ? "true" : "false");
    printf("  \"all_pass\": %s\n",
           (m1_pass && m2_pass && m3_pass && m4_pass && det_pass) ? "true" : "false");
    printf("}\n");

    fprintf(stderr,
        "accept: m1(deep10k)=%s m2(100k<=40ms)=%s[%.3fms] m3(10k<=4ms)=%s[%.3fms] "
        "m4(frames<=1024)=%s[%ld帧] det=%s\n",
        m1_pass ? "PASS" : "FAIL",
        m2_pass ? "PASS" : "FAIL", m2_min,
        m3_pass ? "PASS" : "FAIL", m3_min,
        m4_pass ? "PASS" : "FAIL", observed_frames,
        det_pass ? "PASS" : "FAIL");

    free(chain); free(wide100k); free(wide10k);
    free(m2_runs); free(m3_runs);
    for (size_t i = 0; i < c1.n; i++) free(c1.recs[i].name);
    for (size_t i = 0; i < c2.n; i++) free(c2.recs[i].name);
    free(c1.recs); free(c2.recs);
    return (m1_pass && m2_pass && m3_pass && m4_pass && det_pass) ? 0 : 1;
}
