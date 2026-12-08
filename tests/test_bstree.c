#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "bstree.h"

/* 验收四项，各记各的，互不补偿：
 *   1. 删除后遍历统计，剩余键数 = 插入数 - 删除数，丢失数必须为 0；
 *      同一棵树连删三个节点，每次删完全量遍历，键集合逐次只少被删的那个键。
 *   2. 单次删除耗时：中位数 <= 300ns 达标；<= 400ns 且零丢失算允许的权衡。
 *   3. 删除后中序遍历相邻元素逐个比较，必须严格递增。
 *   4. 连续插删 10000 次整批计时 <= 5ms。
 */

static long long now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* 中序遍历，按键值升序回调；返回访问到的节点数。 */
static int inorder(node_t *r, int *out, int cap, int *k) {
    if (!r) return 0;
    int n = inorder(r->l, out, cap, k);
    if (*k < cap) out[(*k)++] = r->key;
    n++;
    n += inorder(r->r, out, cap, k);
    return n;
}

/* 收集两棵子树都有的节点键值 */
static void collect_two_child(node_t *r, int *out, int cap, int *k) {
    if (!r) return;
    collect_two_child(r->l, out, cap, k);
    if (r->l && r->r && *k < cap) out[(*k)++] = r->key;
    collect_two_child(r->r, out, cap, k);
}

