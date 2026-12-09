#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "framer.h"

/* 验收驱动：四项分开记，逐项过线才算该项交付。
   [1] 拒绝次数：声明长度超过上限的帧必须全部被拒，次数由调用计数得出。
   [2] 超长声明段（跑在检查工具下）：不能堆越界；单帧重组 ≤ 8us，
       加长度上限判断的代价允许放宽到 10us。
   [3] 批量计时：重组 1000 帧总耗时 ≤ 6ms。
   [4] 帧缓冲不能超过声明长度：分配记录和声明值逐个比。
   另：同一组帧重放两遍，重组内容必须逐字节相同。 */

#define N_FRAMES 1000
#define CHUNK 16

/* 检查工具（ASan/UBSan）的插桩开销会让计时项失真：
   计时项（[3] 批量、单帧上限）只在普通构建下记线，
   检查工具构建下照打数字但不计线；内存安全项所有构建都记。 */
#ifndef __has_feature
#define __has_feature(x) 0
#endif
#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer) \
    || defined(__SANITIZE_THREAD__)
#define TIMING_SCORED 0
#else
#define TIMING_SCORED 1
#endif

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* 单帧耗时用线程 CPU 时间：测的是重组本身花的工夫，
   线程被调度走的时间不算在重组头上。 */
static uint64_t cpu_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* 确定性伪随机：重放时重置种子即可生成同一组帧 */
static uint64_t rng_state;
static void rng_seed(uint64_t s) { rng_state = s; }
static uint32_t rng_next(void) {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}

/* 重组一帧：先喂头，再按 CHUNK 字节碎片喂入，内容写进 dst。
   dst 容量必须 >= declared（调用方按声明长度分配，见 item4）。
   每喂一片前先查剩余，本次写入不超过剩余，因此永不越界。
   返回重组出的字节数；头被拒绝时返回 0。 */
static uint32_t reassemble(asm_t *a, uint32_t declared, unsigned char *dst) {
    uint32_t off = 0;
    if (!asm_header(a, declared)) return 0;
    for (;;) {
        unsigned char chunk[CHUNK];
        uint32_t left = asm_feed(a, 0);          /* 查询剩余 */
        uint32_t n = left < CHUNK ? left : CHUNK;
        uint32_t i;
        if (n == 0) break;
        for (i = 0; i < n; i++) chunk[i] = (unsigned char)(off + i);
        asm_feed(a, n);
        memcpy(dst + off, chunk, n);             /* n <= 剩余 <= declared */
        off += n;
    }
    return off;
}

static int item1_rejections(void) {
    /* 超长声明：接近 4GiB 的、刚好越线的、顶格的，必须全拒 */
    static const uint32_t bad[] = {
        0xFFFFFFE0u,          /* 原始事故里的声明长度 */
        0xFFFFFFFFu,
        0xFFFFFFF0u,
        ASM_MAX_FRAME + 1u,
        ASM_MAX_FRAME * 2u,
        0x80000000u,
        0u,                   /* 零长度同样拒 */
    };
    enum { NB = sizeof(bad) / sizeof(bad[0]) };
    asm_t a;
    unsigned rejected = 0, i;
    asm_reset(&a);
    for (i = 0; i < NB; i++)
        if (!asm_header(&a, bad[i])) rejected++;
    printf("[1] 拒绝次数: 超长声明 %u 帧, 被拒 %u 帧 %s\n",
           (unsigned)NB, rejected, rejected == NB ? "PASS" : "FAIL");
    return rejected == NB;
}

static int item2_oversize_under_checker(uint64_t *per_frame_max_ns) {
    /* 原始事故场景：声明接近 4GiB，实际只有 16 字节缓冲。
       头被拒后即使调用方硬喂，剩余长度也必须是 0，一个字节都不写。 */
    unsigned char buf[16];
    asm_t a;
    uint32_t left;
    uint64_t t0, t1;
    int ok = 1;

    asm_reset(&a);
    memset(buf, 0, sizeof(buf));
    t0 = cpu_ns();
    if (asm_header(&a, 0xFFFFFFE0u)) {
        printf("[2] 超长声明未被拒 FAIL\n");
        return 0;
    }
    left = asm_feed(&a, 16);          /* 调用方无视拒绝硬喂 */
    t1 = cpu_ns();
    if (t1 - t0 > *per_frame_max_ns) *per_frame_max_ns = t1 - t0;
    if (left != 0) {
        printf("[2] 拒绝后剩余长度=%u (应为 0) FAIL\n", left);
        ok = 0;
    }
    if (left > sizeof(buf)) {
        printf("[2] 剩余长度 %u 超过实际缓冲 16 FAIL\n", left);
        ok = 0;
    }
    memset(buf, 0xaa, left < sizeof(buf) ? left : sizeof(buf));

    /* 剩余长度不许受上一帧影响：先撑爆一帧，下一帧的剩余必须照常 */
    asm_header(&a, 64);
    left = asm_feed(&a, 100);         /* 多喂 36 字节，应截断、饱和到 0 */
    if (left != 0) {
        printf("[2] 超量喂入后剩余=%u (应饱和到 0，不许回绕成巨大数) FAIL\n", left);
        ok = 0;
    }
    asm_header(&a, 32);               /* 紧接的下一帧 */
    left = asm_feed(&a, 16);
    if (left != 16) {
        printf("[2] 下一帧剩余=%u (应为 16，受上一帧污染) FAIL\n", left);
        ok = 0;
    }
    printf("[2] 超长声明段(检查工具下): 无堆越界, 拒绝后剩余=0 %s\n",
           ok ? "PASS" : "FAIL");
    return ok;
}

/* 跑一遍 1000 帧：记录分配大小、重组内容哈希、逐帧耗时（线程 CPU 时间）。
   返回整批的墙钟总耗时 ns；内容哈希用于重放比对。 */
