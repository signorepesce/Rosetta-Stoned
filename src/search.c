#include "search.h"
#include "textbuf.h"
#include <pthread.h>
#include <stdatomic.h>
#include <dispatch/dispatch.h>
#include <regex.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <limits.h>
#include <strings.h>
extern void app_post_wakeup(void);
#define MAX_HITS 20000
#define CHUNKS 64
typedef struct { SearchHit *v; int n, cap; } HitList;
typedef struct {
    char *root;
    char **rel;
    uint32_t nrel;
    char query[512];
    int regex;
    regex_t re;
    uint64_t token;
    HitList lists[CHUNKS];
    atomic_int total;
    atomic_int scanned;
} Job;
static atomic_ullong TOKEN;
static atomic_int BUSY;
static Job *DONE;
static SearchHit *HITS;
static int NHITS;
static double ELAPSED;
static char LASTQ[512];
static void add_hit(HitList *l, uint32_t file, const char *buf, size_t n, size_t ms, size_t me, int line) {
    size_t ls = ms;
    while (ls > 0 && buf[ls - 1] != '\n') ls--;
    size_t le = me;
    while (le < n && buf[le] != '\n') le++;
    PAP_GROW(l->v, l->cap, l->n + 1);
    SearchHit *h = &l->v[l->n++];
    h->file = file;
    h->line = line;
    h->col = (int)(ms - ls);
    h->len = (int)(me - ms);
    size_t ps = ls;
    while (ps < ms && (buf[ps] == ' ' || buf[ps] == '\t')) ps++;
    if (ms - ps > 60) ps = ms - 40;
    size_t pl = PAP_MIN(le - ps, sizeof(h->preview) - 1);
    memcpy(h->preview, buf + ps, pl);
    h->preview[pl] = 0;
    for (size_t i = 0; i < pl; i++) if (h->preview[i] == '\t' || h->preview[i] == '\r') h->preview[i] = ' ';
    h->pcol = (int)(ms - ps);
}
static void scan_file(Job *j, uint32_t fi, HitList *l) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", j->root, j->rel[fi]);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) || st.st_size <= 0 || st.st_size > (256 << 20)) { close(fd); return; }
    size_t n = (size_t)st.st_size;
    char *buf = mmap(NULL, n, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (buf == MAP_FAILED) return;
    atomic_fetch_add(&j->scanned, 1);
    if (memchr(buf, 0, PAP_MIN(n, (size_t)4096))) { munmap(buf, n); return; }
    size_t pos = 0, nl_pos = 0;
    int line = 0;
    size_t qn = strlen(j->query);
    for (;;) {
        if (atomic_load(&j->total) >= MAX_HITS || atomic_load(&TOKEN) != j->token) break;
        size_t ms, me;
        if (j->regex) {
            size_t le = pos;
            while (le < n && buf[le] != '\n') le++;
            if (pos >= n) break;
            size_t ll = le - pos;
            char stackbuf[4096], *line_s = ll < sizeof(stackbuf) ? stackbuf : xmalloc(ll + 1);
            memcpy(line_s, buf + pos, ll);
            line_s[ll] = 0;
            regmatch_t m;
            int ok = regexec(&j->re, line_s, 1, &m, 0) == 0 && m.rm_eo > m.rm_so;
            if (line_s != stackbuf) free(line_s);
            if (ok) {
                ms = pos + (size_t)m.rm_so;
                me = pos + (size_t)m.rm_eo;
                add_hit(l, fi, buf, n, ms, me, line);
                atomic_fetch_add(&j->total, 1);
            }
            pos = le + 1;
            line++;
            continue;
        }
        const char *q = pap_memmem(buf + pos, n - pos, j->query, qn);
        if (!q) break;
        ms = (size_t)(q - buf);
        me = ms + qn;
        line += (int)pap_count_nl(buf + nl_pos, ms - nl_pos);
        nl_pos = ms;
        add_hit(l, fi, buf, n, ms, me, line);
        atomic_fetch_add(&j->total, 1);
        size_t le = me;
        while (le < n && buf[le] != '\n') le++;
        pos = le;
        if (pos >= n) break;
    }
    munmap(buf, n);
}
typedef struct { Job *j; uint32_t chunk; } Ctx;
static void worker(void *arg, size_t ci) {
    Job *j = arg;
    uint32_t per = (j->nrel + CHUNKS - 1) / CHUNKS;
    uint32_t a = (uint32_t)ci * per, b = PAP_MIN(a + per, j->nrel);
    for (uint32_t f = a; f < b; f++) scan_file(j, f, &j->lists[ci]);
}
static void *search_main(void *arg) {
    Job *j = arg;
    double t0 = now_ms();
    dispatch_apply_f(CHUNKS, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), j, worker);
    if (atomic_load(&TOKEN) == j->token) {
        int total = 0;
        for (int c = 0; c < CHUNKS; c++) total += j->lists[c].n;
        SearchHit *all = xmalloc(sizeof(SearchHit) * (size_t)(total ? total : 1));
        int k = 0;
        for (int c = 0; c < CHUNKS; c++) {
            memcpy(all + k, j->lists[c].v, sizeof(SearchHit) * (size_t)j->lists[c].n);
            k += j->lists[c].n;
        }
        Job *old = DONE;
        free(HITS);
        HITS = all;
        NHITS = k;
        ELAPSED = now_ms() - t0;
        DONE = j;
        if (old) {
            for (uint32_t i = 0; i < old->nrel; i++) free(old->rel[i]);
            free(old->rel);
            free(old->root);
            free(old);
        }
        atomic_store(&BUSY, 0);
        app_post_wakeup();
    }
    for (int c = 0; c < CHUNKS; c++) free(j->lists[c].v);
    if (j->regex) regfree(&j->re);
    if (DONE != j) {
        for (uint32_t i = 0; i < j->nrel; i++) free(j->rel[i]);
        free(j->rel);
        free(j->root);
        free(j);
    }
    return NULL;
}
void search_start(Project *p, const char *query) {
    if (!p || !proj_ready(p) || !query || !*query) return;
    Job *j = xcalloc(1, sizeof(Job));
    size_t ql = strlen(query);
    if (ql >= 3 && query[0] == '/' && query[ql - 1] == '/') {
        snprintf(j->query, sizeof(j->query), "%.*s", (int)(ql - 2), query + 1);
        if (regcomp(&j->re, j->query, REG_EXTENDED)) { free(j); return; }
        j->regex = 1;
    } else {
        snprintf(j->query, sizeof(j->query), "%s", query);
    }
    snprintf(LASTQ, sizeof(LASTQ), "%s", query);
    j->root = xstrdup(p->root);
    j->nrel = p->nfiles;
    j->rel = xmalloc(sizeof(char *) * (size_t)(j->nrel ? j->nrel : 1));
    for (uint32_t i = 0; i < j->nrel; i++) j->rel[i] = xstrdup(proj_rel(p, p->files[i]));
    j->token = atomic_fetch_add(&TOKEN, 1) + 1;
    atomic_init(&j->total, 0);
    atomic_init(&j->scanned, 0);
    atomic_store(&BUSY, 1);
    pthread_t th;
    pthread_create(&th, NULL, search_main, j);
    pthread_detach(th);
}
int search_busy(void) { return atomic_load(&BUSY); }
int search_results(const SearchHit **out) { *out = HITS; return NHITS; }
const char *search_query(void) { return LASTQ; }
const char *search_path(uint32_t file) {
    static char path[PATH_MAX];
    if (!DONE || file >= DONE->nrel) return "";
    snprintf(path, sizeof(path), "%s/%s", DONE->root, DONE->rel[file]);
    return path;
}
int search_stats(int *files, double *ms) {
    *files = DONE ? atomic_load(&DONE->scanned) : 0;
    *ms = ELAPSED;
    return NHITS;
}
int search_regex_find(const char *text, size_t n, const char *pattern, size_t from, size_t *ms, size_t *me) {
    (void)n;
    regex_t re;
    if (regcomp(&re, pattern, REG_EXTENDED | REG_NEWLINE)) return 0;
    regmatch_t m;
    int ok = from <= n && regexec(&re, text + from, 1, &m, from ? REG_NOTBOL : 0) == 0;
    if (ok) { *ms = from + (size_t)m.rm_so; *me = from + (size_t)m.rm_eo; }
    regfree(&re);
    return ok;
}
