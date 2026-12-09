#include "splitter.h"

#include <string.h>

int split_count(const char *s, char sep) {
    if (!s || !*s) return 0;
    int n = 1;
    for (const char *p = s; *p; p++) if (*p == sep) n++;
    return n;
}

int split_span(const char *s, char sep, int i, size_t *from, size_t *to) {
    if (!s || i < 0) return 0;
    int idx = 0;
    size_t start = 0;
    for (size_t k = 0;; k++) {
        if (s[k] == sep || s[k] == '\0') {
            if (idx == i) { *from = start; *to = k; return 1; }
            idx++;
            start = k + 1;
            if (s[k] == '\0') return 0;
        }
    }
}

int split_spans(const char *s, char sep, size_t *from, size_t *to, int cap) {
    if (!s || cap < 0) return 0;
    int n = 0;
    size_t start = 0;
    for (size_t k = 0;; k++) {
        char c = s[k];
        if (c == sep || c == '\0') {
            if (n < cap) {
                from[n] = start;
                to[n] = k;
            }
            n++;
            if (c == '\0') break;
            start = k + 1;
        }
    }
    return n;
}
