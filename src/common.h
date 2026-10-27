#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <sys/stat.h>
#define APP_NAME "Rosetta Stoned"
static inline void app_support(char *out, size_t cap) {
    const char *home = getenv("HOME");
    snprintf(out, cap, "%s/Library/Application Support/" APP_NAME, home ? home : "/tmp");
    mkdir(out, 0755);
}
#define PAP_MIN(a, b) ((a) < (b) ? (a) : (b))
#define PAP_MAX(a, b) ((a) > (b) ? (a) : (b))
#define PAP_CLAMP(x, a, b) PAP_MIN(PAP_MAX((x), (a)), (b))
#define PAP_COUNTOF(a) (sizeof(a) / sizeof((a)[0]))
static inline double now_ms(void) {
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6;
}
static inline void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, APP_NAME ": out of memory\n"); abort(); }
    return p;
}
static inline void *xcalloc(size_t n, size_t s) {
    void *p = calloc(n ? n : 1, s ? s : 1);
    if (!p) { fprintf(stderr, APP_NAME ": out of memory\n"); abort(); }
    return p;
}
static inline void *xrealloc(void *p, size_t n) {
    p = realloc(p, n ? n : 1);
    if (!p) { fprintf(stderr, APP_NAME ": out of memory\n"); abort(); }
    return p;
}
static inline char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *p = xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}
#define PAP_GROW(ptr, cap, need)                                              \
    do {                                                                      \
        if ((need) > (cap)) {                                                 \
            size_t _nc = (cap) ? (cap) * 2 : 16;                              \
            while (_nc < (size_t)(need)) _nc *= 2;                            \
            (ptr) = xrealloc((ptr), _nc * sizeof(*(ptr)));                    \
            (cap) = _nc;                                                      \
        }                                                                     \
    } while (0)
