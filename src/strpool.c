#include "strpool.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * 两层结构（对应题面：池在服务端内存，串的内容落存储的字典表，比较走上层接口，
 * 报表按池的占用统计）：
 *
 *   1) spool_t.slots[] ——  <= 1 KiB 的定长槽池，每个槽 SPLEN+1 字节，
 *      前 SPLEN 字节存字符，最后 1 字节永远是结尾符。前 SPMAX 个“放得下”的
 *      新串直接驻留槽中，返回值指向槽内。
 *   2) spool_dict —— 池外的字典表：开放寻址哈希（桶内同时存键指针与哈希值，
 *      无删除故无需墓碑）+ bump arena 保存超长串和超出槽数的串内容。哈希同时
 *      索引槽内串和 arena 串，查找先用 64 位哈希整数比较、命中再 strcmp，
 *      保证万串批量下的 O(1) 平均去重。
 *
 * 小批量（<= SPMAX 个且长度 <= SPLEN）走与旧版一致的线性扫槽快路径，
 * 全程不申请堆内存；只有真正超出槽容量/槽数时才惰性建立字典表，
 * 并把已有槽迁入哈希。
 */

#define SPDICT_INIT_CAP 64      /* 哈希桶初始容量（2 的幂） */
#define SPDICT_MAX_LOAD 7       /* count*10 >= cap*7 时扩容（负载 ~0.7） */
#define SP_ARENA_BLOCK  (64u * 1024u)

typedef struct {
    const char *key;            /* 指向带 '\0' 的规范存储（槽内或 arena）；NULL=空桶 */
    uint64_t hash;              /* key 的哈希，查找时先比整数 */
} sp_entry;

struct spool_dict {
    sp_entry *tab;              /* 开放寻址桶 */
    size_t cap;                 /* 桶数，恒为 2 的幂 */
    size_t count;               /* 字典表登记的去重串数（含迁入的槽内串） */

    char  **blocks;             /* arena 块表 */
    size_t nblocks;
    size_t capblocks;
    char  *cur;                 /* 当前块的 bump 指针 */
    size_t cur_left;            /* 当前块剩余字节 */
    size_t arena_bytes;         /* 已申请 arena 块的总字节（报表用） */
};

/* FNV-1a 叠加一轮强混合：短串上分布均匀，低 bit 取模做桶索引也不 clustering */
static uint64_t sp_hash(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        h ^= (uint64_t)*p++;
        h *= 1099511628211ULL;
    }
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    return h;
}

static struct spool_dict *sp_dict_new(void) {
    struct spool_dict *d = (struct spool_dict *)calloc(1, sizeof(*d));
    if (d == NULL) return NULL;
    d->cap = SPDICT_INIT_CAP;
    d->tab = (sp_entry *)calloc(d->cap, sizeof(*d->tab));
    if (d->tab == NULL) {
        free(d);
        return NULL;
    }
    return d;
}

static void sp_dict_free(struct spool_dict *d) {
    if (d == NULL) return;
    free(d->tab);
    for (size_t i = 0; i < d->nblocks; i++) free(d->blocks[i]);
    free(d->blocks);
    free(d);
}

/* 在 arena 里复制一份 n 字节串并补上结尾符；任何情况下返回的串都带 '\0' */
static char *sp_arena_strdup(struct spool_dict *d, const char *s, size_t n) {
    size_t need = n + 1u;
    if (need > d->cur_left) {
        size_t blk = SP_ARENA_BLOCK;
        if (need > blk) blk = need; /* 超长串独占一块，仍保证块内容量 */
        char *b = (char *)malloc(blk);
        if (b == NULL) return NULL;
        if (d->nblocks == d->capblocks) {
            size_t nc = d->capblocks ? d->capblocks * 2 : 8;
            char **nb = (char **)realloc(d->blocks, nc * sizeof(*nb));
            if (nb == NULL) {
                free(b);
                return NULL;
            }
            d->blocks = nb;
            d->capblocks = nc;
        }
        d->blocks[d->nblocks++] = b;
        d->arena_bytes += blk;
        d->cur = b;
        d->cur_left = blk;
    }
    char *dst = d->cur;
    memcpy(dst, s, n);
    dst[n] = '\0';
    d->cur += need;
    d->cur_left -= need;
    return dst;
}

static const char *sp_dict_lookup(const struct spool_dict *d,
                                 const char *s, uint64_t h) {
    size_t mask = d->cap - 1;
    size_t i = (size_t)h & mask;
    while (d->tab[i].key != NULL) {
        if (d->tab[i].hash == h && strcmp(d->tab[i].key, s) == 0)
            return d->tab[i].key;
        i = (i + 1) & mask;
    }
    return NULL;
}

