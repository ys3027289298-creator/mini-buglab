#include <stdio.h>
#include <stdlib.h>
#include "bstree.h"

int main(void) {
    node_t pool[15];
    for (int i = 0; i < 15; i++) { pool[i].key = i * 2; pool[i].l = pool[i].r = 0; }
    node_t *root = 0;
    for (int i = 0; i < 15; i++) bst_insert(&root, &pool[i]);
    /* 删一个有两个孩子的节点 */
    printf("bstree: erase=%d\n", bst_erase(&root, 10));
    int found = 0;
    for (int i = 0; i < 15; i++) if (bst_find(root, i * 2)) found++;
    printf("bstree: found=%d/15\n", found);
    /* 再删一个不存在的 */
    printf("bstree: missing=%d\n", bst_erase(&root, 999));
    return 0;
}
