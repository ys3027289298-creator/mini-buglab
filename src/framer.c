#include "framer.h"

void asm_reset(asm_t *a) {
    a->total = a->filled = 0;
}

int asm_header(asm_t *a, uint32_t declared) {
    if (declared == 0 || declared > ASM_MAX_FRAME) {
        /* 拒绝，同时清掉上一帧的状态，保证重放结果与历史无关 */
        a->total = a->filled = 0;
        return 0;
    }
    a->total = declared;
    a->filled = 0;
    return 1;
}

uint32_t asm_feed(asm_t *a, uint32_t got) {
    uint32_t left;
    if (a->total == 0 || a->filled >= a->total) return 0;
    left = a->total - a->filled;
    if (got > left) got = left;   /* 多喂的部分截断，剩余饱和到 0 */
    a->filled += got;
    return a->total - a->filled;
}
