#include <stddef.h>

/* 对象跟踪表：登记指针，释放时销号，查询时返回是否还在。 */
#define TMAX 64

typedef struct {
    void *ptr;
    int alive;
} tslot_t;

typedef struct {
    tslot_t s[TMAX];
    int n;
} tracker_t;

void tracker_init(tracker_t *t);
int  tracker_add(tracker_t *t, void *p);
void tracker_release(tracker_t *t, void *p);
int  tracker_alive(tracker_t *t, void *p);
int  tracker_count(tracker_t *t);
