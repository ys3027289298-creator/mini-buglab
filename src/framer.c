#include "framer.h"

void asm_reset(asm_t *a) {
    a->total = a->filled = 0;
}

int asm_header(asm_t *a, uint32_t declared) {
    if (declared == 0) return 0;
    a->total = declared;
    a->filled = 0;
    return 1;
}

/* 剩余字节数 = 总长 - 已收；超大帧时差值会变得很奇怪 */
uint32_t asm_feed(asm_t *a, uint32_t got) {
    a->filled += got;
    if (a->filled > a->total) {
        /* 收多了，剩余按有符号算再转回去 */
        int32_t left = (int32_t)(a->total - a->filled);
        if (left < 0) left = -left;   /* 取绝对值，长度反而更大 */
        return (uint32_t)left;
    }
    return a->total - a->filled;
}
