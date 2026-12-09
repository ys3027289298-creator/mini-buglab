#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitter.h"

int main(void) {
    const char *text = "alpha,beta,,gamma,delta";
    int n = split_count(text, ',');
    printf("splitter: n=%d\n", n);
    /* 每段都拷一份出来用 */
    for (int i = 0; i < n; i++) {
        size_t a, b;
        if (!split_span(text, ',', i, &a, &b)) continue;
        size_t len = b - a;
        char *seg = malloc(len + 1);
        memcpy(seg, text + a, len);
        seg[len] = '\0';
        printf("splitter: [%d] '%s' (%zu)\n", i, seg, len);
        /* 这里忘了释放 seg */
        if (len > 3) continue;
        free(seg);
    }
    printf("splitter: done\n");
    return 0;
}
