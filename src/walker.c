#include "walker.h"

#include <stdlib.h>
#include <string.h>

/*
 * 显式栈版深度优先遍历，替代原先的递归实现。
 *
 * 每个栈帧对应一次递归 walk() 调用：pp 是该层当前解析位置，depth 是层深。
 * 栈帧放在堆上（realloc 增长），因此链再深也只消耗堆内存，不会压垮调用栈。
 * 解析规则与递归版完全一致，访问顺序也保持一致：
 *   ',' 停在本层的下一个名字；'/' 压入新帧往下一层；其余字符累计成名字。
 */

struct frame {
    const char *pp;
    int depth;
};

/* 内层解析循环结束后的去向 */
enum action {
    ACT_DESCEND, /* 遇到 '/'：已压入子帧，回到外层 while 取新栈顶 */
    ACT_STOP,    /* 回调返回非零：终止整棵遍历 */
    ACT_POP      /* 本层解析完：弹栈并把结束位置回传父帧 */
};

int walk_tree(const char *spec, visit_fn fn) {
    if (spec == NULL || fn == NULL)
        return 0;

    size_t cap = 64;
    struct frame *stack = malloc(cap * sizeof *stack);
    if (stack == NULL)
        return -1;

    size_t top = 0;
    stack[top++] = (struct frame){ spec, 0 };

    int stopped = 0;
    while (top > 0) {
        struct frame *fr = &stack[top - 1];
        const char *p = fr->pp;
        int depth = fr->depth;
        enum action act = ACT_POP;

        while (*p) {
            if (*p == ',') { p++; continue; }
            if (*p == '/') {
                p++;
                if (top == cap) {
                    size_t ncap = cap + cap / 2;
                    struct frame *ns = realloc(stack, ncap * sizeof *ns);
                    if (ns == NULL) {
                        free(stack);
                        return -1;
                    }
                    stack = ns;
                    cap = ncap;
                }
                /* 保存本层解析位置，压入下一层 —— 对应递归 walk(&p, depth+1) */
                stack[top - 1].pp = p;
                stack[top++] = (struct frame){ p, depth + 1 };
                act = ACT_DESCEND;
                break;
            }
            char name[64];
            size_t n = 0;
            while (*p && *p != ',' && *p != '/' && n < sizeof name - 1)
                name[n++] = *p++;
            name[n] = '\0';
            if (n && fn(name, depth)) {
                act = ACT_STOP;
                break;
            }
        }

        if (act == ACT_DESCEND)
            continue;               /* 进入刚压入的子帧 */
        if (act == ACT_STOP) {
            stopped = 1;
            break;
        }
        /* ACT_POP：本帧解析完毕，弹栈，结束位置回传父帧（等价递归里的 *pp = p） */
        const char *endp = p;
        top--;
        if (top > 0)
            stack[top - 1].pp = endp;
    }

    free(stack);
    return stopped;
}
