#include "bstree.h"

void bst_insert(node_t **root, node_t *n) {
    n->l = n->r = 0;
    if (!*root) { *root = n; return; }
    node_t **pp = root;
    while (*pp) pp = n->key < (*pp)->key ? &(*pp)->l : &(*pp)->r;
    *pp = n;
}

node_t *bst_find(node_t *root, int key) {
    while (root) {
        if (key == root->key) return root;
        root = key < root->key ? root->l : root->r;
    }
    return 0;
}

/* 删除：被删节点有两棵子树时，用右子树的最小节点（中序后继）顶替。
 * 后继没有左子树，从右子树摘掉它时只挪它自己的右子树，
 * 再把被删节点的左右两棵子树整体挂到后继上，键一个不少。
 * 单次删除只沿一条根到叶的路径走，不复制、不重建子树。 */
int bst_erase(node_t **root, int key) {
    node_t **pp = root;
    while (*pp && (*pp)->key != key)
        pp = key < (*pp)->key ? &(*pp)->l : &(*pp)->r;
    node_t *victim = *pp;
    if (!victim) return 0;

    if (!victim->l) {
        *pp = victim->r;                 /* 只有右子树（或叶子） */
    } else if (!victim->r) {
        *pp = victim->l;                 /* 只有左子树 */
    } else {
        node_t **sp = &victim->r;
        while ((*sp)->l) sp = &(*sp)->l; /* 右子树的最小节点 */
        node_t *succ = *sp;
        *sp = succ->r;                   /* 摘掉后继，保留它的右子树 */
        succ->l = victim->l;             /* 两棵子树重新挂齐 */
        succ->r = victim->r;
        *pp = succ;
    }
    victim->l = victim->r = 0;
    return 1;
}
