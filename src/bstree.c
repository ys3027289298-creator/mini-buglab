#include "bstree.h"

void bst_insert(node_t **root, node_t *n) {
    if (!*root) { n->l = n->r = 0; *root = n; return; }
    if (n->key < (*root)->key) bst_insert(&(*root)->l, n);
    else bst_insert(&(*root)->r, n);
}

node_t *bst_find(node_t *root, int key) {
    while (root) {
        if (key == root->key) return root;
        root = key < root->key ? root->l : root->r;
    }
    return 0;
}

/* 删除：找到节点，把它的右孩子提上来，但没处理右孩子自己有左子树的情况 */
int bst_erase(node_t **root, int key) {
    node_t **pp = root;
    while (*pp) {
        if (key == (*pp)->key) break;
        pp = key < (*pp)->key ? &(*pp)->l : &(*pp)->r;
    }
    if (!*pp) return 0;
    node_t *victim = *pp;
    if (victim->l && victim->r) {
        /* 两个子树：用右孩子顶替，右孩子的左子树被直接丢掉 */
        *pp = victim->r;
    } else {
        *pp = victim->l ? victim->l : victim->r;
    }
    return 1; /* 没有 free，也没有把 victim 的孩子挂回来 */
}
