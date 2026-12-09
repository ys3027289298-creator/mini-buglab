/* grow_check.c — 第二段验收：用检查工具（ASan+UBSan 构建）跑同一批键
 * 连续扩容 8 次，每轮都：
 *   1) htab_verify 检查桶数<=容量、下标归属、链环、计数不变量；
 *   2) 走上层接口 htab_get 核对 64 个键值；
 *   3) 直接遍历桶链收集 (key,val)，排序后算 FNV-1a 集合摘要，
 *      与写入前的对照表摘要逐轮比对——键集合必须完全相同。
 * 可选 --stress SECONDS 做反复 8 连扩的压测。
 * 输出：人类可读日志到 stdout；--json PATH 写机器可读结果。
 */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "hashtab.h"

#define MAX_KEYS 8192
#define MAX_ROUNDS 64

typedef struct { int k, v; } kv_t;

static double now_sec_f(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static uint64_t fnv1a(const void *p, size_t n, uint64_t h) {
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ULL; }
    return h;
}

static int cmp_kv(const void *a, const void *b) {
    int ka = ((const kv_t *)a)->k, kb = ((const kv_t *)b)->k;
    return (ka > kb) - (ka < kb);
}

/* 对一组 (key,val) 排序后求规范摘要；同样的键值集合必得同样摘要 */
static uint64_t digest_pairs(kv_t *pairs, int n) {
    qsort(pairs, (size_t)n, sizeof(kv_t), cmp_kv);
    uint64_t h = 0xcbf29ce484222325ULL;
    for (int i = 0; i < n; i++) h = fnv1a(&pairs[i].k, sizeof(int), h),
                               h = fnv1a(&pairs[i].v, sizeof(int), h);
    return h;
}

/* 遍历表内全部活跃桶链，收集元素；返回元素数 */
static int collect_table(const htab_t *t, kv_t *out, int max) {
    int n = 0;
    for (int i = 0; i < t->buckets_n && n < max; i++)
        for (const hent_t *e = t->buckets[i]; e; e = e->next) {
            out[n].k = e->key; out[n].v = e->val; n++;
        }
    return n;
}

typedef struct {
    int round;
    int buckets_before, buckets_after, capacity;
    int verify_rc;
    int found, missing, badval;
    int traversed;
    uint64_t digest;
    int digest_equal;
} round_rec_t;

/* 执行一轮完整核对；失败时打印原因并返回 1。verbose=0 时只在失败时输出
 * （压测模式每秒数万轮，不能逐轮打印）。 */
static int check_round(htab_t *t, int nkeys, const int *exp_val,
                       uint64_t baseline_digest, int round,
                       round_rec_t *rec, int verbose) {
    rec->round = round;
    /* buckets_before 由调用方在 htab_grow 之前记录 */
    int rc = htab_verify(t);
    rec->verify_rc = rc;
    rec->buckets_after = t->buckets_n;
    rec->capacity = htab_bucket_cap();

    int v, found = 0, missing = 0, badval = 0;
    for (int i = 0; i < nkeys; i++) {
        if (htab_get(t, i, &v)) {
            found++;
            if (v != exp_val[i]) badval++;
        } else missing++;
    }
    rec->found = found; rec->missing = missing; rec->badval = badval;

    kv_t pairs[MAX_KEYS];
    int tn = collect_table(t, pairs, MAX_KEYS);
    rec->traversed = tn;
    rec->digest = digest_pairs(pairs, tn);
    rec->digest_equal = (rec->digest == baseline_digest && tn == nkeys);

    if (verbose)
        printf("  grow #%d: buckets_n=%d cap=%d verify=%d | "
               "get found=%d/%d missing=%d badval=%d | traverse=%d digest=%016llx "
               "set_equal=%s\n",
               round, t->buckets_n, rec->capacity, rc, found, nkeys, missing,
               badval, tn, (unsigned long long)rec->digest,
               rec->digest_equal ? "YES" : "NO");

    if (rc != 0) { printf("  FAIL: htab_verify returned %d (invariant broken)\n", rc); return 1; }
    if (missing || badval || found != nkeys) {
        printf("  FAIL: query interface lost/mismatched keys (round %d)\n", round); return 1;
    }
    if (!rec->digest_equal) {
        printf("  FAIL: key set differs from baseline after grow #%d\n", round);
        return 1;
    }
    return 0;
}

