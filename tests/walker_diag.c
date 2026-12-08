#define _POSIX_C_SOURCE 200809L

/*
 * walker_diag.c —— 崩溃现场诊断（只读，不参与修复后的正式遍历）
 *
 * 保留修复前的递归实现，用它回答两个问题：
 *   1. 每层递归在运行时实际占多少栈字节（读栈指针相减得到，不按节点总数估）；
 *   2. 在当前检查模式下实际撑到第几层崩溃（fork 子进程跑，SIGSEGV 现场记录 sp）。
 *
 * 用法：
 *   ./walker_diag probe <depth>     # 递归走到 depth 层，打印当前 sp 与每层字节数
 *   ./walker_diag crash <depth>     # 递归冲 depth 层，崩溃时信号处理器打印 sp/层数
 *
 * 栈指针从运行时读取：x86_64 直接读 rsp，其余架构退回 __builtin_frame_address。
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile int g_depth_reached;
static volatile uintptr_t g_sp_at_crash;

static uintptr_t read_sp(void) {
#if defined(__x86_64__)
    uintptr_t sp;
    __asm__ volatile("mov %%rsp, %0" : "=r"(sp));
    return sp;
#elif defined(__i386__)
    uintptr_t sp;
    __asm__ volatile("mov %%esp, %0" : "=r"(sp));
    return sp;
#else
    return (uintptr_t)__builtin_frame_address(0);
#endif
}

/* 修复前的递归实现原样保留，仅加诊断埋点。
 * g_deep_sp 在最深帧内部捕获（返回后父帧 sp 已恢复，那时再读无意义）。 */
static volatile uintptr_t g_deep_sp;

__attribute__((noinline))
static void sp_probe(int levels) {
    char sink[64];
    memset(sink, 0, sizeof sink);
    if (levels <= 0) {
        g_deep_sp = read_sp();
        return;
    }
    sp_probe(levels - 1);
}

static int walk_rec(const char **pp, int depth, int probe_limit) {
    g_depth_reached = depth;
    const char *p = *pp;
    char name[64];
    while (*p) {
        if (*p == ',') { p++; continue; }
        if (*p == '/') {
            p++;
            if (walk_rec(&p, depth + 1, probe_limit)) return 1;
            continue;
        }
        size_t n = 0;
        while (*p && *p != ',' && *p != '/' && n < sizeof name - 1)
            name[n++] = *p++;
        name[n] = '\0';
        (void)name;
        if (probe_limit > 0 && depth >= probe_limit) { *pp = p; return 0; }
    }
    *pp = p;
    return 0;
}

static void on_segv(int sig, siginfo_t *si, void *ctx) {
    (void)sig;
    (void)si;
    (void)ctx;
    g_sp_at_crash = read_sp();
    /* 异步信号安全输出 */
    const char msg[] = "CRASH_SITE captured\n";
    write(1, msg, sizeof msg - 1);
    _exit(139); /* 128 + SIGSEGV(11) */
}

/* 构造 depth 层深链：a/a/.../z，共 depth+1 个节点 */
static char *make_chain(int depth) {
    size_t len = (size_t)depth * 2 + 2;
    char *s = malloc(len);
    size_t o = 0;
    for (int i = 0; i < depth; i++) { s[o++] = 'a'; s[o++] = '/'; }
    s[o++] = 'z';
    s[o] = '\0';
    return s;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s probe|limit|crash|asan-crash <depth>\n", argv[0]);
        return 2;
    }
    int depth = atoi(argv[2]);
    char *spec = make_chain(depth);

    if (strcmp(argv[1], "probe") == 0) {
        uintptr_t sp0 = read_sp();
        sp_probe(depth);                 /* 最深帧内部把 sp 记到 g_deep_sp */
        /* depth 次递归调用 + 末帧，共 depth+1 个栈帧 */
        printf("probe_depth=%d sp_top=0x%lx sp_at_depth=0x%lx delta=%lu bytes_per_frame=%lu\n",
               depth, (unsigned long)sp0, (unsigned long)g_deep_sp,
               (unsigned long)(sp0 - g_deep_sp),
               (unsigned long)((sp0 - g_deep_sp) / (uintptr_t)(depth + 1)));
        free(spec);
        return 0;
    }

    /* limit：递归走到 depth 层即正常返回，用于二分实测崩溃临界点 */
    if (strcmp(argv[1], "limit") == 0) {
        const char *p = spec;
        int rc = walk_rec(&p, 0, depth);
        printf("limit_ok depth_reached=%d rc=%d\n", g_depth_reached, rc);
        free(spec);
        return 0;
    }

    if (strcmp(argv[1], "crash") == 0) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = on_segv;
        sa.sa_flags = SA_SIGINFO;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGABRT, &sa, NULL);   /* ASAN 栈溢出走 abort 路径时也接住 */

        uintptr_t sp0 = read_sp();
        const char *p = spec;
        walk_rec(&p, 0, 0);              /* 不设限，一直冲到崩 */
        /* 没崩（例如 plain 模式栈够大） */
        printf("no_crash depth_reached=%d sp0=0x%lx\n",
               g_depth_reached, (unsigned long)sp0);
        free(spec);
        return 0;
    }

    /* asan-crash：故意不装任何处理器，让 sanitizer 输出带 sp 的原生栈溢出报告 */
    if (strcmp(argv[1], "asan-crash") == 0) {
        const char *p = spec;
        walk_rec(&p, 0, 0);
        printf("no_crash depth_reached=%d\n", g_depth_reached);
        free(spec);
        return 0;
    }

    fprintf(stderr, "unknown mode %s\n", argv[1]);
    return 2;
}
