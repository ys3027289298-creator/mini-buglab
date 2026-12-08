#include "merger.h"

size_t merge_sorted(const int32_t *a, size_t na,
                    const int32_t *b, size_t nb,
                    int32_t *out, size_t cap) {
    if (na + nb > cap) return 0;
    /* 只判了容量，没判 out 是否可写 */
    size_t i = 0, j = 0, o = 0;
    while (i < na && j < nb) {
        if (a[i] <= b[j]) out[o++] = a[i++];
        else out[o++] = b[j++];
    }
    while (i < na) out[o++] = a[i++];
    while (j < nb) out[o++] = b[j++];
    return o;
}
