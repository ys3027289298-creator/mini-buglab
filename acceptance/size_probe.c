/*
 * tracker 验收 · 第四项：表结构尺寸（用符号表量）。
 *
 * g_tracker_size_probe 是外部链接的全局 tracker_t 实例：
 *   nm -S size_probe | grep g_tracker_size_probe
 * 读出的符号大小（第四列，十六进制字节数）就是 sizeof(tracker_t)；
 * readelf -s 同样给出 st_size。程序自身再打印一份 sizeof 交叉核对。
 * 上限 2048 字节（2 千字节）。
 */
#include <stdio.h>
#include "tracker.h"

tracker_t g_tracker_size_probe;

int main(void) {
    tracker_init(&g_tracker_size_probe);
    printf("sizeof_tslot_t=%zu\n", sizeof(tslot_t));
    printf("sizeof_tracker_t=%zu\n", sizeof(tracker_t));
    printf("TMAX=%d\n", TMAX);
    return sizeof(tracker_t) <= 2048 ? 0 : 1;
}
