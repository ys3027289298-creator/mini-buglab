#define _POSIX_C_SOURCE 200809L

/*
 * walker_parity.c —— 显式栈实现 vs 旧递归实现的遍历顺序等价性对照
 *
 * 同一棵树（含深链、宽树、逗号/斜杠混合、长名字截断等形状）分别用两套实现遍历，
 * 逐节点比较 (depth, name) 序列与计数。完全一致才返回 0。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "walker.h"

struct rec { char *name; int depth; };
struct seq { struct rec *r; size_t n, cap; };

static void seq_push(struct seq *s, const char *name, int depth) {
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 64;
        s->r = realloc(s->r, s->cap * sizeof *s->r);
    }
    s->r[s->n].name = strdup(name);
    s->r[s->n].depth = depth;
    s->n++;
}

/* ---- 旧递归实现（原样照搬修复前的 walker.c）---- */
static int rec_walk(const char **pp, int depth, struct seq *s) {
    const char *p = *pp;
    char name[64];
    while (*p) {
        if (*p == ',') { p++; continue; }
        if (*p == '/') { p++; if (rec_walk(&p, depth + 1, s)) return 1; continue; }
        size_t n = 0;
        while (*p && *p != ',' && *p != '/' && n < sizeof name - 1) name[n++] = *p++;
        name[n] = '\0';
        if (n) seq_push(s, name, depth);
    }
    *pp = p;
    return 0;
}

/* ---- 新实现的收集回调 ---- */
static struct seq *g_s;
static int new_cb(const char *name, int depth) { seq_push(g_s, name, depth); return 0; }

static int compare(const char *label, const char *spec) {
    struct seq old = {0}, neu = {0};
    const char *p = spec;
    rec_walk(&p, 0, &old);
    g_s = &neu;
    walk_tree(spec, new_cb);

    int ok = (old.n == neu.n);
    size_t first = (size_t)-1;
    if (ok) {
        for (size_t i = 0; i < old.n; i++) {
            if (old.r[i].depth != neu.r[i].depth ||
                strcmp(old.r[i].name, neu.r[i].name) != 0) {
                ok = 0; first = i; break;
            }
        }
    }
    printf("[%s] recursive=%zu explicit=%zu  %s\n", label, old.n, neu.n,
           ok ? "IDENTICAL" : "MISMATCH");
    if (!ok && first != (size_t)-1)
        printf("   first diff at %zu: rec(d=%d,%s) vs exp(d=%d,%s)\n",
               first, old.r[first].depth, old.r[first].name,
               neu.r[first].depth, neu.r[first].name);

    for (size_t i = 0; i < old.n; i++) free(old.r[i].name);
    for (size_t i = 0; i < neu.n; i++) free(neu.r[i].name);
    free(old.r); free(neu.r);
    return ok ? 0 : 1;
}

int main(void) {
    int fails = 0;

    /* 基础形状 */
    fails += compare("simple", "a/b,c");
    fails += compare("nested", "a/b,c/d");
    fails += compare("siblings", "root/a,b,c,d,e");
    fails += compare("deep-mix", "a/b/c,d/e/f,g");

    /* 深链（递归版在此深度仍安全，可直接对照）*/
    {
        int depth = 3000;
        char *s = malloc((size_t)depth * 2 + 2);
        size_t o = 0;
        for (int i = 0; i < depth; i++) { s[o++] = 'a'; s[o++] = '/'; }
        s[o++] = 'z'; s[o] = '\0';
        fails += compare("chain3000", s);
        free(s);
    }

    /* 宽树：数千兄弟 */
    {
        size_t n = 5000;
        char *s = malloc(n * 12 + 16);
        size_t o = (size_t)sprintf(s, "r/");
        for (size_t i = 0; i < n - 1; i++)
            o += (size_t)sprintf(s + o, "%sn%zu", i ? "," : "", i);
        fails += compare("wide5000", s);
        free(s);
    }

    /* 长名字触发 64 字节截断路径 */
    {
        char longname[200];
        memset(longname, 'x', sizeof longname - 1);
        longname[sizeof longname - 1] = '\0';
        size_t cap = strlen(longname) * 2 + 16;
        char *spec = malloc(cap);
        snprintf(spec, cap, "%s/%s,short", longname, longname);
        fails += compare("longname-trunc", spec);
        free(spec);
    }

    /* 边界：空串、单节点、连续分隔符 */
    fails += compare("empty", "");
    fails += compare("single", "only");
    fails += compare("double-slash", "a//b");
    fails += compare("double-comma", "a,,b");

    printf("\nparity: %s\n", fails == 0 ? "ALL IDENTICAL" : "FAILURES PRESENT");
    return fails == 0 ? 0 : 1;
}