static int cmpi(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

/* 判断遍历得到的集合是否恰好等于期望集合（期望已排序） */
static int set_equal(const int *got, int n, const int *want, int m) {
    if (n != m) return 0;
    for (int i = 0; i < n; i++) if (got[i] != want[i]) return 0;
    return 1;
}

/* ---- 第 1 项：删除后遍历统计 ---- */
static int part1_traversal(void) {
    int fail = 0;

    /* 15 个键，先插成每个中间节点都有两棵子树的形状 */
    static const int order[15] = {8,4,12,2,6,10,14,1,3,5,7,9,11,13,15};
    node_t pool[15];
    for (int i = 0; i < 15; i++) { pool[i].key = order[i]; pool[i].l = pool[i].r = 0; }
    node_t *root = 0;
    for (int i = 0; i < 15; i++) bst_insert(&root, &pool[i]);

    int before[15], nb = 0, kb = 0;
    inorder(root, before, 15, &kb);
    nb = kb;

    int erased = 0;
    if (bst_erase(&root, 8)) erased = 1;    /* 8 的左右子树都非空 */
    int after[15], na = 0, ka = 0;
    inorder(root, after, 15, &ka);
    na = ka;

    int want[15], nw = 0;
    for (int i = 0; i < nb; i++) if (before[i] != 8) want[nw++] = before[i];

    int found = 0;
    for (int i = 0; i < nb; i++) if (before[i] != 8 && bst_find(root, before[i])) found++;
    int missing = nb - erased - na;
    printf("bstree item1: inserted=%d erased=%d traversed=%d found=%d missing=%d set_exact=%d\n",
           nb, erased, na, found, missing, set_equal(after, na, want, nw));
    if (erased != 1 || missing != 0 || found != nw || !set_equal(after, na, want, nw)) fail = 1;

    /* 同一棵树连删三个节点（每个删时都有两棵子树），每次全量遍历核对 */
    node_t pool2[15];
    for (int i = 0; i < 15; i++) { pool2[i].key = order[i]; pool2[i].l = pool2[i].r = 0; }
    node_t *root2 = 0;
    for (int i = 0; i < 15; i++) bst_insert(&root2, &pool2[i]);

    int want2[15], nw2 = 0;
    for (int i = 0; i < 15; i++) want2[nw2++] = order[i];
    qsort(want2, nw2, sizeof want2[0], cmpi);

    const int del[3] = {8, 4, 12};
    int prev[15], np = nw2;
    for (int i = 0; i < np; i++) prev[i] = want2[i];
    for (int step = 0; step < 3; step++) {
        int ok_del = bst_erase(&root2, del[step]);
        int cur[15], nc = 0, kc = 0;
        inorder(root2, cur, 15, &kc);
        nc = kc;
        /* 期望 = 上一步集合去掉这次删的键 */
        int exp[15], ne = 0;
        for (int i = 0; i < np; i++) if (prev[i] != del[step]) exp[ne++] = prev[i];
        int lost_here = np - ok_del - nc;
        printf("bstree item1: delete#%d key=%d ok=%d traversed=%d expected=%d missing_here=%d set_exact=%d\n",
               step + 1, del[step], ok_del, nc, ne, lost_here, set_equal(cur, nc, exp, ne));
        if (!ok_del || lost_here != 0 || !set_equal(cur, nc, exp, ne)) fail = 1;
        for (int i = 0; i < nc; i++) prev[i] = cur[i];
        np = nc;
    }
    printf("bstree item1: %s\n", fail ? "FAIL" : "PASS (missing=0)");
    return fail;
}

/* ---- 第 3 项：删除后中序遍历相邻比较 ---- */
static int part3_ordered(void) {
    static const int order[15] = {8,4,12,2,6,10,14,1,3,5,7,9,11,13,15};
    node_t pool[15];
    for (int i = 0; i < 15; i++) { pool[i].key = order[i]; pool[i].l = pool[i].r = 0; }
    node_t *root = 0;
    for (int i = 0; i < 15; i++) bst_insert(&root, &pool[i]);

    const int del[3] = {8, 4, 12};
    for (int i = 0; i < 3; i++) bst_erase(&root, del[i]);

    int a[15], n = 0, k = 0;
    inorder(root, a, 15, &k);
    n = k;
    int bad = 0;
    for (int i = 1; i < n; i++) if (!(a[i - 1] < a[i])) bad++;
    printf("bstree item3: count=%d adjacent_bad=%d\n", n, bad);
    printf("bstree item3: %s\n", (bad == 0 && n == 12) ? "PASS" : "FAIL");
    return (bad == 0 && n == 12) ? 0 : 1;
}

/* 建一棵 1023 键的平衡树（中位优先插入），每个节点都可能有两棵子树 */
static void build_bal(node_t **root, node_t *pool, int lo, int hi) {
    if (lo > hi) return;
    int mid = lo + (hi - lo) / 2;
    bst_insert(root, &pool[mid]);
    build_bal(root, pool, lo, mid - 1);
    build_bal(root, pool, mid + 1, hi);
}

/* ---- 第 2 项：单次删除耗时 ---- */
/* 第 1 项记录的“零丢失”事实。400ns 放宽线只在零丢失成立时开通，
 * 这是需求里写明的权衡，不是两项互相补偿：第 1 项自己的结论不改。 */
static int zero_loss_recorded = 0;

static int part2_single_delete(void) {
    enum { N = 1023, TRIALS = 200 };
    node_t *pool = malloc(sizeof *pool * N);
    node_t *root = 0;
    for (int i = 0; i < N; i++) { pool[i].key = i; pool[i].l = pool[i].r = 0; }
    build_bal(&root, pool, 0, N - 1);

    int cands[N], nk = 0;
    collect_two_child(root, cands, N, &nk);
    printf("bstree item2: tree_keys=%d two_child_nodes=%d\n", N, nk);
    if (nk < TRIALS) { printf("bstree item2: FAIL (not enough two-child nodes)\n"); free(pool); return 1; }

    long long *t = malloc(sizeof *t * TRIALS);
    for (int trial = 0; trial < TRIALS; trial++) {
        /* 每次从同一初始形状重建，计时只包住一次 erase */
        root = 0;
        for (int i = 0; i < N; i++) pool[i].l = pool[i].r = 0;
        build_bal(&root, pool, 0, N - 1);
        int key = cands[trial % nk];
        long long t0 = now_ns();
        bst_erase(&root, key);
        long long t1 = now_ns();
        t[trial] = t1 - t0;
    }

    qsort(t, TRIALS, sizeof t[0], cmpi);
    long long med = t[TRIALS / 2];
    long long p95 = t[(int)(TRIALS * 0.95)];
    long long mx = t[TRIALS - 1];
    long long sum = 0;
    for (int i = 0; i < TRIALS; i++) sum += t[i];
    long long mean = sum / TRIALS;

    printf("bstree item2: median=%lldns p95=%lldns max=%lldns mean=%lldns\n", med, p95, mx, mean);
    const char *verdict;
    int fail;
    if (med <= 300) { verdict = "PASS"; fail = 0; }
    else if (med <= 400 && zero_loss_recorded) { verdict = "PASS (tradeoff <=400ns, zero loss)"; fail = 0; }
    else { verdict = "FAIL"; fail = 1; }
    printf("bstree item2: %s (target<=300ns)\n", verdict);
    free(t); free(pool);
    return fail;
}

/* ---- 第 4 项：连续插删 10000 次整批计时 ---- */
static int part4_batch(void) {
    enum { BASE = 15, OPS = 10000 };
    node_t pool[BASE + 1];
    node_t *root = 0;
    for (int i = 0; i < BASE; i++) { pool[i].key = i * 2; pool[i].l = pool[i].r = 0; bst_insert(&root, &pool[i]); }
    node_t *spare = &pool[BASE];
    spare->l = spare->r = 0;

    long long t0 = now_ns();
    for (int i = 0; i < OPS; i++) {
        spare->key = 1000 + i;
        bst_insert(&root, spare);
        bst_erase(&root, spare->key);
    }
    long long t1 = now_ns();
    long long total = t1 - t0;

    int a[BASE + 1], n = 0, k = 0;
    inorder(root, a, BASE + 1, &k);
    n = k;
    printf("bstree item4: ops=%d total=%lldns (%.3fms) per_op=%lldns tree_after=%d\n",
           OPS, total, total / 1e6, total / OPS, n);
    int fail = (total > 5000000LL || n != BASE);
    printf("bstree item4: %s (target<=5ms)\n", fail ? "FAIL" : "PASS");
    return fail;
}

int main(void) {
    int f1 = part1_traversal();
    zero_loss_recorded = !f1;
    int f2 = part2_single_delete();
    int f3 = part3_ordered();
    int f4 = part4_batch();
    int fail = f1 || f2 || f3 || f4;
    printf("bstree summary: item1=%s item2=%s item3=%s item4=%s\n",
           f1 ? "MISSING" : "OK", f2 ? "MISSING" : "OK",
           f3 ? "MISSING" : "OK", f4 ? "MISSING" : "OK");
    return fail;
}
