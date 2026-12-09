#include "merger.h"

/*
 * 有序数组合并：a[0..na)、b[0..nb) 均为升序，结果按升序写入 out[0..]。
 *
 * 容量契约（与外层调用方约定）：cap 是 out 所指缓冲中“真实可写”的
 * int32_t 元素个数，必须由调用方按实际分配尺寸 / 两段长度统计给出，
 * 不能传入大于缓冲真实容量的值。本函数只信任这一个容量参数；
 * 在 C 语言里被调方无法获知任意指针的真实分配长度，因此容量判断
 * 必须与外层给出的真实大小一致（见 tests/test_merger.c 与
 * acceptance/run_acceptance.sh 的小缓冲段）。
 *
 * 本实现不申请任何临时缓冲：直接把归并结果写进 out，
 * 临时缓冲占用恒为 0（验收第四项按分配记录核对）。
 */
size_t merge_sorted(const int32_t *a, size_t na,
                    const int32_t *b, size_t nb,
                    int32_t *out, size_t cap) {
    /* 长度统计：结果元素个数就是两段长度之和；先防 size_t 求和回绕。 */
    if (na > SIZE_MAX - nb) return 0;
    size_t need = na + nb;

    /* 容量判断必须和 out 的真实大小一致：不够一个元素都不写，返回 0。 */
    if (need > cap) return 0;
    /* 确有结果要写时，输出指针不能是空的。 */
    if (need != 0 && out == NULL) return 0;

    size_t i = 0, j = 0, o = 0;
    while (i < na && j < nb) {
        if (a[i] <= b[j]) out[o++] = a[i++];
        else out[o++] = b[j++];
    }
    while (i < na) out[o++] = a[i++];
    while (j < nb) out[o++] = b[j++];
    /* 成功时 o == need == na + nb，元素个数由长度统计得出。 */
    return o;
}
