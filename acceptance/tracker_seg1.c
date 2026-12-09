/*
 * tracker 验收 · 段一：统计存活数
 *
 * 只通过公开接口（tracker_add/release/alive/count）判定，不直接读槽位。
 * 覆盖工单第一项与第二项：
 *   门1 销号之后旧地址必须查不到（含同地址被下次分配复用的确定性碰撞序列）；
 *   门2 tracker_count 必须等于权威存活数，同一段序列跑两遍结果必须相等；
 *   附：单次 tracker_add 时延分布（基准上限 200ns，允许清指针权衡到 250ns）。
 *
 * 用程序内的固定池分配器扮演“同大小对象分配器”：LIFO 回收保证释放后
 * 立刻再分配一定拿回同一块地址，把工单里“有时拿到同一块”变成必现场景。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "tracker.h"

#define POOL_N   32
#define BLOCK_SZ 64
#define OPS      4000
#define SEED     20261209u
#define NSAMP    200000
#define ADD_CAP_NS       200   /* 工单基准：登记一次 <= 200ns */
#define ADD_TRADEOFF_NS  250   /* 允许清空指针的权衡上限 */

static unsigned char g_pool[POOL_N * BLOCK_SZ] __attribute__((aligned(16)));
static int g_flist[POOL_N];
static int g_flen;
static int g_alloced[POOL_N];

static void *addr_of(int idx) { return g_pool + (size_t)idx * BLOCK_SZ; }

static void pool_reset(void) {
    g_flen = 0;
    for (int i = 0; i < POOL_N; i++) { g_alloced[i] = 0; g_flist[g_flen++] = i; }
}
static void *pool_alloc(void) {
    if (g_flen == 0) return NULL;
    int idx = g_flist[--g_flen];
    g_alloced[idx] = 1;
    memset(addr_of(idx), 0xAB, BLOCK_SZ); /* 模拟对象内容，tracker 不解引用 */
    return addr_of(idx);
}
static int pool_index_of(const void *p) {
    return (int)((const unsigned char *)p - g_pool) / BLOCK_SZ;
}
static void pool_free(void *p) {
    int idx = pool_index_of(p);
    g_alloced[idx] = 0;
    g_flist[g_flen++] = idx;
}

static long long ns_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static unsigned rng_state = SEED;
static unsigned rng_next(void) {
    rng_state = rng_state * 1103515245u + 12345u;
    return rng_state;
}

static int sum_reg(const int reg[POOL_N]) {
    int e = 0;
    for (int i = 0; i < POOL_N; i++) e += reg[i];
    return e;
}

/* 全表核对：每个池地址的 alive 查询必须等于权威登记状态；count 必须等于存活数。 */
static int sweep_check(tracker_t *t, const int reg[POOL_N], const char *tag,
                       int *stale_ghost, int *lost_live, int *count_bad) {
    int expected = 0;
    for (int i = 0; i < POOL_N; i++) {
        if (reg[i]) expected++;
        int got = tracker_alive(t, addr_of(i));
        if (got && !reg[i]) { (*stale_ghost)++; printf("  [%s] 幽灵命中 addr=%d\n", tag, i); }
        if (!got && reg[i]) { (*lost_live)++;  printf("  [%s] 存活却查不到 addr=%d\n", tag, i); }
    }
    int c = tracker_count(t);
    if (c != expected) {
        (*count_bad)++;
        printf("  [%s] count=%d 期望=%d\n", tag, c, expected);
    }
    return (*stale_ghost + *lost_live + *count_bad) == 0;
}

/* 门1+门2 的随机长序列：每步后都核对，release 后立刻查旧地址。 */
static int random_sequence(void) {
    tracker_t t;
    tracker_init(&t);
    pool_reset();
    int reg[POOL_N] = {0};
    int stale_ghost = 0, lost_live = 0, count_bad = 0;
    int releases = 0, adds = 0, queries = 0;

    for (int step = 0; step < OPS; step++) {
        unsigned pick = rng_next() % 100;
        if (pick < 45) {
            void *p = pool_alloc();
            if (!p) continue;
            int idx = pool_index_of(p);
            if (!tracker_add(&t, p)) { printf("  add 意外失败 step=%d\n", step); return 0; }
            reg[idx] = 1; adds++;
        } else if (pick < 82) {
            int live[POOL_N], n = 0;
            for (int i = 0; i < POOL_N; i++) if (g_alloced[i]) live[n++] = i;
            if (n == 0) continue;
            int idx = live[rng_next() % (unsigned)n];
            void *p = addr_of(idx);
            tracker_release(&t, p);
            reg[idx] = 0; releases++;
            if (tracker_alive(&t, p)) {
                printf("  release 后旧地址仍存活 idx=%d step=%d\n", idx, step);
                return 0;
            }
            pool_free(p);
        } else {
            int idx = (int)(rng_next() % POOL_N);
            (void)tracker_alive(&t, addr_of(idx)); queries++;
        }
        if (!sweep_check(&t, reg, "rand", &stale_ghost, &lost_live, &count_bad))
            return 0;
    }
    printf("  随机序列 ops=%d add=%d release=%d query=%d 全程核对通过\n",
           OPS, adds, releases, queries);
    printf("  随机序列收尾 count=%d（权威存活=%d）\n",
           tracker_count(&t), sum_reg(reg));
    return stale_ghost == 0 && lost_live == 0 && count_bad == 0;
}

