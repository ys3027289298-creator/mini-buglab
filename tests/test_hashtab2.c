#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "hashtab2.h"

/* 四项验收各自独立判定、各出一份结论；不合并、不加权、不设总分。
 *
 * 表在服务端内存，键值落数据库的对照表：这里用程序内的 expected[] 扮演
 * 对照表，查询全部走上层接口 htab2_get，判定全部由遍历统计得出。
 * 判定只走公开接口，不直接读写槽位状态。
 *
 * 键空间 64；k 与 k+32 落在同一个基桶，天然形成探测链。
 * 每轮写入删除序列由固定种子生成，两遍看到的是同一段序列。 */

#define KEYS      64
#define OPS       256
#define LIVE_CAP  16     /* 控制装载率 ~50%，让探测链有长度但不过载 */
#define ROUNDS    100
#define LOSS_CAP  0
#define QUERY_CAP_NS 260 /* 200ns 基准放宽到 260ns，换墓碑继续探测 */
#define BURST_DEL 10
#define BURST_GET 10000
#define BURST_CAP_NS 2000000LL
#define CHAIN_CAP 3.0

typedef struct {
    int key;
    int del;   /* 0=put 1=del */
} op_t;

static op_t ops[ROUNDS][OPS];

/* 用固定种子生成第 r 轮的序列；用 expected 计数控制装载率，
   保证同一段序列重放两次时每一步的结果完全一致。 */
static void gen(int r) {
    static unsigned x;
    int live[KEYS] = {0};
    int nlive = 0;
    x = (unsigned)r * 2654435761u + 1u;
    for (int i = 0; i < OPS; i++) {
        x = x * 1103515245u + 12345u;
        unsigned pick = x % (unsigned)KEYS;
        int want_del = (i % 3 == 2) || (nlive >= LIVE_CAP && x % 2);
        if (want_del && nlive > 0) {
            /* 从当前应存在的键里挑一个删，制造墓碑 */
            int v = (int)pick;
            for (int s = 0; s < KEYS; s++) {
                int cand = (int)((pick + (unsigned)s) % KEYS);
                if (live[cand]) { v = cand; break; }
            }
            ops[r][i].key = v;
            ops[r][i].del = 1;
            live[v] = 0;
            nlive--;
        } else {
            int k = (int)pick;
            ops[r][i].key = k;
            ops[r][i].del = 0;
            if (!live[k]) { live[k] = 1; nlive++; }
        }
    }
}

/* 把第 r 轮序列应用到 t 上，expected 从传入的当前状态出发更新，
   w/d 累加实际成功的“首次插入”与“删除”次数。 */
static void apply(int r, htab2_t *t, int expected[KEYS],
                  int *w, int *d, int *put_fail, int *del_fail) {
    for (int i = 0; i < OPS; i++) {
        int k = ops[r][i].key;
        if (ops[r][i].del) {
            if (!expected[k]) {
                (*del_fail)++;    /* 序列只会删已知在的键，不该出现 */
            } else if (htab2_del(t, k)) {
                (*d)++;
            } else {
                (*del_fail)++;    /* 本应可查却删不掉，缺陷的表现之一 */
            }
            /* 无论删成没删成，期望集合里它都不再存在：
               这正是要让第 1 项统计去发现的差异 */
            expected[k] = 0;
        } else {
            if (expected[k]) {
                htab2_put(t, k, k * 3);   /* 更新，不计入写入 */
            } else if (htab2_put(t, k, k * 3)) {
                (*w)++;
                expected[k] = 1;
            } else {
                (*put_fail)++;
            }
        }
    }
}

/* 遍历统计：命中数、本应可查却查不到数、被删却仍查得到数。 */
static void survey(htab2_t *t, const int expected[KEYS],
                   int *hit, int *lost, int *ghost) {
    int h = 0, l = 0, g = 0;
    for (int k = 0; k < KEYS; k++) {
        int v = -1;
        int got = htab2_get(t, k, &v);
        if (got) {
            if (expected[k] && v == k * 3) h++;
            if (!expected[k]) g++;
        } else if (expected[k]) {
            l++;
        }
    }
    *hit = h;
    *lost = l;
    *ghost = g;
}

static long long ns_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* ---------- 第 1 项：删除后可查键不丢，统计 = 写入 - 删除 ---------- */