/* 登记一个已带结尾符的规范串；h 为其哈希。返回 0 成功，-1 内存不足 */
static int sp_dict_insert(struct spool_dict *d, const char *key, uint64_t h) {
    if (d->count * 10u >= d->cap * SPDICT_MAX_LOAD) {
        size_t newcap = d->cap * 2;
        sp_entry *nt = (sp_entry *)calloc(newcap, sizeof(*nt));
        if (nt == NULL) return -1;
        size_t mask = newcap - 1;
        for (size_t j = 0; j < d->cap; j++) {
            if (d->tab[j].key == NULL) continue;
            size_t i = (size_t)d->tab[j].hash & mask;
            while (nt[i].key != NULL) i = (i + 1) & mask;
            nt[i] = d->tab[j]; /* 哈希值随条目搬迁，无需重算 */
        }
        free(d->tab);
        d->tab = nt;
        d->cap = newcap;
    }
    size_t mask = d->cap - 1;
    size_t i = (size_t)h & mask;
    while (d->tab[i].key != NULL) i = (i + 1) & mask;
    d->tab[i].key = key;
    d->tab[i].hash = h;
    d->count++;
    return 0;
}

void spool_init(spool_t *p) {
    if (p == NULL) return;
    /* 整块清零：slots/used/n/dict 全部回到初始态；dict 保持 NULL 走小批量快路径 */
    memset(p, 0, sizeof(*p));
}

void spool_fini(spool_t *p) {
    if (p == NULL) return;
    sp_dict_free(p->dict);
    p->dict = NULL;
}

int spool_compare(const char *a, const char *b) {
    /* 上层比较统一入口：入参都是带结尾符的串，直接走 libc strcmp */
    return strcmp(a, b);
}

const char *spool_find(const spool_t *p, const char *s) {
    if (p == NULL || s == NULL) return NULL;
    if (p->dict != NULL)
        return sp_dict_lookup(p->dict, s, sp_hash(s));
    for (int i = 0; i < p->n; i++) {
        if (p->used[i] && strcmp(p->slots[i], s) == 0) return p->slots[i];
    }
    return NULL;
}

const char *spool_intern(spool_t *p, const char *s) {
    if (p == NULL || s == NULL) return NULL;
    size_t len = strlen(s);

    /* ---- 快路径：字典表未建立时，线性扫定长槽（与旧接口行为一致） ---- */
    if (p->dict == NULL) {
        for (int i = 0; i < p->n; i++) {
            if (p->used[i] && strcmp(p->slots[i], s) == 0) return p->slots[i];
        }
        /* 每槽 SP_SLOT_BYTES = SPLEN+1：len <= SPLEN 时字符 + '\0' 放得下 */
        if (p->n < SPMAX && len <= SPLEN) {
            int i = p->n++;
            p->used[i] = 1;
            memcpy(p->slots[i], s, len);
            p->slots[i][len] = '\0'; /* 关键修复：结尾符永远在槽内 */
            return p->slots[i];
        }

        /* 放不下（串太长或槽已满）：启用字典表，并把已有槽迁入哈希索引 */
        struct spool_dict *d = sp_dict_new();
        if (d == NULL) return NULL;
        p->dict = d;
        for (int i = 0; i < p->n; i++) {
            if (p->used[i] &&
                sp_dict_insert(d, p->slots[i], sp_hash(p->slots[i])) != 0) {
                spool_fini(p);
                return NULL;
            }
        }
    }

    /* ---- 字典路径：哈希去重，命中则返回既有规范地址（同一串同一地址） ---- */
    struct spool_dict *d = p->dict;
    uint64_t h = sp_hash(s);
    const char *hit = sp_dict_lookup(d, s, h);
    if (hit != NULL) return hit;

    const char *key;
    if (p->n < SPMAX && len <= SPLEN) {
        /* 还有空槽且串够短：继续驻留槽内，同时登记进字典哈希 */
        int i = p->n++;
        p->used[i] = 1;
        memcpy(p->slots[i], s, len);
        p->slots[i][len] = '\0';
        key = p->slots[i];
    } else {
        /* 任意长度的串都可以进 arena；复制体自带结尾符，绝不读越界 */
        key = sp_arena_strdup(d, s, len);
        if (key == NULL) return NULL;
    }
    if (sp_dict_insert(d, key, h) != 0) return NULL;
    return key;
}

int spool_count(const spool_t *p) {
    if (p == NULL) return 0;
    return p->dict != NULL ? (int)p->dict->count : p->n;
}

int spool_slots_used(const spool_t *p) {
    return p != NULL ? p->n : 0;
}

void spool_stats(const spool_t *p, spool_stats_t *out) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->slots_total = SPMAX;
    out->pool_bytes = sizeof(spool_t);
    if (p == NULL) return;
    out->slots_used = p->n;
    out->interned_total = spool_count(p);
    if (p->dict != NULL) {
        out->dict_bytes = p->dict->cap * sizeof(*p->dict->tab)
                        + p->dict->arena_bytes
                        + sizeof(*p->dict);
    }
}
