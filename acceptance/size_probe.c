/*
 * 验收口径四（M4）：队列结构尺寸探针。
 * 打印 sizeof(lq_t)，并定义一个全局实例 g_queue —— 它在符号表中
 * 带有 OBJECT 尺寸（nm -S / readelf -s 可量），与驱动里的静态实例 q 互证。
 * 用法: size_probe [limit]   （默认上限 256 字节）
 */
#include <stdio.h>
#include <stdlib.h>
#include "queue2.h"

lq_t g_queue; /* 全局队列实例：符号表中的尺寸即队列结构大小 */

int main(int argc, char **argv) {
    size_t limit = argc > 1 ? (size_t)strtoul(argv[1], NULL, 10) : 256u;
    size_t sz = sizeof(lq_t);
    printf("SIZE_PROBE sizeof(lq_t)=%zu QCAP=%d limit=%zu result=%s\n",
           sz, QCAP, limit, sz <= limit ? "PASS" : "FAIL");
    return sz <= limit ? 0 : 1;
}
