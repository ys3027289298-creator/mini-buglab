#include <stddef.h>

/* 二叉搜索树：插入、删除、查找。 */
typedef struct node {
    int key;
    struct node *l, *r;
} node_t;

void  bst_insert(node_t **root, node_t *n);
node_t *bst_find(node_t *root, int key);
/* 删除成功返回 1，键不存在返回 0；两棵子树时会重新挂到后继节点上。 */
int   bst_erase(node_t **root, int key);
