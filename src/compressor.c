#include "compressor.h"

#include <string.h>

/* 最坏情况是每个字节都不重复，每个输入字节占一对，共 2n，界必须覆盖它 */
size_t comp_bound(size_t n) {
    return n * 2;
}

size_t comp_run(const unsigned char *in, size_t n, unsigned char *out, size_t cap) {
    size_t o = 0, i = 0;
    while (i < n) {
        unsigned char cur = in[i];
        size_t run = 1;
        while (i + run < n && in[i + run] == cur && run < 255) run++;
        if (o + 2 > cap) return 0;
        out[o++] = (unsigned char)run;
        out[o++] = cur;
        i += run;
        /* 单字节游程也要两个字节，最坏情况正好是 2n */
    }
    return o;
}
