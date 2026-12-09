/*
 * tracker 模块回归/验收驱动（make MODE=plain|asan|tsan run 都会编译运行）。
 *
 * 四项口径与 acceptance/run_acceptance.sh 一致：
 *   [1] 销号后旧地址查不到 —— 确定性池强制同址复用 + 随机序列全程核对；
 *   [2] tracker_count == 权威存活数，同一段序列两遍终态相等、同表重放清空；
 *   [3] 登记/销号交替 10 万次 <= 25ms（尾部打印；sanitizer 构建只跑正确性不卡时间）；
 *   [4] sizeof(tracker_t) <= 2048（符号表实测在 acceptance/size_probe）。
 * 只走公开接口；失败时返回非零，便于三种检查模式直接判定。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "tracker.h"

#define POOL_N 16
#define ITERS  100000
#define LIMIT_MS 25.0

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define SAN_BUILD 1
#else
#define SAN_BUILD 0
#endif

static unsigned char g_pool[POOL_N * 64] __attribute__((aligned(16)));
static int g_fl[POOL_N], g_flen;

static void *addr(int i) { return g_pool + (size_t)i * 64; }
static void pool_reset(void) {
    g_flen = 0;
    for (int i = 0; i < POOL_N; i++) g_fl[g_flen++] = i;
}
static void *pool_alloc(void) { return g_flen ? addr(g_fl[--g_flen]) : NULL; }

static long long now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int sum_reg(const int r[POOL_N]) {
    int e = 0;
    for (int i = 0; i < POOL_N; i++) e += r[i];
    return e;
}

/* 门1+门2：手工构造的槽位残留/同址碰撞序列，逐步核对。返回失败数。 */
static int check_hazard(void) {
    int fails = 0;
    tracker_t t;
    tracker_init(&t);
    int reg[POOL_N] = {0};
    #define expect(cond, msg) do { if (!(cond)) { printf("  FAIL: %s\n", msg); fails++; } } while (0)

    expect(tracker_add(&t, addr(0)) == 1, "add0");
    expect(tracker_add(&t, addr(1)) == 1, "add1");
    expect(tracker_add(&t, addr(2)) == 1, "add2");
    reg[0] = reg[1] = reg[2] = 1;
    expect(tracker_count(&t) == 3, "count=3");

    tracker_release(&t, addr(1)); reg[1] = 0;
    expect(tracker_alive(&t, addr(1)) == 0, "销号后块1旧地址必须查不到");
    expect(tracker_count(&t) == 2, "release 后 count=2");

    tracker_release(&t, addr(0)); reg[0] = 0;
    expect(tracker_alive(&t, addr(0)) == 0, "销号后块0旧地址必须查不到");

    /* 分配器把同一块地址发回，新对象重新登记到同一指针值 */
    expect(tracker_add(&t, addr(0)) == 1, "同址复用后重新登记");
    reg[0] = 1;
    expect(tracker_alive(&t, addr(0)) == 1, "新登记的块0应存活");
    expect(tracker_alive(&t, addr(1)) == 0, "块1仍须查不到（残留指针不得复活）");
    expect(tracker_count(&t) == sum_reg(reg), "count 等于权威存活数");

    /* 全表快照与权威模型一致（这正是“同一对象不得出现两次”的接口级表达） */
    for (int i = 0; i < POOL_N; i++)
        expect(tracker_alive(&t, addr(i)) == reg[i], "全表快照不一致");

    tracker_release(&t, addr(0)); reg[0] = 0;
    tracker_release(&t, addr(2)); reg[2] = 0;
    expect(tracker_count(&t) == 0, "全部销号后 count=0");
    for (int i = 0; i < POOL_N; i++)
        expect(tracker_alive(&t, addr(i)) == 0, "清空后所有地址查不到");
    #undef expect
    return fails;
}

