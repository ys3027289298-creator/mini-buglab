#include <stdio.h>
#include "walker.h"

static int count = 0;

static int cb(const char *name, int depth) {
    (void)name; (void)depth;
    count++;
    return 0;
}

int main(void) {
    static char spec[100000];
    size_t o = 0;
    for (int i = 0; i < 40000; i++) { spec[o++] = 'a'; spec[o++] = '/'; }
    spec[o++] = 'z';
    spec[o] = '\0';
    walk_tree(spec, cb);
    printf("walker: visited=%d\n", count);
    return 0;
}
