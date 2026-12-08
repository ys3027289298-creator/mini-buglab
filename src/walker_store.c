#define _POSIX_C_SOURCE 200809L

#include "walker_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

int walker_store_open(struct walker_store *st, const char *dir) {
    /* EEXIST（目录已在）可接受，其余 mkdir 错误在 fopen 时自然暴露 */
    (void)mkdir(dir, 0755);

    st->dir = strdup(dir);
    st->path = NULL;
    if (st->dir == NULL)
        return -1;
    size_t plen = strlen(dir) + 32;
    st->path = malloc(plen);
    if (st->path == NULL) {
        free(st->dir);
        st->dir = NULL;
        return -1;
    }
    snprintf(st->path, plen, "%s/dir_table.tsv", dir);

    st->fp = fopen(st->path, "w");
    if (st->fp == NULL) {
        free(st->path);
        free(st->dir);
        st->path = NULL;
        st->dir = NULL;
        return -1;
    }
    if (setvbuf(st->fp, NULL, _IOFBF, 1 << 16) != 0) { /* 大块缓冲，便于计时组 */
        /* 缓冲设置失败不影响正确性，继续 */
    }
    st->seq = 0;
    st->max_depth = -1;
    st->per_level_cap = 256;
    st->per_level = calloc(st->per_level_cap, sizeof *st->per_level);
    if (st->per_level == NULL) {
        fclose(st->fp);
        free(st->path);
        free(st->dir);
        return -1;
    }
    return 0;
}

int walker_store_append(const char *name, int depth, void *ctx) {
    struct walker_store *st = ctx;
    if ((size_t)depth >= st->per_level_cap) {
        size_t ncap = st->per_level_cap;
        while ((size_t)depth >= ncap)
            ncap += ncap / 2;
        long *nl = realloc(st->per_level, ncap * sizeof *nl);
        if (nl == NULL)
            return 1; /* 回调非零：让遍历停下来并上报失败 */
        memset(nl + st->per_level_cap, 0,
               (ncap - st->per_level_cap) * sizeof *nl);
        st->per_level = nl;
        st->per_level_cap = ncap;
    }
    st->per_level[depth]++;
    if (depth > st->max_depth)
        st->max_depth = depth;

    if (fprintf(st->fp, "%ld\t%d\t%s\n", st->seq, depth, name) < 0)
        return 1;
    st->seq++;
    return 0;
}

int walker_store_close(struct walker_store *st) {
    if (fclose(st->fp) != 0)
        return -1;

    size_t len = strlen(st->dir) + 32;
    char *lpath = malloc(len);
    if (lpath == NULL)
        return -1;
    snprintf(lpath, len, "%s/level_counts.tsv", st->dir);

    FILE *lf = fopen(lpath, "w");
    int rc = 0;
    if (lf == NULL) {
        rc = -1;
    } else {
        for (int d = 0; d <= st->max_depth; d++)
            fprintf(lf, "%d\t%ld\n", d, st->per_level[d]);
        if (fclose(lf) != 0)
            rc = -1;
    }
    free(lpath);
    free(st->per_level);
    free(st->path);
    free(st->dir);
    st->per_level = NULL;
    st->path = NULL;
    st->dir = NULL;
    return rc;
}