/* 固定种子随机序列，每步全量核对 alive 与 count。 */
static int check_random(void) {
    tracker_t t;
    tracker_init(&t);
    pool_reset();
    int reg[POOL_N] = {0};
    unsigned x = 0x12345678u;
    int fails = 0;
    for (int step = 0; step < 3000; step++) {
        x = x * 1103515245u + 12345u;
        int op = (int)(x % 100);
        if (op < 50) {
            void *p = pool_alloc();
            if (!p) continue;
            int idx = (int)(((unsigned char *)p - g_pool) / 64);
            if (!tracker_add(&t, p)) { printf("  FAIL: random add\n"); fails++; break; }
            reg[idx] = 1;
        } else if (op < 85) {
            int live[POOL_N], n = 0;
            for (int i = 0; i < POOL_N; i++) {
                /* reg 即权威登记状态，池块与登记一一配对 */
                if (reg[i]) live[n++] = i;
            }
            if (!n) continue;
            x = x * 1103515245u + 12345u;
            int idx = live[x % (unsigned)n];
            tracker_release(&t, addr(idx));
            reg[idx] = 0;
            if (tracker_alive(&t, addr(idx))) {
                printf("  FAIL: 随机序列销号后仍存活 idx=%d\n", idx); fails++; break;
            }
        }
        int expected = sum_reg(reg);
        if (tracker_count(&t) != expected) {
            printf("  FAIL: random count=%d expected=%d step=%d\n",
                   tracker_count(&t), expected, step);
            fails++; break;
        }
        for (int i = 0; i < POOL_N; i++) {
            if (tracker_alive(&t, addr(i)) != reg[i]) {
                printf("  FAIL: random alive 不一致 idx=%d step=%d\n", i, step);
                fails++; break;
            }
        }
        if (fails) break;
    }
    return fails;
}

/* 同一段序列跑两遍：两个全新表终态必须相等；同表重放收尾必须归零。 */
static int check_two_passes(void) {
    int fails = 0;
    /* 干净版：固定脚本，每遍全新表，比较 count 与快照 */
    int counts[2];
    int snap[2][POOL_N];
    for (int pass = 0; pass < 2; pass++) {
        tracker_t t;
        tracker_init(&t);
        pool_reset();
        void *ps[12];
        for (int i = 0; i < 12; i++) ps[i] = pool_alloc();
        for (int i = 0; i < 12; i++) tracker_add(&t, ps[i]);
        /* 销掉其中 7 个（含中间槽与首槽），留下 5 个存活 */
        int rel[] = {3, 0, 9, 5, 11, 1, 7};
        for (unsigned i = 0; i < sizeof(rel) / sizeof(rel[0]); i++)
            tracker_release(&t, ps[rel[i]]);
        counts[pass] = tracker_count(&t);
        for (int i = 0; i < POOL_N; i++) snap[pass][i] = tracker_alive(&t, addr(i));
    }
    if (counts[0] != counts[1] || counts[0] != 5) {
        printf("  FAIL: 两遍存活数不等或错误: %d/%d (期望 5)\n", counts[0], counts[1]);
        fails++;
    }
    for (int i = 0; i < POOL_N; i++)
        if (snap[0][i] != snap[1][i]) { printf("  FAIL: 两遍快照不一致 idx=%d\n", i); fails++; }

    /* 同一张表把“全登记→全销号”序列连跑两遍，第二遍收尾必须仍为 0 */
    tracker_t t;
    tracker_init(&t);
    for (int round = 0; round < 2; round++) {
        pool_reset();
        void *ps[POOL_N];
        int n = 0;
        for (int i = 0; i < POOL_N; i++) { void *p = pool_alloc(); if (!p) break; ps[n++] = p; }
        for (int i = 0; i < n; i++) tracker_add(&t, ps[i]);
        for (int i = 0; i < n; i++) tracker_release(&t, ps[i]);
        if (tracker_count(&t) != 0) {
            printf("  FAIL: 同表第 %d 遍收尾 count=%d\n", round + 1, tracker_count(&t));
            fails++;
        }
    }

    /* 非清空脚本同表重放：第一遍 add a、add b、release a，终态只留 b（count=1）。
       再跑同一段：add a 复用已销号槽；add b 时 b 仍在存活槽里——
       种子实现会另占一个新槽，使 count 变成 2（同一对象双槽、第二遍多一个）。
       修复后的 add 对已存活同指针幂等，两遍终态 count 必须相等。 */
    {
        tracker_t rt;
        tracker_init(&rt);
        void *a = addr(0), *b = addr(1);
        tracker_add(&rt, a);
        tracker_add(&rt, b);
        tracker_release(&rt, a);
        int c1 = tracker_count(&rt);
        tracker_add(&rt, a);
        int rb = tracker_add(&rt, b);
        tracker_release(&rt, a);
        int c2 = tracker_count(&rt);
        if (c1 != 1 || c2 != c1 || rb != 1 ||
            !tracker_alive(&rt, b) || tracker_alive(&rt, a)) {
            printf("  FAIL: 非清空序列同表重放 c1=%d c2=%d add_b_rc=%d alive(a)=%d alive(b)=%d\n",
                   c1, c2, rb, tracker_alive(&rt, a), tracker_alive(&rt, b));
            fails++;
        }
    }
    return fails;
}

