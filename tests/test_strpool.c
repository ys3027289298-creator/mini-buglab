#include <stdio.h>
#include <string.h>
#include "strpool.h"

int main(void) {
    static spool_t p;
    spool_init(&p);
    printf("strpool: a=%s\n", spool_intern(&p, "alpha"));
    /* 长度正好等于槽宽，结尾符被挤掉 */
    char buf[SPLEN + 1];
    memset(buf, 'x', SPLEN);
    buf[SPLEN] = '\0';
    const char *r = spool_intern(&p, buf);
    printf("strpool: len=%zu\n", strlen(r));
    printf("strpool: n=%d\n", spool_count(&p));
    /* 再 intern 同一个长串，比较时会读过槽尾 */
    printf("strpool: again=%d\n", spool_intern(&p, buf) == r);
    return 0;
}
