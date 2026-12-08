#include "walker.h"

#include <string.h>

/* 递归解析：遇到 '/' 就往下一层，遇到 ',' 就停在本层的下一个 */
static int walk(const char **pp, int depth, visit_fn fn) {
    const char *p = *pp;
    char name[64];
    while (*p) {
        if (*p == ',') { p++; continue; }
        if (*p == '/') { p++; if (walk(&p, depth + 1, fn)) return 1; continue; }
        size_t n = 0;
        while (*p && *p != ',' && *p != '/' && n < sizeof name - 1) name[n++] = *p++;
        name[n] = '\0';
        if (n && fn(name, depth)) return 1;
    }
    *pp = p;
    return 0;
}

int walk_tree(const char *spec, visit_fn fn) {
    const char *p = spec;
    return walk(&p, 0, fn);
}