/* 真实 malloc 同址复用：所有临时块都释放，ASan/LSan 干净。
 * 表只比较指针值不解引用；销号核对在 free 前完成，复用后的操作使用存活 q。 */
static int check_real_malloc(void) {
    tracker_t t;
    tracker_init(&t);
    void *p = malloc(32);
    if (!p) return 1;
    tracker_add(&t, p);
    tracker_release(&t, p);
    if (tracker_alive(&t, p)) { printf("  FAIL: 销号后旧地址仍存活\n"); free(p); return 1; }
    free(p);

    void *tmp[16];
    int nt = 0;
    void *q = NULL;
    for (int i = 0; i < 16; i++) {
        void *r = malloc(32);
        if (!r) break;
        tmp[nt++] = r;
        if (r == p) { q = r; break; }
    }
    if (q) {
        if (!tracker_add(&t, q) || !tracker_alive(&t, q) || tracker_count(&t) != 1) {
            printf("  FAIL: 同址复用重登记状态错误\n");
            for (int j = 0; j < nt; j++) free(tmp[j]);
            return 1;
        }
        tracker_release(&t, q);
        if (tracker_alive(&t, q) || tracker_count(&t) != 0) {
            printf("  FAIL: 复用后再次销号状态错误\n");
            for (int j = 0; j < nt; j++) free(tmp[j]);
            return 1;
        }
    }
    for (int j = 0; j < nt; j++) free(tmp[j]);
    return 0;
}

/* 项3：10 万次交替，3 轮取最优；sanitizer 构建只报告不卡 25ms。 */
static int check_stress(void) {
    double best = 1e9;
    int end_bad = 0;
    for (int r = 0; r < 3; r++) {
        tracker_t t;
        tracker_init(&t);
        long long t0 = now_ns();
        for (int i = 0; i < ITERS; i++) {
            void *p = malloc(32);
            if (!p) return 1;
            tracker_add(&t, p);
            tracker_release(&t, p);
            free(p);
        }
        double ms = (now_ns() - t0) / 1e6;
        if (ms < best) best = ms;
        if (tracker_count(&t) != 0) end_bad = 1;
        printf("  stress round=%d elapsed_ms=%.4f\n", r + 1, ms);
    }
    int gate = SAN_BUILD ? 1 : (best <= LIMIT_MS && !end_bad);
    printf("  TEST_STRESS_TAIL iterations=%d best_ms=%.4f limit_ms=%.1f sanitizer=%d verdict=%s\n",
           ITERS, best, LIMIT_MS, SAN_BUILD, gate ? "PASS" : "FAIL");
    return gate ? 0 : 1;
}

int main(void) {
    printf("== test_tracker: TMAX=%d sizeof(tracker_t)=%zu ==\n", TMAX, sizeof(tracker_t));

    int f1 = check_hazard();
    printf("[1] 旧地址销号后查不到/同址碰撞: %s (fails=%d)\n", f1 ? "FAIL" : "PASS", f1);

    int fr = check_random();
    printf("[1b] 固定种子随机序列全程核对: %s (fails=%d)\n", fr ? "FAIL" : "PASS", fr);

    int f2 = check_two_passes();
    printf("[2] 计数准确 + 两遍相等 + 同表重放清空: %s (fails=%d)\n", f2 ? "FAIL" : "PASS", f2);

    int fm = check_real_malloc();
    printf("[1c] 真实 malloc 同址复用: %s\n", fm ? "FAIL" : "PASS");

    int f3 = check_stress();
    printf("[3] 十万次交替 <=25ms: %s\n", f3 ? "FAIL" : (SAN_BUILD ? "PASS(sanitizer 不卡时)" : "PASS"));

    int f4 = (sizeof(tracker_t) <= 2048) ? 0 : 1;
    printf("[4] 表结构 %zu 字节 <= 2048（符号表量见 acceptance/item4_size_symbol.log）: %s\n",
           sizeof(tracker_t), f4 ? "FAIL" : "PASS");

    int total = f1 || fr || f2 || fm || f3 || f4;
    printf("tracker-test: [1]=%s [2]=%s [3]=%s [4]=%s => %s\n",
           (f1 || fr || fm) ? "FAIL" : "PASS",
           f2 ? "FAIL" : "PASS",
           f3 ? "FAIL" : "PASS",
           f4 ? "FAIL" : "PASS",
           total ? "FAIL" : "PASS");
    return total ? 1 : 0;
}
