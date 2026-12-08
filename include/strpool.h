#include <stddef.h>

/* 字符串池：同样的串只存一份，返回同一地址。 */
#define SPMAX 32
#define SPLEN 24

typedef struct {
    char slots[SPMAX][SPLEN];
    int  used[SPMAX];
    int  n;
} spool_t;

void spool_init(spool_t *p);
const char *spool_intern(spool_t *p, const char *s);
int  spool_count(spool_t *p);
