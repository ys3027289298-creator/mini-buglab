#include <stddef.h>

/* 引用计数对象：取用时加一，放回时减一，归零释放。 */
typedef struct obj {
    int rc;
    int id;
} obj_t;

void obj_get(obj_t *o);
int  obj_put(obj_t *o);   /* 返回 1 表示这次把对象释放了 */