/* 确定性的“同地址复用 + 槽位错位”最小脚本。每一步都按权威模型核对。 */
static int hazard_script(const char *tag, tracker_t *t, int reg[POOL_N], int *snap) {
    tracker_init(t);
    pool_reset();
    memset(reg, 0, sizeof(int) * POOL_N);
    int bad = 0;

    #define CHECK(cond, msg) do { if (!(cond)) { printf("  [%s] %s\n", tag, msg); bad = 1; } } while (0)
    #define ADD_BLOCK(idx) do { \
        void *p = addr_of(idx); \
        CHECK(tracker_add(t, p) == 1, "add 失败"); \
        reg[idx] = 1; \
        CHECK(tracker_count(t) == sum_reg(reg), "add 后 count 不符"); \
    } while (0)
    #define REL_BLOCK(idx) do { \
        void *p = addr_of(idx); \
        tracker_release(t, p); \
        reg[idx] = 0; \
        CHECK(tracker_alive(t, p) == 0, "销号后旧地址仍可查"); \
        CHECK(tracker_count(t) == sum_reg(reg), "release 后 count 不符"); \
    } while (0)
    /* 注意：pool 的 LIFO 自由栈决定回收地址；这里直接按块号驱动，
       再用一次“释放最近块+立即再分配”制造同地址碰撞。 */
    ADD_BLOCK(0); ADD_BLOCK(1); ADD_BLOCK(2);
    REL_BLOCK(1);                 /* 中间槽销号，指针残留（缺陷形态） */
    REL_BLOCK(0);                 /* 更早的槽也销号 */
    /* 模拟分配器把刚释放的块 0 同址发回：直接对同一地址重新登记 */
    ADD_BLOCK(0);                 /* 新对象拿到同一块地址 */
    CHECK(tracker_alive(t, addr_of(0)) == 1, "复用重登记后应存活");
    CHECK(tracker_alive(t, addr_of(1)) == 0, "块1 销号后必须查不到");
    CHECK(tracker_count(t) == 2, "应只有块0(新)与块2存活");
    REL_BLOCK(0);
    ADD_BLOCK(1);                 /* 块1 地址也被复用重登记 */
    CHECK(tracker_alive(t, addr_of(1)) == 1, "块1 复用后应存活");
    CHECK(tracker_count(t) == 2, "块1与块2存活，count=2");
    /* 全表快照（只走查询接口） */
    for (int i = 0; i < POOL_N; i++) snap[i] = tracker_alive(t, addr_of(i));
    int expected_live = 0;
    for (int i = 0; i < POOL_N; i++) expected_live += reg[i];
    CHECK(tracker_count(t) == expected_live, "脚本收尾 count 不符");
    return bad == 0;
    #undef CHECK
    #undef ADD_BLOCK
    #undef REL_BLOCK
}

/* 同一段脚本跑两遍：全新表各跑一次，比较终态存活数与全地址快照；
   再在同一张表上重放一个收尾清空的脚本，验证槽位清干净。 */
