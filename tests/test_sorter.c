#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "sorter.h"

int main(void) {
    size_t n = 100000;
    int32_t *a = malloc(n * sizeof *a);
    int32_t *tmp = malloc(n * sizeof *tmp);
    for (size_t i = 0; i < n; i++) a[i] = (int32_t)(n - i);
    msort(a, n, tmp);
    int bad = 0;
    for (size_t i = 1; i < n; i++) if (a[i - 1] > a[i]) bad++;
    printf("sorter: n=%zu bad=%d first=%d last=%d\n", n, bad, a[0], a[n - 1]);
    /* 再排一个长度为一的 */
    msort(a, 1, tmp);
    printf("sorter: single=%d\n", a[0]);
    free(a); free(tmp);
    return 0;
}
