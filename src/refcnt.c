#include "refcnt.h"

#include <stdlib.h>

void obj_get(obj_t *o) {
    if (o) o->rc++;
}

int obj_put(obj_t *o) {
    if (!o) return 0;
    if (o->rc <= 0) return 0;
    o->rc--;
    if (o->rc == 0) {
        free(o);
        return 1;
    }
    return 0;
}