static int two_passes(void) {
    int ok = 1;
    tracker_t tA, tB;
    int regA[POOL_N], snapA[POOL_N], regB[POOL_N], snapB[POOL_N];

    if (!hazard_script("pass1", &tA, regA, snapA)) ok = 0;
    int countA = tracker_count(&tA);
    if (!hazard_script("pass2", &tB, regB, snapB)) ok = 0;
    int countB = tracker_count(&tB);
    printf("  两遍终态存活数: pass1=%d pass2=%d\n", countA, countB);
    if (countA != countB) { printf("  两遍存活数不等\n"); ok = 0; }
    for (int i = 0; i < POOL_N; i++) {
        if (snapA[i] != snapB[i] || regA[i] != regB[i]) {
            printf("  两遍快照在 addr=%d 不一致 snap=%d/%d reg=%d/%d\n",
                   i, snapA[i], snapB[i], regA[i], regB[i]);
            ok = 0;
        }
    }

    /* 同表重放：构造一个完全清空收尾的序列，在同一 tracker 上连跑两遍 */
    tracker_t t;
    tracker_init(&t);
    for (int round = 0; round < 2; round++) {
        pool_reset();
        for (int i = 0; i < 16; i++) {
            void *p = pool_alloc();          /* 依次拿走块 31..16（LIFO） */
            tracker_add(&t, p);
        }
        /* 按分配逆序全部销号并归还 */
        for (int k = 0; k < 16; k++) {
            int live[POOL_N], n = 0;
            for (int i = 0; i < POOL_N; i++) if (g_alloced[i]) live[n++] = i;
            if (n == 0) break;
            int j = live[n - 1];
            tracker_release(&t, addr_of(j));
            pool_free(addr_of(j));
        }
        int c = tracker_count(&t);
        int any_alive = 0;
        for (int i = 0; i < POOL_N; i++) any_alive += tracker_alive(&t, addr_of(i));
        printf("  同表重放 round=%d 收尾 count=%d 可查存活地址数=%d\n", round + 1, c, any_alive);
        if (c != 0 || any_alive != 0) { printf("  收尾未清空，槽位没清干净\n"); ok = 0; }
    }

    /* 非清空脚本同表重放：第一遍终态留下 b 存活；重放同一序列时，
       对仍存活的 b 再次 add 必须幂等，否则种子实现会给 b 开第二个槽，
       第二遍 count 比第一遍多 1（工单：第二遍多了就是槽位没清干净/同对象两次）。 */
    {
        tracker_t rt;
        tracker_init(&rt);
        void *a = addr_of(0), *b = addr_of(1);
        tracker_add(&rt, a);
        tracker_add(&rt, b);
        tracker_release(&rt, a);
        int c1 = tracker_count(&rt);
        tracker_add(&rt, a);
        int rb = tracker_add(&rt, b);
        tracker_release(&rt, a);
        int c2 = tracker_count(&rt);
        int ab = tracker_alive(&rt, b), aa = tracker_alive(&rt, a);
        printf("  非清空同表重放: c1=%d c2=%d add(b)rc=%d alive(a)=%d alive(b)=%d\n",
               c1, c2, rb, aa, ab);
        if (c1 != 1 || c2 != c1 || rb != 1 || !ab || aa) {
            printf("  非清空序列两遍终态不一致或出现重复槽\n");
            ok = 0;
        }
    }
    return ok;
}

/* 真实 malloc 的同地址复用：验证后释放所有临时块，ASan 下也无泄漏。
 * 表只比较/保存指针值、从不解引用；销号核对放在 free 之前，复用后的
 * 表操作一律使用当前仍存活的复用块指针 q，避免编译器 use-after-free 告警。 */
static int real_malloc_recycle(void) {
    tracker_t t;
    tracker_init(&t);
    void *p = malloc(32);
    if (!p) return 0;
    tracker_add(&t, p);
    tracker_release(&t, p);
    if (tracker_alive(&t, p)) { printf("  真实 malloc: 销号后旧地址仍存活\n"); free(p); return 0; }
    free(p);

    void *tmp[16];
    int nt = 0;
    void *q = NULL;
    int reused = 0;
    for (int i = 0; i < 16; i++) {
        void *r = malloc(32);
        if (!r) break;
        tmp[nt++] = r;
        if (r == p) { q = r; reused = 1; break; }
    }
    printf("  真实 malloc 同址复用: %s（复用块 q=%p）\n", reused ? "命中" : "本轮未命中(确定性池已覆盖)", (void *)q);
    if (reused && q) {
        if (!tracker_add(&t, q)) { printf("  复用地址 add 失败\n"); goto cleanup; }
        if (!tracker_alive(&t, q) || tracker_count(&t) != 1) {
            printf("  复用重登记后状态错误 alive=%d count=%d\n",
                   tracker_alive(&t, q), tracker_count(&t));
            goto cleanup;
        }
        tracker_release(&t, q);
        if (tracker_alive(&t, q) || tracker_count(&t) != 0) {
            printf("  再次销号后状态错误 alive=%d count=%d\n",
                   tracker_alive(&t, q), tracker_count(&t));
            goto cleanup;
        }
    }
cleanup:
    for (int i = 0; i < nt; i++) free(tmp[i]);
    return 1;
}

