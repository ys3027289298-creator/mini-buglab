#define _POSIX_C_SOURCE 200809L

/*
 * walker_server.c —— 目录树遍历服务端
 *
 * 遍历在服务端完成：启动时对给定树描述跑一遍显式栈 walk_tree，节点信息落盘到
 * 目录表（dir_table.tsv），层统计落 level_counts.tsv。之后只从存储读，不再重算。
 *
 * 路由（HTTP/1.0，无第三方依赖）：
 *   GET /              前端页面：按层级渲染
 *   GET /api/levels    每层节点数（报表数据，JSON）
 *   GET /api/nodes     目录表全量（JSON，seq/depth/name）
 *   GET /health        存活探针
 *
 * 用法：./walker_server <port> <tree-spec> [store-dir]
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "walker.h"
#include "walker_store.h"

#define LISTEN_BACKLOG 16
#define STORE_DEFAULT "artifacts/store"

static const char *INDEX_HTML =
"<!doctype html><html lang=\"zh\"><head><meta charset=\"utf-8\">"
"<title>目录树层级报表</title><style>"
"body{font-family:system-ui,sans-serif;margin:2rem;background:#0f1115;color:#e6e6e6}"
"h1{font-size:1.2rem}table{border-collapse:collapse;margin-top:1rem}"
"td,th{border:1px solid #333;padding:.35rem .8rem;text-align:right}"
"th{background:#1c2027}.bar{height:14px;background:#4f8cff;border-radius:3px}"
".muted{color:#8a8f98;font-size:.85rem}</style></head><body>"
"<h1>目录树遍历 · 每层节点数</h1>"
"<p class=\"muted\">服务端遍历后落目录表，前端按层级渲染。</p>"
"<table id=\"t\"><thead><tr><th>层级</th><th>节点数</th><th>分布</th></tr></thead><tbody></tbody></table>"
"<p id=\"sum\" class=\"muted\"></p>"
"<script>"
"fetch('/api/levels').then(r=>r.json()).then(d=>{"
"  const tb=document.querySelector('#t tbody');let total=0,max=1;"
"  d.levels.forEach(x=>{total+=x.count;if(x.count>max)max=x.count;});"
"  d.levels.forEach(x=>{"
"    const tr=document.createElement('tr');"
"    tr.innerHTML='<td>'+x.depth+'</td><td>'+x.count+'</td>'"
"      +'<td><div class=\"bar\" style=\"width:'+Math.round(420*x.count/max)+'px\"></div></td>';"
"    tb.appendChild(tr);});"
"  document.getElementById('sum').textContent='共 '+d.levels.length+' 层，节点总数 '+total;"
"});</script></body></html>";

static void send_all(int fd, const char *s) {
    size_t len = strlen(s);
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, s + (off_t)off, len - off, 0);
        if (w <= 0) return;
        off += (size_t)w;
    }
}

static void send_response(int fd, int code, const char *ctype, const char *body) {
    char hdr[512];
    int n = snprintf(hdr, sizeof hdr,
        "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Connection: close\r\n\r\n",
        code, code == 200 ? "OK" : "NotFound", ctype, strlen(body));
    if (n > 0) send_all(fd, hdr);
    send_all(fd, body);
}

/* 从目录表读全量节点，拼成 JSON 响应体 */
static char *read_nodes_json(const char *dir) {
    char path[1024];
    snprintf(path, sizeof path, "%s/dir_table.tsv", dir);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) return NULL;

    size_t cap = 1 << 16, len = 0;
    char *buf = malloc(cap);
    len += (size_t)snprintf(buf + len, cap - len, "{\"nodes\":[");
    char line[512];
    int first = 1;
    while (fgets(line, sizeof line, fp)) {
        long seq, depth;
        char name[256];
        if (sscanf(line, "%ld\t%ld\t%255[^\n]", &seq, &depth, name) != 3)
            continue;
        const char *frag = first ? "{" : ",{";
        size_t need = strlen(frag) + strlen(name) + 64;
        if (len + need >= cap) {
            while (len + need >= cap) cap *= 2;
            buf = realloc(buf, cap);
        }
        len += (size_t)snprintf(buf + len, cap - len,
            "%s\"seq\":%ld,\"depth\":%ld,\"name\":\"%s\"}", frag, seq, depth, name);
        first = 0;
    }
    if (len + 4 >= cap) buf = realloc(buf, cap + 4);
    len += (size_t)snprintf(buf + len, cap - len, "]}");
    fclose(fp);
    return buf;
}

