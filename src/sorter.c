#include "sorter.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/*
 * 自底向上的归并排序：
 *  - 不递归，栈用量与 n 无关，规模再大也不会因为栈余量被信号杀掉；
 *  - 每趟在两块缓冲之间来回并，只用一份等长于输入的临时缓冲，
 *    调用方给了 tmp 就不再向分配器要内存；
 *  - 段边界完全由下标算出，同一输入两遍得到逐元素相同的序列；
 *  - 比较用 <=，合并保持稳定。
 */

/* 小段先插入排序，减少归并趟数，也让前几趟都落在缓存里 */
#define CUT 32

static void insertion_sort(int32_t *a, size_t lo, size_t hi) {
    for (size_t i = lo + 1; i < hi; i++) {
        int32_t v = a[i];
        size_t j = i;
        while (j > lo && a[j - 1] > v) {
            a[j] = a[j - 1];
            j--;
        }
        a[j] = v;
    }
}

/* 把 src[lo,mid) 与 src[mid,hi) 并进 dst[lo,hi)；mid>=hi 时整段搬运 */
static void merge_into(const int32_t *src, size_t lo, size_t mid, size_t hi,
                       int32_t *dst) {
    if (mid >= hi) {
        memcpy(dst + lo, src + lo, (hi - lo) * sizeof *src);
        return;
    }
    /* 两段本身已经有序就整段搬，省掉逐元素比较 */
    if (src[mid - 1] <= src[mid]) {
        memcpy(dst + lo, src + lo, (hi - lo) * sizeof *src);
        return;
    }
    /* 逐元素取用条件传送，不押分支；整块 4 个连续可用时直接搬块，
     * 随机数据上大约每 4 个元素能整块搬一次，省掉大半比较 */
    const int32_t *pi = src + lo, *pj = src + mid;
    const int32_t *ei = src + mid, *ej = src + hi;
    int32_t *kp = dst + lo;
    while (pi < ei && pj < ej) {
        if (pi + 4 <= ei && pi[3] <= *pj) {
            memcpy(kp, pi, 4 * sizeof *pi);
            pi += 4;
            kp += 4;
            continue;
        }
        if (pj + 4 <= ej && pj[3] < *pi) {
            memcpy(kp, pj, 4 * sizeof *pj);
            pj += 4;
            kp += 4;
            continue;
        }
        int32_t x = *pi, y = *pj;
        bool take = x <= y;
        *kp++ = take ? x : y;
        pi += take;
        pj += !take;
    }
    while (pi < ei) *kp++ = *pi++;
    while (pj < ej) *kp++ = *pj++;
}

/* 兜底：原地堆排，O(1) 额外空间，不保证稳定 */
static void sift_down(int32_t *a, size_t root, size_t n) {
    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= n) return;
        if (child + 1 < n && a[child] < a[child + 1]) child++;
        if (a[root] >= a[child]) return;
        int32_t t = a[root];
        a[root] = a[child];
        a[child] = t;
        root = child;
    }
}

static void msort_inplace(int32_t *a, size_t n) {
    if (n < 2) return;
    for (size_t i = n / 2; i-- > 0; ) sift_down(a, i, n);
    for (size_t end = n; end > 1; end--) {
        int32_t t = a[0];
        a[0] = a[end - 1];
        a[end - 1] = t;
        sift_down(a, 0, end - 1);
    }
}

static void msort_buf(int32_t *a, size_t n, int32_t *buf) {
    if (n < 2) return;

    size_t cut = n < CUT ? n : CUT;
    for (size_t lo = 0; lo < n; lo += cut) {
        size_t hi = n - lo < cut ? n : lo + cut;
        insertion_sort(a, lo, hi);
    }

    int32_t *src = a;
    int32_t *dst = buf;
    /* 每趟按 ceil(n/cut) 取段数，段边界全由下标算出，
     * 同一输入两遍一样；最后一段没有对家时原样带过去，整趟仍每个元素写一次。 */
    for (size_t cnt = (n + cut - 1) / cut; cnt > 1; cnt = (cnt + 1) / 2) {
        for (size_t s = 0; s < cnt; s++) {
            size_t lo = s * 2 * cut;
            size_t mid = lo + cut;
            size_t hi = mid + cut;
            if (lo > n) lo = n;
            if (mid > n) mid = n;
            if (hi > n) hi = n;
            merge_into(src, lo, mid, hi, dst);
        }
        int32_t *t = src;
        src = dst;
        dst = t;
        if (cnt == 2) break;
        cut *= 2;
    }

    /* 最后一趟落在哪块不确定，统一把结果放回 a */
    if (src != a) {
        memcpy(a, src, n * sizeof *a);
    }
}

void msort_rec(int32_t *a, size_t n, int32_t *tmp, sorter_alloc_t *rec) {
    sorter_alloc_t own = { 0, 0, 0 };
    if (!rec) rec = &own;

    if (!a || n < 2) return;
    rec->temp_bytes = n * sizeof *tmp;

    if (tmp) {
        rec->heap_calls = 0;
        rec->heap_bytes = 0;
        msort_buf(a, n, tmp);
        return;
    }

    /* 没给临时缓冲：整次排序只向分配器要一份等长于输入的缓冲 */
    int32_t *own_buf = malloc(n * sizeof *own_buf);
    rec->heap_calls = 1;
    rec->heap_bytes = own_buf ? n * sizeof *own_buf : 0;
    if (own_buf) {
        msort_buf(a, n, own_buf);
        free(own_buf);
        return;
    }

    /* 连一份等长缓冲都拿不到：退回原地堆排，只保证有序 */
    msort_inplace(a, n);
}

void msort(int32_t *a, size_t n, int32_t *tmp) {
    msort_rec(a, n, tmp, NULL);
}
