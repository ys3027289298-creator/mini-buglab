#include <stddef.h>
#include <stdint.h>

/* 帧重组：把长度前缀的碎片拼成完整帧。 */
typedef struct {
    uint32_t total;   /* 帧总长 */
    uint32_t filled;  /* 已收到 */
} asm_t;

void asm_reset(asm_t *a);
/* 喂一个长度头，返回 1 成功 */
int asm_header(asm_t *a, uint32_t declared);
/* 喂一块数据，返回剩余待收字节数 */
uint32_t asm_feed(asm_t *a, uint32_t got);
