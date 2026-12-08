#include <stddef.h>

/* 切分器：按分隔符把一段文本切成若干段，返回段数。 */
int split_count(const char *s, char sep);
/* 取第 i 段的起止（左闭右开），越界返回 0 */
int split_span(const char *s, char sep, int i, size_t *from, size_t *to);
