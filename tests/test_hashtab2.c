#include <stdio.h>
#include "hashtab2.h"

int main(void) {
    static htab2_t t;
    htab2_init(&t);
    /* 让一批键落在同一个桶上，制造探测链 */
    for (int i = 0; i < 10; i++) htab2_put(&t, i, i * 10);
    printf("hashtab2: n=%d\n", t.n);
    /* 删掉链上一个，留下墓碑 */
    printf("hashtab2: del=%d\n", htab2_del(&t, 3));
    int v, miss = 0;
    for (int i = 0; i < 10; i++) {
        if (i == 3) continue;
        if (!htab2_get(&t, i, &v)) miss++;
    }
    printf("hashtab2: miss=%d n=%d\n", miss, t.n);
    return 0;
}
