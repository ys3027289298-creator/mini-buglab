#include <stddef.h>
#include <stdint.h>

/* 帧重组：把长度前缀的碎片拼成完整帧。 */

/* 单帧声明长度上限。声明超过这个值的帧一律拒绝，
   接近 4GiB 的声明长度到不了调用方的缓冲。 */
#define ASM_MAX_FRAME (1u << 20)   /* 1 MiB */

typedef struct {
    uint32_t total;   /* 帧总长 */
    uint32_t filled;  /* 已收到 */
} asm_t;

void asm_reset(asm_t *a);
/* 喂一个长度头。declared 为 0 或超过 ASM_MAX_FRAME 时拒绝，返回 0，
   并把状态清零（上一帧的剩余不会漏到下一帧）；接受返回 1。 */
int asm_header(asm_t *a, uint32_t declared);
/* 喂一块数据，返回剩余待收字节数。
   喂入量超过剩余时按剩余截断，返回值饱和到 0，
   永远不会返回大于声明总长的数。got=0 可查询当前剩余。 */
uint32_t asm_feed(asm_t *a, uint32_t got);
