/* 验收项 4：计数本身（obj_t.rc）的宽度用符号表量，上限 8 字节。
 * 编译期先做一道硬断言，运行期再由 nm/readelf 从符号表核对。 */
#include <stdio.h>
#include <stdatomic.h>
#include "refcnt.h"

_Static_assert(sizeof(((obj_t *)0)->rc) <= 8,
               "refcount field must not exceed 8 bytes");

obj_t rc_size_probe;   /* 导出符号，供 nm/readelf 从符号表测量 */

int main(void) {
    printf("sizeof_rc=%zu sizeof_obj=%zu sizeof_atomic_int=%zu\n",
           sizeof rc_size_probe.rc, sizeof rc_size_probe,
           sizeof(_Atomic int));
    return sizeof rc_size_probe.rc <= 8 ? 0 : 2;
}
