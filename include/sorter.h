#include <stddef.h>
#include <stdint.h>

/* 归并排序：按 int32 升序。
 * tmp 是长度不小于 n 的临时缓冲；传 NULL 时内部只申请一份等长的缓冲。
 * 不递归，栈用量与 n 无关；同一输入两遍得到逐元素相同的序列。
 */
void msort(int32_t *a, size_t n, int32_t *tmp);

/* 分配记录：本次排序的内部请求次数、字节数，以及临时缓冲的总字节数。
 * 临时缓冲含调用方传进来的那一份，用来核对“临时空间不超过输入长度的一倍”。
 */
typedef struct {
    size_t heap_calls;  /* 内部向分配器请求的次数 */
    size_t heap_bytes;  /* 内部请求的总字节数 */
    size_t temp_bytes;  /* 本次排序用到的临时缓冲字节数 */
} sorter_alloc_t;

void msort_rec(int32_t *a, size_t n, int32_t *tmp, sorter_alloc_t *rec);
