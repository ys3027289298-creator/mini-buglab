#include <stdio.h>
#include <stdlib.h>
#include "matrix.h"

int main(void) {
    size_t n = 8;
    double *a = malloc(n * n * sizeof *a);
    double *b = malloc(n * n * sizeof *b);
    double *c = malloc(n * n * sizeof *c);
    for (size_t i = 0; i < n * n; i++) { a[i] = 1.0; b[i] = 2.0; }
    matmul(a, b, c, n);
    printf("matrix: c[0]=%f c[last]=%f\n", c[0], c[n * n - 1]);
    free(a); free(b); free(c);
    return 0;
}
