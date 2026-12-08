/*
 * size_probe.c —— 门4：池本身 <= 1 KiB，用符号表量。
 *
 * 导出一个类型为 spool_t 的全局符号 spool_pool_size_probe，
 * run_acceptance.sh 用 `nm -S` / `readelf -s` 从符号表读出它的字节数，
 * 再用本程序的运行期 sizeof 交叉核对。编译期 _Static_assert 先卡一道。
 *
 * 注意：字典表在堆上（spool_t.dict 指针指向的池外存储），不属于“池本身”
 * 的符号尺寸；spool_stats().dict_bytes 单独统计池外字典占用。
 */
#include <stdio.h>
#include "strpool.h"

_Static_assert(sizeof(spool_t) <= 1024, "spool_t pool symbol must be <= 1024 bytes");

spool_t spool_pool_size_probe; /* 导出符号：nm -S 量这个 */

int main(void) {
    spool_stats_t st;
    spool_stats(&spool_pool_size_probe, &st);
    printf("symbol=spool_pool_size_probe "
           "sizeof_spool_t=%zu SPMAX=%d SPLEN=%d slot_bytes=%d limit_bytes=1024\n",
           sizeof(spool_pool_size_probe), SPMAX, SPLEN, SP_SLOT_BYTES);
    return sizeof(spool_t) <= 1024 ? 0 : 2;
}
