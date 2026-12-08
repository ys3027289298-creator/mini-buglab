#ifndef STRPOOL_H
#define STRPOOL_H

#include <stddef.h>

/* 字符串池：同样的串只存一份，返回同一地址。
 *
 * 几何与四道门的关系：
 *   SPLEN 是单个槽可承载的最大“字符数”（题面里的槽宽 24）。
 *   旧实现把槽声明成 char slots[SPMAX][SPLEN]，长度恰好 24 的串会把
 *   24 字节槽全部占满，结尾符 '\0' 无处可放；strcmp/strlen 于是越过
 *   槽尾读到相邻槽的字节。
 *   修复后每个槽按 SPLEN+1 字节分配：SPLEN 个字符之外永远留 1 字节给
 *   结尾符，任何长度 <= SPLEN 的串都在槽内以 '\0' 收尾。
 *
 *   超出槽容量的串（长度 > SPLEN）以及超出 SPMAX 个槽的去重串，内容
 *   落到池之外的“字典表”（堆上的开放寻址哈希 +  bump  arena），
 *   spool_t 本身仍是符号表可量的定长池对象（<= 1 KiB）。
 */
#define SPMAX 32            /* 服务端内存里的定长槽数 */
#define SPLEN 24            /* 每槽最多存的字符数（不含结尾符） */
#define SP_SLOT_BYTES (SPLEN + 1) /* 每槽实际字节数：字符 + 结尾符 */

typedef struct spool_dict spool_dict; /* 存储的字典表，定义在 strpool.c */

typedef struct {
    char slots[SPMAX][SP_SLOT_BYTES]; /* 每槽 SPLEN 字符 + 1 个 '\0' */
    int  used[SPMAX];
    int  n;                           /* 已占用的定长槽数（池驻留层） */
    spool_dict *dict;                 /* 字典表；NULL 表示尚未启用（小批量零堆分配） */
} spool_t;

void  spool_init(spool_t *p);
void  spool_fini(spool_t *p);                 /* 释放字典表；未启用时为空操作 */

const char *spool_intern(spool_t *p, const char *s); /* 去重驻留，返回带结尾符的串 */
const char *spool_find(const spool_t *p, const char *s); /* 上层查找接口：只查不存 */

int   spool_count(const spool_t *p);          /* 去重串总数（槽 + 字典表），报表用 */
int   spool_slots_used(const spool_t *p);     /* 定长槽占用数，即 p->n */

/* 上层比较接口：语义与 strcmp 一致，比较始终在带结尾符的串上进行 */
int   spool_compare(const char *a, const char *b);

/* 池占用报表：池本体尺寸用符号表量（nm -S 量导出的 spool_t 符号），
 * 字典表字节数是池外存储，单独统计，不计入 1 KiB 池上限。 */
typedef struct {
    int    slots_total;    /* SPMAX */
    int    slots_used;     /* 定长槽已用 */
    int    interned_total; /* 去重后的串总数 */
    size_t pool_bytes;     /* sizeof(spool_t) */
    size_t dict_bytes;     /* 字典表哈希 + arena 的堆占用 */
} spool_stats_t;

void spool_stats(const spool_t *p, spool_stats_t *out);

#endif /* STRPOOL_H */
