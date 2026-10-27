#include "words.h"
#include <pthread.h>
#include <stdatomic.h>
#include <strings.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <limits.h>
#define MAX_FILES 200000
#define MAX_FILE_SIZE (2u << 20)
#define MAX_WORDS 1000000
extern void app_post_wakeup(void);
typedef struct {
    char *root;
    char **rel;
    int nrel;
    uint64_t token;
} Job;
static atomic_int READY;
static atomic_ullong TOKEN;
static const char **SORTED;
static int NSORTED;
static int cmp_ci(const void *a, const void *b) {
    const char *x = *(const char *const *)a, *y = *(const char *const *)b;
    int c = strcasecmp(x, y);
    return c ? c : strcmp(x, y);
}
static int skip_ext(const char *name) {
    static const char *bin[] = { ".png", ".jpg", ".jpeg", ".gif", ".ico", ".icns", ".pdf", ".zip", ".gz", ".tar", ".jar",
                                 ".class", ".o", ".a", ".dylib", ".so", ".exe", ".bin", ".mp3", ".mp4", ".mov", ".ttf",
                                 ".otf", ".woff", ".woff2", ".pyc", ".db", ".sqlite", ".lock", ".min.js", ".map", NULL };
    size_t n = strlen(name);
    for (const char **e = bin; *e; e++) {
        size_t k = strlen(*e);
        if (n > k && !strcasecmp(name + n - k, *e)) return 1;
    }
    return 0;
}
static void *index_main(void *arg) {
    Job *j = arg;
    uint32_t cap = 1u << 20;
    uint32_t *slots = xcalloc(cap, sizeof(uint32_t));
    char *pool = NULL;
    size_t plen = 0, pcap = 0;
    int nwords = 0;
    char *buf = xmalloc(MAX_FILE_SIZE);
    char path[PATH_MAX];
    for (int f = 0; f < j->nrel && nwords < MAX_WORDS; f++) {
        if (atomic_load(&TOKEN) != j->token) break;
        if (skip_ext(j->rel[f])) continue;
        snprintf(path, sizeof(path), "%s/%s", j->root, j->rel[f]);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        ssize_t n = read(fd, buf, MAX_FILE_SIZE);
        close(fd);
        if (n <= 0) continue;
        if (memchr(buf, 0, (size_t)PAP_MIN(n, 4096))) continue;
        for (ssize_t i = 0; i < n;) {
            unsigned char c = (unsigned char)buf[i];
            if (!(isalpha(c) || c == '_' || c >= 0x80)) { i++; continue; }
            ssize_t s = i;
            while (i < n && (isalnum((unsigned char)buf[i]) || buf[i] == '_' || (unsigned char)buf[i] >= 0x80)) i++;
            ssize_t len = i - s;
            if (len < 3 || len > 64) continue;
            uint32_t h = 2166136261u;
            for (ssize_t k = s; k < i; k++) h = (h ^ (unsigned char)buf[k]) * 16777619u;
            uint32_t at = h & (cap - 1);
            int found = 0;
            while (slots[at] && pool) {
                const char *w = pool + slots[at] - 1;
                if ((ssize_t)strlen(w) == len && !memcmp(w, buf + s, (size_t)len)) { found = 1; break; }
                at = (at + 1) & (cap - 1);
            }
            if (found) continue;
            if ((uint32_t)nwords * 2 >= cap || nwords >= MAX_WORDS) continue;
            if (plen + (size_t)len + 1 > pcap) {
                pcap = pcap ? pcap * 2 : (1u << 20);
                while (plen + (size_t)len + 1 > pcap) pcap *= 2;
                pool = xrealloc(pool, pcap);
            }
            memcpy(pool + plen, buf + s, (size_t)len);
            pool[plen + (size_t)len] = 0;
            slots[at] = (uint32_t)plen + 1;
            plen += (size_t)len + 1;
            nwords++;
        }
    }
    free(buf);
    const char **sorted = xmalloc(sizeof(char *) * (size_t)(nwords ? nwords : 1));
    int k = 0;
    for (uint32_t i = 0; i < cap; i++) if (slots[i]) sorted[k++] = pool + slots[i] - 1;
    free(slots);
    qsort(sorted, (size_t)k, sizeof(char *), cmp_ci);
    if (atomic_load(&TOKEN) == j->token) {
        SORTED = sorted;
        NSORTED = k;
        atomic_store(&READY, 1);
        app_post_wakeup();
    } else {
        free(sorted);
        free(pool);
    }
    for (int i = 0; i < j->nrel; i++) free(j->rel[i]);
    free(j->rel);
    free(j->root);
    free(j);
    return NULL;
}
void words_index_project(Project *p) {
    if (!p || !proj_ready(p)) return;
    Job *j = xcalloc(1, sizeof(Job));
    j->root = xstrdup(p->root);
    j->nrel = (int)PAP_MIN(p->nfiles, (uint32_t)MAX_FILES);
    j->rel = xmalloc(sizeof(char *) * (size_t)(j->nrel ? j->nrel : 1));
    for (int i = 0; i < j->nrel; i++) j->rel[i] = xstrdup(proj_rel(p, p->files[i]));
    j->token = atomic_fetch_add(&TOKEN, 1) + 1;
    atomic_store(&READY, 0);
    pthread_t th;
    pthread_create(&th, NULL, index_main, j);
    pthread_detach(th);
}
int words_lookup(const char *prefix, int n, const char **out, int max) {
    if (!atomic_load(&READY) || n <= 0) return 0;
    int lo = 0, hi = NSORTED;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (strncasecmp(SORTED[mid], prefix, (size_t)n) < 0) lo = mid + 1;
        else hi = mid;
    }
    int k = 0;
    for (int i = lo; i < NSORTED && k < max; i++) {
        if (strncasecmp(SORTED[i], prefix, (size_t)n)) break;
        out[k++] = SORTED[i];
    }
    return k;
}
