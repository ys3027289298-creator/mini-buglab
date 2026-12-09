#include <stdio.h>
#include <stdlib.h>
#include "compressor.h"

int main(void) {
    /* 周期 3 的数据，游程都是 1，输出正好 2n；界必须给到 2n 才容得下 */
    size_t n = 300;
    unsigned char *in = malloc(n);
    for (size_t i = 0; i < n; i++) in[i] = (unsigned char)(i % 3);
    size_t cap = comp_bound(n);
    unsigned char *out = malloc(cap);
    size_t w = comp_run(in, n, out, cap);
    printf("compressor: n=%zu bound=%zu wrote=%zu\n", n, cap, w);
    free(in); free(out);
    return 0;
}
