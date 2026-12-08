#ifndef WALKER_STORE_H
#define WALKER_STORE_H

#include <stdio.h>

/*
 * 目录表存储：服务端遍历树时把每个节点落成一行，按访问顺序写入 TSV。
 * 每行三列：seq<TAB>depth<TAB>name
 *   seq   从 0 开始的访问序号（两遍遍历必须逐行一致）
 *   depth 层深，根为 0（前端按这一列分层渲染、统计每层节点数）
 *   name  节点名
 */

struct walker_store {
    FILE *fp;
    char *dir;
    char *path;
    long seq;
    int max_depth;
    /* 每层节点数的动态计数表 */
    long *per_level;
    size_t per_level_cap;
};

/* 在 dir 下创建目录表（文件名固定 dir_table.tsv），失败返回 -1 */
int walker_store_open(struct walker_store *st, const char *dir);

/* 追加一个节点；与 walk_tree 的 visit_fn 同签名，可直接当回调传入 */
int walker_store_append(const char *name, int depth, void *ctx);

/* 收尾：关闭文件，把每层节点数汇总写到 dir/level_counts.tsv */
int walker_store_close(struct walker_store *st);

#endif