static char *read_levels_json(const char *dir) {
    char path[1024];
    snprintf(path, sizeof path, "%s/level_counts.tsv", dir);
    FILE *fp = fopen(path, "r");
    if (fp == NULL) return NULL;

    size_t cap = 1 << 14, len = 0;
    char *buf = malloc(cap);
    len += (size_t)snprintf(buf + len, cap - len, "{\"levels\":[");
    char line[128];
    int first = 1;
    while (fgets(line, sizeof line, fp)) {
        int depth; long count;
        if (sscanf(line, "%d\t%ld", &depth, &count) != 2)
            continue;
        const char *frag = first ? "{" : ",{";
        size_t need = strlen(frag) + 48;
        if (len + need >= cap) {
            while (len + need >= cap) cap *= 2;
            buf = realloc(buf, cap);
        }
        len += (size_t)snprintf(buf + len, cap - len,
            "%s\"depth\":%d,\"count\":%ld}", frag, depth, count);
        first = 0;
    }
    if (len + 4 >= cap) buf = realloc(buf, cap + 4);
    len += (size_t)snprintf(buf + len, cap - len, "]}");
    fclose(fp);
    return buf;
}

static struct walker_store *g_st;
static int store_cb(const char *name, int depth) {
    return walker_store_append(name, depth, g_st);
}

static void reap(int sig) {
    (void)sig;
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <port> <tree-spec> [store-dir]\n", argv[0]);
        return 2;
    }
    int port = atoi(argv[1]);
    const char *spec = argv[2];
    const char *dir = argc >= 4 ? argv[3] : STORE_DEFAULT;

    /* 服务端遍历并落存储 */
    static struct walker_store st;
    g_st = &st;
    if (walker_store_open(&st, dir) != 0) {
        perror("walker_store_open");
        return 1;
    }
    int wrc = walk_tree(spec, store_cb);
    if (walker_store_close(&st) != 0 || wrc != 0) {
        fprintf(stderr, "traversal/store failed rc=%d\n", wrc);
        return 1;
    }

    signal(SIGCHLD, reap);
    signal(SIGPIPE, SIG_IGN);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        perror("bind"); return 1;
    }
    if (listen(lfd, LISTEN_BACKLOG) != 0) { perror("listen"); return 1; }
    fprintf(stderr, "walker_server on :%d store=%s\n", port, dir);

    for (;;) {
        int cfd = accept(lfd, NULL, NULL);
        if (cfd < 0) continue;
        pid_t pid = fork();
        if (pid == 0) {
            close(lfd);
            char req[1024];
            ssize_t n = recv(cfd, req, sizeof req - 1, 0);
            if (n <= 0) { close(cfd); _exit(0); }
            req[n] = '\0';
            char method[8], path[256], proto[16];
            if (sscanf(req, "%7s %255s %15s", method, path, proto) < 2) {
                send_response(cfd, 404, "text/plain", "bad request");
                close(cfd); _exit(0);
            }
            if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
                send_response(cfd, 200, "text/html; charset=utf-8", INDEX_HTML);
            } else if (strcmp(path, "/api/levels") == 0) {
                char *b = read_levels_json(dir);
                send_response(cfd, b ? 200 : 404, "application/json",
                              b ? b : "{\"error\":\"no level data\"}");
                free(b);
            } else if (strcmp(path, "/api/nodes") == 0) {
                char *b = read_nodes_json(dir);
                send_response(cfd, b ? 200 : 404, "application/json",
                              b ? b : "{\"error\":\"no node data\"}");
                free(b);
            } else if (strcmp(path, "/health") == 0) {
                send_response(cfd, 200, "application/json", "{\"ok\":true}");
            } else {
                send_response(cfd, 404, "text/plain", "not found");
            }
            close(cfd);
            _exit(0);
        }
        close(cfd);
    }
}
