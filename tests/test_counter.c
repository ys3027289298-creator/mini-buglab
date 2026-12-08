#include <stdio.h>
#include <string.h>
#include "counter.h"

int main(void) {
    counter_t c;
    counter_init(&c);
    counter_add(&c, "hits", 5);
    cslot_t *s = counter_slot(&c, "hits");
    counter_drop(&c, "hits");
    /* 槽位名义上已经回收，名字也被清空，这里还拿它当有效槽用 */
    printf("counter: used=%d len=%zu\n", s->used, strlen(s->name));
    strcpy(s->name, "reused_by_dangling_pointer");
    printf("counter: name=%s\n", s->name);
    counter_add(&c, "reused_by_dangling_pointer", 7);
    printf("counter: get=%ld\n", counter_get(&c, "reused_by_dangling_pointer"));
    return 0;
}
