#include <stddef.h>

/* 切分器：按分隔符把一段文本切成若干段，返回段数。 */
int split_count(const char *s, char sep);
/* 取第 i 段的起止（左闭右开），越界返回 0 */
int split_span(const char *s, char sep, int i, size_t *from, size_t *to);

/* 单遍扫描：一次性把所有段的起止（左闭右开）写入 from/to（各至少 cap 项）。
 * 返回段总数；返回值大于 cap 时表示数组容量不足（本次只写了 cap 段）。
 * 语义与 split_span 一致：连续分隔符产生空段，末尾段即使为空也计入。
 * 相比逐段调用 split_span（每次都从头扫描，整体 O(n^2)），本接口为 O(n)，
 * 适合“切一百段 / 批量一万次”这类高吞吐路径。 */
int split_spans(const char *s, char sep, size_t *from, size_t *to, int cap);