static int item1(void) {
    int ok = 1;
    printf("\n[1] 删除后同链其余键可查 / 遍历统计 = 写入 - 删除\n");
    /* 稳定复现的最小序列：0、32、64 落在槽 0,1,2，删中间那个 */
    int mini = 1;
    {
        static htab2_t t;
        htab2_init(&t);
        int v = -1;
        htab2_put(&t, 0, 0);
        htab2_put(&t, 32, 96);
        htab2_put(&t, 64, 192);
        if (!(htab2_get(&t, 64, &v) && v == 192)) mini = 0;
        if (!htab2_del(&t, 32)) mini = 0;
        v = -1;
        if (!(htab2_get(&t, 0, &v) && v == 0)) mini = 0;
        v = -1;
        if (!(htab2_get(&t, 64, &v) && v == 192)) mini = 0;
        printf("  最小复现(删32后查0/64): %s\n", mini ? "PASS" : "FAIL");
        if (!mini) ok = 0;
    }

    int total_lost = 0, total_ghost = 0, mismatch = 0, twopass_bad = 0;
    int total_putfail = 0, total_delfail = 0;
    for (int r = 0; r < ROUNDS; r++) {
        static htab2_t t;
        int expected[KEYS] = {0};
        int wa = 0, da = 0, pf = 0, df = 0;

        /* 第一遍：首轮前后分别统计，验证等式 统计 = 写入 - 删除 */
        int hit0, lost0, ghost0;
        htab2_init(&t);
        survey(&t, expected, &hit0, &lost0, &ghost0);
        apply(r, &t, expected, &wa, &da, &pf, &df);
        int hit_a, lost_a, ghost_a;
        survey(&t, expected, &hit_a, &lost_a, &ghost_a);
        total_lost += lost_a;
        total_ghost += ghost_a;
        total_putfail += pf;
        total_delfail += df;
        if (hit_a != wa - da) {
            mismatch++;
            printf("  样本 %2d 统计=%d 写入-删除=%d MISMATCH\n", r, hit_a, wa - da);
        }

        /* 可查集合快照 A */
        int setA[KEYS] = {0};
        for (int k = 0; k < KEYS; k++) {
            int v = -1;
            setA[k] = htab2_get(&t, k, &v);
        }

        /* 第二遍：同一张表上把同一段序列再跑一遍，比较可查集合 */
        int wb = 0, db = 0, pfb = 0, dfb = 0;
        apply(r, &t, expected, &wb, &db, &pfb, &dfb);
        int set_bad = 0;
        for (int k = 0; k < KEYS; k++) {
            int v = -1;
            int gb = htab2_get(&t, k, &v);
            if (setA[k] != gb) set_bad = 1;
        }
        if (set_bad) {
            twopass_bad++;
            printf("  样本 %2d 两遍可查集合不一致\n", r);
        }
    }
    printf("  汇总: 查不到=%d (上限 %d)  被删仍可查=%d  统计等式不符=%d/%d  两遍集合不一致=%d/%d  删除失败=%d 写入失败=%d\n",
           total_lost, LOSS_CAP, total_ghost, mismatch, ROUNDS, twopass_bad, ROUNDS,
           total_delfail, total_putfail);
    if (total_lost > LOSS_CAP || total_ghost > 0 || mismatch > 0 ||
        twopass_bad > 0 || total_delfail > 0 || total_putfail > 0)
        ok = 0;
    printf("  结论: %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

/* ---------- 第 2 项：删除后单次查询 <= 260 ns ---------- */

static int item2(void) {
    int ok = 1;
    printf("\n[2] 删除后单次查询 <= %d ns（200ns + 60ns 墓碑权衡）\n", QUERY_CAP_NS);

    double worst = 0.0;
    int worst_r = -1, bad_stats = 0;
    for (int r = 0; r < ROUNDS; r++) {
        static htab2_t t;
        int expected[KEYS] = {0};
        int u = 0, un = 0, pf = 0, df = 0;

        /* 统计段：先遍历核对可查键数与集合 */
        htab2_init(&t);
        apply(r, &t, expected, &u, &un, &pf, &df);
        int hit, lost, ghost;
        survey(&t, expected, &hit, &lost, &ghost);
        if (lost > 0 || ghost > 0 || hit == 0) {
            ok = 0;
            bad_stats++;
            printf("  样本 %2d 统计段不合格 hit=%d lost=%d ghost=%d\n", r, hit, lost, ghost);
        }

        /* 计时段：只跑查询；查询总量取到 10 万次以上，摊薄计时噪声 */
        int reps = 100000 / hit + 1;
        double best = 1e18;
        for (int rep = 0; rep < 3; rep++) {
            long long t0 = ns_now();
            for (int q = 0; q < reps; q++)
                for (int k = 0; k < KEYS; k++) {
                    int v = -1;
                    if (expected[k]) htab2_get(&t, k, &v);
                }
            long long dt = ns_now() - t0;
            double per = (double)dt / (double)(reps * hit);
            if (per < best) best = per;
        }
        if (best > worst) { worst = best; worst_r = r; }
        if (best > (double)QUERY_CAP_NS) ok = 0;
    }
    printf("  统计段: 不合格轮数 %d/%d（可查集合不完整或有幽灵命中）\n", bad_stats, ROUNDS);
    printf("  计时段: 最差样本 %d 为 %.1f ns/query  上限 %d ns\n", worst_r, worst, QUERY_CAP_NS);
    printf("  结论: %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

/* ---------- 第 3 项：连删十个再查一万次 <= 2 ms，样本取自批量 ---------- */

static int item3(void) {
    int ok = 1;
    printf("\n[3] 连删 %d 个后查 %d 次 <= 2 ms（取自批量样本）\n", BURST_DEL, BURST_GET);
    long long best = 0x7fffffffffffffffLL, worst = 0;
    int worst_miss = 0, checked = 0, miss_samples = 0;

    for (int r = 0; r < ROUNDS; r++) {
        static htab2_t t;
        int expected[KEYS] = {0};
        int u = 0, un = 0, pf = 0, df = 0;
        htab2_init(&t);
        apply(r, &t, expected, &u, &un, &pf, &df);
        int got = 0;
        for (int i = 0; i < OPS && got < BURST_DEL; i++) {
            int k = ops[r][i].key;
            if (!ops[r][i].del && expected[k] && htab2_del(&t, k)) {
                expected[k] = 0;
                got++;
            }
        }
        int live_n = 0;
        for (int k = 0; k < KEYS; k++) if (expected[k]) live_n++;
        if (got < BURST_DEL || live_n == 0) continue;

        int miss = 0;
        long long sink = 0;
        long long t0 = ns_now();
        for (int q = 0; q < BURST_GET; q++) {
            int k = q % KEYS;
            while (!expected[k]) k = (k + 1) % KEYS;
            int v = -1;
            if (!htab2_get(&t, k, &v)) miss++;
            else sink += v;
        }
        long long dt = ns_now() - t0;
        if (dt < best) best = dt;
        if (dt > worst) { worst = dt; worst_miss = miss; }
        if (miss != 0) miss_samples++;
        if (miss != 0 || dt > BURST_CAP_NS) ok = 0;
        checked++;
        (void)sink;
    }
    printf("  合格样本 %d/%d  最慢一次 %.3f ms  最快一次 %.3f ms  上限 %.3f ms\n",
           checked, ROUNDS, (double)worst / 1e6, (double)best / 1e6,
           (double)BURST_CAP_NS / 1e6);
    printf("  出现查不到的样本 %d/%d  最慢样本查不到 %d 次\n",
           miss_samples, checked, worst_miss);
    printf("  结论: %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

/* ---------- 第 4 项：平均探测链长 <= 3 ---------- */

static int item4(void) {
    int ok = 1;
    printf("\n[4] 平均探测链长 <= 3（查询时累加探测步数后平均）\n");
    double worst = 0.0;
    int worst_r = -1, total_q = 0;
    for (int r = 0; r < ROUNDS; r++) {
        static htab2_t t;
        int expected[KEYS] = {0};
        int u = 0, un = 0, pf = 0, df = 0;
        htab2_init(&t);
        apply(r, &t, expected, &u, &un, &pf, &df);

        int q0 = t.probe_queries;
        unsigned long s0 = t.probe_steps;
        for (int k = 0; k < KEYS; k++) {
            int v = -1;
            if (expected[k]) htab2_get(&t, k, &v);
        }
        unsigned long dq = (unsigned long)(t.probe_queries - q0);
        unsigned long ds = t.probe_steps - s0;
        double avg = dq ? (double)ds / (double)dq : 0.0;
        total_q += (int)dq;
        if (avg > worst) { worst = avg; worst_r = r; }
        if (avg > CHAIN_CAP) {
            ok = 0;
            printf("  样本 %2d 平均链长 %.3f > %.1f\n", r, avg, CHAIN_CAP);
        }
    }
    printf("  共 %d 次查询  最差样本 %d 平均链长 %.3f  上限 %.1f\n",
           total_q, worst_r, worst, CHAIN_CAP);
    if (total_q <= 0) {
        ok = 0;
        printf("  没有任何键可查，平均链长无法确认\n");
    }
    printf("  结论: %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

int main(void) {
    for (int r = 0; r < ROUNDS; r++) gen(r);

    int ok1 = item1();
    int ok2 = item2();
    int ok3 = item3();
    int ok4 = item4();

    printf("\n每项单独结论: [1]=%s [2]=%s [3]=%s [4]=%s\n",
           ok1 ? "PASS" : "FAIL", ok2 ? "PASS" : "FAIL",
           ok3 ? "PASS" : "FAIL", ok4 ? "PASS" : "FAIL");
    return (ok1 && ok2 && ok3 && ok4) ? 0 : 1;
}