static int run_once(int nkeys, int rounds, round_rec_t *recs, int write_json,
                    const char *json_path, const char *mode) {
    htab_t *t = calloc(1, sizeof(*t));
    if (!t) { perror("calloc"); return 2; }
    htab_init(t);

    int *exp_val = malloc((size_t)nkeys * sizeof(int));
    kv_t *base = malloc((size_t)nkeys * sizeof(kv_t));
    for (int i = 0; i < nkeys; i++) {
        if (htab_put(t, i, i * 2) != 1) { printf("FAIL: put %d\n", i); return 1; }
        exp_val[i] = i * 2;
        base[i].k = i; base[i].v = i * 2;
    }
    uint64_t baseline = digest_pairs(base, nkeys);
    free(base);

    printf("grow_check[%s]: sizeof(htab_t)=%zu bytes (%.2f KiB), "
           "cap=%d, keys=%d, rounds=%d, baseline_digest=%016llx\n",
           mode, sizeof(*t), sizeof(*t) / 1024.0, htab_bucket_cap(),
           nkeys, rounds, (unsigned long long)baseline);

    if (htab_verify(t) != 0) { printf("FAIL: initial verify\n"); free(t); return 1; }

    int fail = 0;
    for (int r = 1; r <= rounds; r++) {
        int before = t->buckets_n;
        htab_grow(t);
        round_rec_t *rec = &recs[r - 1];
        rec->buckets_before = before;
        if (check_round(t, nkeys, exp_val, baseline, r, rec, 1)) { fail = 1; break; }
    }

    if (write_json && json_path) {
        FILE *jf = fopen(json_path, "w");
        if (jf) {
            fprintf(jf, "{\n  \"mode\": \"%s\",\n  \"keys\": %d,\n  \"rounds\": %d,\n"
                        "  \"sizeof_htab\": %zu,\n  \"bucket_cap\": %d,\n"
                        "  \"baseline_digest\": \"%016llx\",\n  \"pass\": %s,\n"
                        "  \"rounds_detail\": [\n",
                    mode, nkeys, rounds, sizeof(*t), htab_bucket_cap(),
                    (unsigned long long)baseline, fail ? "false" : "true");
            for (int r = 0; r < rounds && r < MAX_ROUNDS; r++) {
                round_rec_t *q = &recs[r];
                fprintf(jf, "    {\"round\":%d,\"buckets_before\":%d,\"buckets_after\":%d,"
                            "\"capacity\":%d,\"verify_rc\":%d,\"found\":%d,\"missing\":%d,"
                            "\"badval\":%d,\"traversed\":%d,\"digest\":\"%016llx\","
                            "\"set_equal\":%s}%s\n",
                        q->round, q->buckets_before, q->buckets_after, q->capacity,
                        q->verify_rc, q->found, q->missing, q->badval, q->traversed,
                        (unsigned long long)q->digest,
                        q->digest_equal ? "true" : "false",
                        (r + 1 < rounds) ? "," : "");
            }
            fprintf(jf, "  ]\n}\n");
            fclose(jf);
        }
    }

    if (!fail)
        printf("STAGE2 RESULT: PASS — %d consecutive grows, all %d keys identical "
               "after every grow (bucket writes in bounds, verify clean)\n", rounds, nkeys);
    else
        printf("STAGE2 RESULT: FAIL\n");

    free(exp_val);
    free(t);
    return fail ? 1 : 0;
}

