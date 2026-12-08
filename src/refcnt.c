#include "refcnt.h"

#include <stdlib.h>

void obj_get(obj_t *o) {
    if (o)
        /* relaxed：只需要原子地加一，无伴随的共享数据访问 */
        atomic_fetch_add_explicit(&o->rc, 1, memory_order_relaxed);
}

int obj_put(obj_t *o) {
    if (!o) return 0;
    /* fetch_sub 原子地返回减之前的旧值：只有拿到 1 的线程
     * 会看到 1->0 的过渡。该判断由单条原子指令完成，
     * 并发下不可能有第二个线程重复成立，因此 free 恰好一次。
     * acq_rel：与其它线程在释放前对对象的读写建立同步关系。 */
    int old = atomic_fetch_sub_explicit(&o->rc, 1, memory_order_acq_rel);
    if (old == 1) {
        free(o);
        return 1;
    }
    return 0;
}
