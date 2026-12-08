#include <stddef.h>

/* 极端简化的压缩：把重复字节换成计数对，最坏情况膨胀一倍。 */
/* 算出输出缓冲需要多大 */
size_t comp_bound(size_t n);

/* 返回写入字节数，cap 不够返回 0 */
size_t comp_run(const unsigned char *in, size_t n, unsigned char *out, size_t cap);
