#include <stddef.h>
#include <stdint.h>

/* 有序数组合并：把两段升序序列 a[0..na)、b[0..nb) 并成一段升序结果，
 * 逐元素写入 out[0..]。返回合并后的元素个数；成功时返回值恒等于 na + nb。
 *
 * 容量契约：cap 必须是 out 所指缓冲中【真实可写】的 int32_t 元素个数，
 * 由外层调用方按实际分配尺寸（数组用 sizeof/元素大小，堆缓冲用分配元素数）
 * 给出，不能传入大于缓冲真实大小的值。当 na + nb > cap 时，本函数一个
 * 元素都不写并返回 0。本函数不申请任何临时缓冲。
 */
size_t merge_sorted(const int32_t *a, size_t na,
                    const int32_t *b, size_t nb,
                    int32_t *out, size_t cap);