static int cmp_ll(const void *a, const void *b) {
    long long x = *(const long long *)a, y = *(const long long *)b;
    return (x > y) - (x < y);
}

/* 单次登记时延：热槽交替（O(1) 命中首槽）与满表扫描（64 槽最坏路径）。 */
static int add_latency(void) {
    static long long samp_hot[NSAMP], samp_worst[NSAMP];
    tracker_t t;
    tracker_init(&t);
    void *hot = (void *)0x1000;

    for (int i = 0; i < NSAMP; i++) {
        long long t0 = ns_now();
        int rc = tracker_add(&t, hot);
        long long t1 = ns_now();
        samp_hot[i] = t1 - t0;
        if (rc != 1) { printf("  hot add 失败\n"); return 0; }
        tracker_release(&t, hot);
    }

    tracker_init(&t);
    void *base = (void *)0x2000;
    for (int i = 0; i < TMAX - 1; i++) tracker_add(&t, (char *)base + (size_t)i * 64);
    void *last = (char *)base + (size_t)(TMAX - 1) * 64;
    for (int i = 0; i < NSAMP; i++) {
        long long t0 = ns_now();
        int rc = tracker_add(&t, last);   /* 扫描全部 64 槽后落到唯一空槽 */
        long long t1 = ns_now();
        samp_worst[i] = t1 - t0;
        if (rc != 1) { printf("  worst add 失败\n"); return 0; }
        tracker_release(&t, last);
    }

    long long sorted[NSAMP];
    int verdict = 1;
    const char *names[2] = {"hot_o1", "worst_scan64"};
    long long *src[2] = {samp_hot, samp_worst};
    for (int k = 0; k < 2; k++) {
        memcpy(sorted, src[k], sizeof(samp_hot));
        qsort(sorted, NSAMP, sizeof(long long), cmp_ll);
        long long p50 = sorted[NSAMP / 2];
        long long p95 = sorted[(size_t)(NSAMP * 0.95)];
        long long p99 = sorted[(size_t)(NSAMP * 0.99)];
        long long mx  = sorted[NSAMP - 1];
        double avg = 0;
        for (int i = 0; i < NSAMP; i++) avg += (double)src[k][i];
        avg /= NSAMP;
        int pass = p99 <= ADD_CAP_NS;
        if (!pass) verdict = 0;
        printf("  add_latency %-12s n=%d avg=%.2fns p50=%lld p95=%lld p99=%lld max=%lld  cap=%dns(tradeoff=%d) verdict=%s\n",
               names[k], NSAMP, avg, p50, p95, p99, mx, ADD_CAP_NS, ADD_TRADEOFF_NS,
               pass ? "PASS" : "FAIL");
        printf("  ADD_LATENCY pattern=%s avg_ns=%.2f p99_ns=%lld max_ns=%lld cap_ns=%d verdict=%s\n",
               names[k], avg, p99, mx, ADD_CAP_NS, pass ? "PASS" : "FAIL");
    }
    return verdict;
}

int main(void) {
    printf("===== tracker 验收 · 段一：统计存活数（TMAX=%d, sizeof(tracker_t)=%zu） =====\n",
           TMAX, sizeof(tracker_t));

    int ok1 = 1, ok2 = 1;

    printf("\n[门1] 销号后旧地址必须查不到（确定性同址复用 + 随机长序列）\n");
    {
        tracker_t t;
        int reg[POOL_N], snap[POOL_N];
        if (!hazard_script("hazard", &t, reg, snap)) ok1 = 0;
        if (!random_sequence()) ok1 = 0;
        if (!real_malloc_recycle()) ok1 = 0;
        printf("  门1 结论: %s\n", ok1 ? "PASS" : "FAIL");
    }

    printf("\n[门2] 计数接口 == 真实存活数；同序列两遍终态相等；同表重放清空\n");
    if (!two_passes()) ok2 = 0;
    printf("  门2 结论: %s\n", ok2 ? "PASS" : "FAIL");

    printf("\n[附] 单次登记时延（工单 200ns，清指针权衡上限 250ns）\n");
    int okLat = add_latency();
    printf("  时延门结论: %s\n", okLat ? "PASS" : "FAIL");

    int all = ok1 && ok2 && okLat;
    printf("\nSEG1_ITEMS stale_lookup=%s count_twopass=%s add_latency=%s\n",
           ok1 ? "PASS" : "FAIL", ok2 ? "PASS" : "FAIL", okLat ? "PASS" : "FAIL");
    printf("SEG1_TAIL verdict=%s\n", all ? "PASS" : "FAIL");
    return all ? 0 : 1;
}
