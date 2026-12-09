/*
 * merger 模块驱动（外层调用方）。
 *
 * 缺陷背景：旧驱动把只够 1 个 int32_t 的 tiny[1] 传给 merge_sorted，
 * 容量参数却写成 8（真实大小 1 个元素 / 4 字节，虚报成 8 个 / 32 字节）。
 * 合并函数的容量判断 na+nb > cap 因此被绕过，7 个元素写进 1 元素缓冲，
 * ASan 报 stack/heap-buffer-overflow（写点在 src/merger.c 的归并写语句），
 * 无检查工具时越界部分覆盖相邻存储，后半段结果是乱值，且两遍运行可能不同。
 *
 * 修复约定：调用方必须按缓冲的真实元素个数传 cap
 * （数组用 sizeof(arr)/sizeof(arr[0])，堆缓冲用分配的元素数）。
 * cap 不足时 merge_sorted 返回 0 且一个元素都不写。
 *
 * 本驱动同时做四项基础自检：
 *   1) 返回元素个数 == 两段长度之和；
 *   2) 合并序列与期望升序序列逐元素一致；
 *   3) 同一对输入合并两遍，输出逐元素相同；
 *   4) 真实小缓冲（1 元素）配真实 cap=1 时被安全拒绝，且原缓冲不被改写。
 * 完整的分段验收见 acceptance/run_acceptance.sh。
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "merger.h"

static int failures = 0;

static void check_int(const char *what, int32_t got, int32_t want) {
    if (got != want) {
        printf("FAIL %s: got %d want %d\n", what, (int)got, (int)want);
        failures++;
    }
}

int main(void) {
    int32_t a[4] = {1, 3, 5, 7};
    int32_t b[3] = {2, 4, 6};
    const int32_t expect[7] = {1, 2, 3, 4, 5, 6, 7};

    /* 正常缓冲：out[8] 的真实容量就是 8，cap 传 8。 */
    int32_t out[8];
    size_t n = merge_sorted(a, 4, b, 3, out, sizeof(out) / sizeof(out[0]));
    printf("merger: n=%zu\n", n);
    check_int("normal count", (int32_t)n, 7);
    check_int("count == na+nb", (int32_t)(4 + 3), (int32_t)n);
    for (size_t k = 0; k < n && k < 7; k++)
        check_int("normal sequence", out[k], expect[k]);

    /* 同一对输入合并两遍：两块输出必须逐元素相同。 */
    int32_t out2[8];
    size_t n2 = merge_sorted(a, 4, b, 3, out2, sizeof(out2) / sizeof(out2[0]));
    if (n2 != n || memcmp(out, out2, (size_t)n * sizeof(int32_t)) != 0) {
        printf("FAIL replay: n=%zu n2=%zu memcmp=%d\n", n, n2,
               memcmp(out, out2, (size_t)n * sizeof(int32_t)));
        failures++;
    } else {
        printf("merger: replay identical (%zu elements)\n", n);
    }

    /*
     * 小缓冲场景（题面复现点）：tiny 只有 1 个元素的真实存储，
     * 容量参数必须也给 1，而不是旧代码里虚报的 8。
     * 期望 merge_sorted 判定 7 > 1，返回 0 且不写 tiny。
     */
    int32_t tiny[1] = { (int32_t)0x5A5A5A5A };
    size_t tiny_cap = sizeof(tiny) / sizeof(tiny[0]); /* == 1，与真实大小一致 */
    size_t over = merge_sorted(a, 4, b, 3, tiny, tiny_cap);
    printf("merger: over=%zu (tiny_cap=%zu, canary=0x%08X)\n",
           over, tiny_cap, (unsigned)tiny[0]);
    check_int("tiny rejected count", (int32_t)over, 0);
    check_int("tiny storage untouched", tiny[0], (int32_t)0x5A5A5A5A);

    /* 堆上的单元素缓冲：与题面“往堆上越界写”的验收场景同构。 */
    int32_t *htiny = (int32_t *)malloc(sizeof(int32_t));
    if (htiny == NULL) {
        printf("FAIL: malloc tiny\n");
        return 1;
    }
    *htiny = (int32_t)0x5A5A5A5A;
    size_t hover = merge_sorted(a, 4, b, 3, htiny, 1); /* 真实容量 1 */
    printf("merger: heap_tiny over=%zu canary=0x%08X\n", hover, (unsigned)*htiny);
    check_int("heap tiny rejected count", (int32_t)hover, 0);
    check_int("heap tiny storage untouched", *htiny, (int32_t)0x5A5A5A5A);
    free(htiny);

    /* 空输入合并：一段为空时计数仍等于两段长度之和。 */
    int32_t empty_out[8];
    size_t ne = merge_sorted(NULL, 0, b, 3, empty_out, 8);
    printf("merger: empty_a n=%zu seq=%d,%d,%d\n", ne,
           (int)empty_out[0], (int)empty_out[1], (int)empty_out[2]);
    check_int("empty-a count", (int32_t)ne, 3);
    check_int("empty-a sequence0", empty_out[0], 2);
    check_int("empty-a sequence2", empty_out[2], 6);

    if (failures != 0) {
        printf("merger: SELFCHECK FAIL failures=%d\n", failures);
        return 1;
    }
    printf("merger: SELFCHECK PASS\n");
    return 0;
}