int main(int argc, char **argv) {
    int nkeys = 64, rounds = 8;
    double stress_sec = 0;
    const char *json_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--keys") && i + 1 < argc) nkeys = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--rounds") && i + 1 < argc) rounds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stress") && i + 1 < argc) stress_sec = atof(argv[++i]);
        else if (!strcmp(argv[i], "--json") && i + 1 < argc) json_path = argv[++i];
        else if (!strcmp(argv[i], "--help")) {
            printf("usage: %s [--keys N] [--rounds R] [--stress SECONDS] [--json PATH]\n", argv[0]);
            return 0;
        }
    }
    if (nkeys > MAX_KEYS || rounds > MAX_ROUNDS || nkeys < 1 || rounds < 1) {
        fprintf(stderr, "bad args: keys<=%d rounds<=%d\n", MAX_KEYS, MAX_ROUNDS);
        return 2;
    }

    static round_rec_t recs[MAX_ROUNDS];

    if (stress_sec <= 0)
        return run_once(nkeys, rounds, recs, json_path != NULL, json_path, "grow8");

    /* 压测：反复 写入 -> 8 连扩 -> 逐轮全量核对，直到时限 */
    htab_t *t = calloc(1, sizeof(*t));
    if (!t) { perror("calloc"); return 2; }
    int *exp_val = malloc((size_t)nkeys * sizeof(int));
    kv_t *base = malloc((size_t)nkeys * sizeof(kv_t));
    for (int i = 0; i < nkeys; i++) { exp_val[i] = i * 2; base[i].k = i; base[i].v = i * 2; }
    uint64_t baseline = digest_pairs(base, nkeys);
    free(base);

    double t0 = now_sec_f();
    uint64_t cycles = 0, grow_rounds_done = 0, key_checks = 0;
    int fail = 0;
    printf("stress: duration=%.0fs keys=%d grows/cycle=%d pid-ready\n", stress_sec, nkeys, rounds);
    while (now_sec_f() - t0 < stress_sec) {
        htab_init(t);
        for (int i = 0; i < nkeys; i++)
            if (htab_put(t, i, i * 2) != 1) { printf("STRESS FAIL put\n"); fail = 1; break; }
        if (fail) break;
        for (int r = 1; r <= rounds; r++) {
            htab_grow(t);
            round_rec_t rec;
            memset(&rec, 0, sizeof rec);
            if (check_round(t, nkeys, exp_val, baseline, r, &rec, 0)) { fail = 1; break; }
            grow_rounds_done++;
            key_checks += (uint64_t)nkeys * 2; /* get 核对 + 遍历收集 */
        }
        if (fail) break;
        cycles++;
        if (cycles % 100000 == 0)
            printf("stress progress: cycles=%llu grow_rounds=%llu elapsed=%.1fs failures=0\n",
                   (unsigned long long)cycles, (unsigned long long)grow_rounds_done,
                   now_sec_f() - t0);
        fflush(stdout);
    }
    double dur = now_sec_f() - t0;
    printf("STRESS RESULT: %s cycles=%llu grow_rounds=%llu key_checks~=%llu "
           "duration=%.1fs failures=%d\n",
           fail ? "FAIL" : "PASS", (unsigned long long)cycles,
           (unsigned long long)grow_rounds_done, (unsigned long long)key_checks, dur, fail);
    if (json_path) {
        FILE *jf = fopen(json_path, "w");
        if (jf) {
            fprintf(jf, "{\n  \"mode\": \"stress\",\n  \"keys\": %d,\n  \"rounds_per_cycle\": %d,\n"
                        "  \"requested_seconds\": %.0f,\n  \"duration_s\": %.3f,\n"
                        "  \"cycles\": %llu,\n  \"grow_rounds\": %llu,\n"
                        "  \"key_checks_approx\": %llu,\n  \"failures\": %d,\n"
                        "  \"pass\": %s\n}\n",
                    nkeys, rounds, stress_sec, dur, (unsigned long long)cycles,
                    (unsigned long long)grow_rounds_done,
                    (unsigned long long)key_checks, fail, fail ? "false" : "true");
            fclose(jf);
        }
    }
    free(exp_val); free(t);
    return fail ? 1 : 0;
}
