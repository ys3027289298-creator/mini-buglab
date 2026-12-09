/*
 * 缺陷复现驱动：与题面“输出缓冲只按单个元素给，检查工具报往堆上越界写”同构。
 *
 * 用 malloc 分配恰好 1 个 int32_t（4 字节）的堆缓冲，却按 8 个元素
 * （cap=8）调用【修复前】的 merge_sorted（acceptance/attic/merger_buggy.c，
 * 与基线提交 4dd898f 的 src/merger.c 逐字节一致）。
 *
 * 正常的 8 元素缓冲调用先跑一遍并打印正确结果；随后的单元素虚报容量调用
 * 会让归并写到 out[1..6]，在 ASan 下于第一条越界写处中止
 * （heap-buffer-overflow，写点在 merger_buggy.c 的归并写语句）。
 * 本程序预期以非零退出（ASan abort），验收脚本把 ASan 报告与
 * addr2line 行号映射作为“修复前”证据归档。
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "merger.h"

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);

    int32_t a[4] = {1, 3, 5, 7};
    int32_t b[3] = {2, 4, 6};

    int32_t ok[8];
    size_t n = merge_sorted(a, 4, b, 3, ok, 8);
    printf("bug_repro: truthful out[8] cap=8 -> n=%zu sequence=", n);
    for (size_t k = 0; k < n; k++) printf("%d%s", ok[k], k + 1 == n ? "\n" : ",");

    /* 外层调用给的真实地址：堆上恰好一个 int32_t。 */
    int32_t *tiny = (int32_t *)malloc(sizeof(int32_t));
    if (tiny == NULL) return 2;
    *tiny = 0x12345678;
    printf("bug_repro: tiny=%p real_cap_elements=1, calling merge with LYING cap=8\n",
           (void *)tiny);

    /* 故意复现旧驱动 tests/test_merger.c 里的容量虚报。 */
    size_t r = merge_sorted(a, 4, b, 3, tiny, 8);
    printf("bug_repro: returned=%zu (this line is usually never reached under ASan)\n", r);
    free(tiny);
    return 0;
}
