#include <stddef.h>

/* 目录树遍历：按深度优先列出所有名字，回调返回非零表示停止。 */
typedef int (*visit_fn)(const char *name, int depth);

/* 在给定的树描述里遍历；树用 "a/b,c" 这种扁平串表示，'/' 表示下钻 */
int walk_tree(const char *spec, visit_fn fn);
