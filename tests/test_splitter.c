#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitter.h"

int main(void) {
    const char *text = "alpha,beta,,gamma,delta";
    int n = split_count(text, ',');
    printf("splitter: n=%d\n", n);
    /* 每段都拷一份出来用（服务端输出缓冲 / 报表统计都走这份拷贝）。
       修漏：原先 len > 3 时 continue 跳过 free，长段的缓冲全部泄漏
       （alpha/beta/gamma/delta 四段共 23 字节，LSan 退出时报出）。
       现在只有一个清理出口：seg 用完即 free，任何分支都不漏。 */
    for (int i = 0; i < n; i++) {
        size_t a, b;
        if (!split_span(text, ',', i, &a, &b)) continue;
        size_t len = b - a;
        char *seg = malloc(len + 1);
        if (!seg) {
            printf("splitter: malloc failed at segment %d\n", i);
            return 1;
        }
        memcpy(seg, text + a, len);
        seg[len] = '\0';
        printf("splitter: [%d] '%s' (%zu)\n", i, seg, len);
        /* 段内容已用于输出/报表统计；本轮结束前释放这份拷贝 */
        free(seg);
    }
    printf("splitter: done\n");
    return 0;
}