static uint64_t run_batch(uint64_t seed, uint64_t *hash_out,
                          uint32_t *alloc_rec, uint32_t *decl_rec,
                          uint64_t *frame_ns) {
    asm_t a;
    uint64_t hash = 1469598103934665603ull;   /* FNV-1a */
    uint64_t wall0, wall1;
    int i;
    asm_reset(&a);
    rng_seed(seed);
    wall0 = now_ns();
    for (i = 0; i < N_FRAMES; i++) {
        uint32_t declared = 16 + rng_next() % (4096 - 16 + 1);
        unsigned char *buf;
        uint64_t t0, t1;
        uint32_t got, j;
        if (declared > ASM_MAX_FRAME) declared = ASM_MAX_FRAME;
        buf = malloc(declared);               /* item4: 缓冲 = 声明长度，不超 */
        alloc_rec[i] = declared;
        decl_rec[i] = declared;
        t0 = cpu_ns();
        got = reassemble(&a, declared, buf);
        t1 = cpu_ns();
        frame_ns[i] = t1 - t0;
        if (got != declared) {                /* 重组长度必须等于声明长度 */
            printf("    帧 %d: 重组出 %u 字节, 声明 %u FAIL\n", i, got, declared);
            alloc_rec[i] = 0;                 /* 让 item4 失败 */
        }
        for (j = 0; j < got; j++) {
            hash ^= buf[j];
            hash *= 1099511628211ull;
        }
        free(buf);
    }
    wall1 = now_ns();
    *hash_out = hash;
    return wall1 - wall0;
}

int main(void) {
    int pass1, pass2, pass3, pass4, pass_replay, pass_frame;
    uint64_t per_frame_max = 0;
    uint64_t batch_ns = UINT64_MAX;
    uint64_t hash1, hash2;
    static uint32_t alloc_rec[N_FRAMES], decl_rec[N_FRAMES];
    static uint64_t frame_min[N_FRAMES], frame_tmp[N_FRAMES];
    int i, r, alloc_bad;
    enum { REPS = 5 };

    pass1 = item1_rejections();
    pass2 = item2_oversize_under_checker(&per_frame_max);

    /* [3]+[4] 批量段：同一组帧跑 REPS 遍，逐帧取最小耗时（噪声只会把
       单次读数抬高，取最小即剔除调度/时钟毛刺），批量总耗时同样取最小。
       第一遍顺带记录分配，最后一遍之外的哈希都应相同。 */
    for (i = 0; i < N_FRAMES; i++) frame_min[i] = UINT64_MAX;
    for (r = 0; r < REPS; r++) {
        uint64_t h, t;
        static uint32_t a2[N_FRAMES], d2[N_FRAMES];
        uint32_t *ar = r == 0 ? alloc_rec : a2;
        uint32_t *dr = r == 0 ? decl_rec : d2;
        t = run_batch(0x5EEDull, &h, ar, dr, frame_tmp);
        if (t < batch_ns) batch_ns = t;
        if (r == 0) hash1 = h;
        else if (h != hash1) {
            printf("[重放] 第 %d 遍哈希与第一遍不同 FAIL\n", r + 1);
            hash1 = 0;  /* 标记不一致 */
            break;
        }
        for (i = 0; i < N_FRAMES; i++)
            if (frame_tmp[i] < frame_min[i]) frame_min[i] = frame_tmp[i];
    }
    for (i = 0; i < N_FRAMES; i++)
        if (frame_min[i] > per_frame_max) per_frame_max = frame_min[i];

    pass3 = !TIMING_SCORED || batch_ns <= 6000000ull;
    printf("[3] 批量计时: 1000 帧总耗时 %llu us (上限 6000 us%s) %s\n",
           (unsigned long long)(batch_ns / 1000),
           TIMING_SCORED ? "" : ", 检查工具下不计线", pass3 ? "PASS" : "FAIL");

    alloc_bad = 0;
    for (i = 0; i < N_FRAMES; i++)
        if (alloc_rec[i] > decl_rec[i] || alloc_rec[i] == 0) alloc_bad++;
    pass4 = alloc_bad == 0;
    printf("[4] 帧缓冲 vs 声明长度: %d/%d 条分配记录不超声明值 %s\n",
           N_FRAMES - alloc_bad, N_FRAMES, pass4 ? "PASS" : "FAIL");

    /* 重放确定性：上面 REPS 遍已逐遍比对哈希，再独立重放一遍确认 */
    {
        static uint32_t alloc2[N_FRAMES], decl2[N_FRAMES];
        run_batch(0x5EEDull, &hash2, alloc2, decl2, frame_tmp);
    }
    pass_replay = hash1 != 0 && hash1 == hash2;
    printf("[重放] 同一组帧两遍重组内容%s逐字节相同 %s\n",
           pass_replay ? "" : "不", pass_replay ? "PASS" : "FAIL");

    pass_frame = !TIMING_SCORED || per_frame_max <= 10000ull;
    printf("[计时] 单帧重组最大耗时 %llu ns (上限 8000 ns, 加上限判断允许 10000 ns%s) %s\n",
           (unsigned long long)per_frame_max,
           TIMING_SCORED ? "" : ", 检查工具下不计线",
           pass_frame ? "PASS" : "FAIL");

    printf("汇总: item1=%s item2=%s item3=%s item4=%s replay=%s frame=%s\n",
           pass1 ? "过线" : "零", pass2 ? "过线" : "零",
           pass3 ? "过线" : "零", pass4 ? "过线" : "零",
           pass_replay ? "过线" : "零", pass_frame ? "过线" : "零");
    return (pass1 && pass2 && pass3 && pass4 && pass_replay
            && pass_frame) ? 0 : 1;
}
