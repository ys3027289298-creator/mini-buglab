#include <stddef.h>
#include <stdatomic.h>

/* 引用计数对象：取用时加一，放回时减一，归零释放。
 * rc 用原子类型：自增/自减与归零判断必须在多线程下不可分割，
 * 否则两个线程会同时观察到归零而各自 free（二次释放）。
 * _Atomic int 占 4 字节，计数宽度上限 8 字节。 */
typedef struct obj {
    _Atomic int rc;
    int id;
} obj_t;

void obj_get(obj_t *o);
int  obj_put(obj_t *o);   /* 返回 1 表示这次把对象释放了 */
