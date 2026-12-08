#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "framer.h"

int main(void) {
    asm_t a;
    asm_reset(&a);
    /* 头部声明 4096，实际只给 16 字节的缓冲 */
    unsigned char *buf = malloc(16);
    memset(buf, 0, 16);
    asm_header(&a, 4096);
    uint32_t left = asm_feed(&a, 16);
    printf("framer: left=%u\n", left);
    /* 按剩余长度继续往这个小缓冲里写 */
    size_t want = left < 4096 ? left : 4096;
    memset(buf, 0xaa, want);
    printf("framer: wrote=%zu\n", want);
    free(buf);
    return 0;
}
