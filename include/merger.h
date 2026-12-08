#include <stddef.h>
#include <stdint.h>

/* 有序数组合并：把两段升序序列并成一段。 */
/* 返回合并后的元素个数，cap 不够返回 0 */
size_t merge_sorted(const int32_t *a, size_t na,
                    const int32_t *b, size_t nb,
                    int32_t *out, size_t cap);
