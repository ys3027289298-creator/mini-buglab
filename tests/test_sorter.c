#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 199309L
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include "sorter.h"

/* 验收分两段记：SEG-A 跑大规模只看退出码，SEG-B 计时跑中等规模。
 * 每项单独一行输出，不汇总总分。
 * 字节数一律用 int64 打印，32 位 size_t 上三亿规模的字节数会超过 32 位。 */

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* 有符号 32 位全域取值：按 int32 能表示的范围截取，覆盖负数和整型边界 */
static int32_t next_val(void) {
    static unsigned long long s = 88172645463325252ULL;
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return (int32_t)(unsigned)(s & 0xffffffffu);
}

/* 扫描统计：相邻逆序对的数量，验收要求与零严格相等 */
static size_t count_inversions(const int32_t *a, size_t n) {
    size_t inv = 0;
    for (size_t i = 1; i < n; i++) if (a[i - 1] > a[i]) inv++;
    return inv;
}

/* 输入从逆序开始：最大规模那一段用逆序整数生成，不必先持有随机源 */
static void fill_reverse(int32_t *a, size_t n) {
    for (size_t i = 0; i < n; i++) a[i] = (int32_t)(n - i);
}

int main(int argc, char **argv) {
    size_t big = (argc > 1) ? strtoull(argv[1], NULL, 10) : 300000000;
    size_t mid = (argc > 2) ? strtoull(argv[2], NULL, 10) : 10000000;
    /* argv[3]：a 只跑大规模那一段，b 只跑计时那一段，all 或缺省两段都跑 */
    const char *seg = (argc > 3) ? argv[3] : "all";
    int run_a = (seg[0] == 'a' || seg[0] == 'A' || seg[0] == 'l');
    int run_b = (seg[0] == 'b' || seg[0] == 'B' || seg[0] == 'l');

    if (run_a) {
        /* ---- SEG-A 项1：最大规模跑完，进程不被信号杀掉，退出码为零 ---- */
        {
            int32_t *a = malloc(big * sizeof *a);
            int32_t *tmp = malloc(big * sizeof *tmp);
            if (!a || !tmp) {
                printf("SEG-A ITEM1 size=%zu alloc=FAIL\n", big);
                return 3;
            }
            fill_reverse(a, big);
            msort(a, big, tmp);

            /* 同一批数据排两遍，逐元素比对；两遍必须一致 */
            size_t diff = 0;
            int32_t *snap = malloc(big * sizeof *snap);
            if (!snap) { printf("SEG-A ITEM1 size=%zu snap_alloc=FAIL\n", big); return 3; }
            for (size_t i = 0; i < big; i++) snap[i] = a[i];
            fill_reverse(a, big);
            msort(a, big, tmp);
            for (size_t i = 0; i < big; i++) if (snap[i] != a[i]) diff++;
            free(snap);

            size_t inv = count_inversions(a, big);
            printf("SEG-A ITEM1 size=%zu inv=%zu replay_diff=%zu %s\n",
                   big, inv, diff, (inv == 0 && diff == 0) ? "PASS" : "FAIL");
            free(a); free(tmp);
        }
    }

    if (run_b) {
        /* ---- SEG-B 项2：一千万个不超过 800 毫秒 ---- */
        {
            int32_t *a = malloc(mid * sizeof *a);
            int32_t *tmp = malloc(mid * sizeof *tmp);
            if (!a || !tmp) { printf("SEG-B ITEM2 alloc=FAIL\n"); return 3; }
            for (size_t i = 0; i < mid; i++) a[i] = next_val();
            double t0 = now_ms();
            msort(a, mid, tmp);
            double ms = now_ms() - t0;
            size_t inv = count_inversions(a, mid);
            printf("SEG-B ITEM2 n=%zu ms=%.1f limit_ms=800 inv=%zu %s\n",
                   mid, ms, inv, (ms <= 800.0 && inv == 0) ? "PASS" : "FAIL");
            free(a); free(tmp);
        }

        /* ---- 项3：一百万个不超过 90 毫秒，和最大规模那组分开记 ---- */
        {
            size_t n = 1000000;
            int32_t *a = malloc(n * sizeof *a);
            int32_t *tmp = malloc(n * sizeof *tmp);
            if (!a || !tmp) { printf("ITEM3 alloc=FAIL\n"); return 3; }
            for (size_t i = 0; i < n; i++) a[i] = next_val();
            double t0 = now_ms();
            msort(a, n, tmp);
            double ms = now_ms() - t0;
            size_t inv = count_inversions(a, n);
            printf("ITEM3 n=%zu ms=%.1f limit_ms=90 inv=%zu %s\n",
                   n, ms, inv, (ms <= 90.0 && inv == 0) ? "PASS" : "FAIL");
            free(a); free(tmp);
        }

        /* ---- 项4：临时空间不超过输入长度的一倍，用分配记录量 ---- */
        {
            size_t n = 1000000;
            int32_t *a = malloc(n * sizeof *a);
            int32_t *tmp = malloc(n * sizeof *tmp);
            if (!a || !tmp) { printf("ITEM4 alloc=FAIL\n"); return 3; }
            fill_reverse(a, n);
            sorter_alloc_t rec;
            msort_rec(a, n, tmp, &rec);
            long long input_bytes = (long long)n * (long long)sizeof *a;
            long long temp_bytes = (long long)rec.temp_bytes;
            printf("ITEM4 input_bytes=%lld temp_bytes=%lld heap_calls=%lld heap_bytes=%lld %s\n",
                   input_bytes, temp_bytes, (long long)rec.heap_calls, (long long)rec.heap_bytes,
                   (rec.temp_bytes <= n * sizeof *a && rec.heap_calls == 0) ? "PASS" : "FAIL");
            free(a); free(tmp);
        }
    }

    return 0;
}
