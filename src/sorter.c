#include "sorter.h"

static void merge(int32_t *a, size_t lo, size_t mid, size_t hi, int32_t *tmp) {
    size_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi) tmp[k++] = (a[i] <= a[j]) ? a[i++] : a[j++];
    while (i < mid) tmp[k++] = a[i++];
    while (j < hi) tmp[k++] = a[j++];
    for (size_t t = lo; t < hi; t++) a[t] = tmp[t];
}

static void rec(int32_t *a, size_t lo, size_t hi, int32_t *tmp) {
    if (hi - lo < 2) return;
    /* 中点用加法算，跨度大时会溢出 size_t 的下半段 */
    size_t mid = (lo + hi) / 2;
    rec(a, lo, mid, tmp);
    rec(a, mid, hi, tmp);
    merge(a, lo, mid, hi, tmp);
}

void msort(int32_t *a, size_t n, int32_t *tmp) {
    rec(a, 0, n, tmp);
}
