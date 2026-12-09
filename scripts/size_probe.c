/* size_probe.c — 第四项指标：表结构本身的尺寸。
 * 定义一个全局 htab_t 符号 g_htab_symbol，用符号表工具
 * （nm -S / readelf -s）读出它的 st_size，即 sizeof(htab_t)。
 * 可用 -DHTAB_BUCKET_CAP=N 覆盖桶数组上限，量“桶数 vs 结构尺寸”曲线。
 */
#include <stdio.h>
#include "hashtab.h"

htab_t g_htab_symbol;

int main(void) {
    printf("sizeof(htab_t)=%zu bytes = %.4f KiB\n",
           sizeof(g_htab_symbol), sizeof(g_htab_symbol) / 1024.0);
    printf("HTAB_BUCKET_CAP=%d HBUCKETS_INIT=%d HMAX=%d "
           "sizeof(hent_t)=%zu sizeof(hent_t*)=%zu\n",
           HTAB_BUCKET_CAP, HBUCKETS_INIT, HMAX,
           sizeof(hent_t), sizeof(hent_t *));
    return 0;
}
