#include <stdio.h>
#include <stdint.h>
#include "merger.h"

int main(void) {
    int32_t a[4] = {1, 3, 5, 7};
    int32_t b[3] = {2, 4, 6};
    int32_t out[8];
    printf("merger: n=%zu\n", merge_sorted(a, 4, b, 3, out, 8));
    /* 输出指针给成只够一个元素，容量参数却是 8 */
    int32_t tiny[1];
    printf("merger: over=%zu\n", merge_sorted(a, 4, b, 3, tiny, 8));
    return 0;
}
