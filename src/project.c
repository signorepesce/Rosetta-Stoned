#include "project.h"
#include <dirent.h>
#include <sys/stat.h>
#include <limits.h>
#include <ctype.h>
#include <strings.h>
#include <dispatch/dispatch.h>
extern void app_post_wakeup(void);
static const char *IGNORE[] = { ".git", ".hg", ".svn", ".DS_Store", "__pycache__", ".Trash", NULL };
static int ignored(const char *name, size_t len) {
    for (const char **p = IGNORE; *p; p++)
        if (!strcmp(name, *p)) return 1;
    if (len > 2 && !strcmp(name + len - 2, ".o")) return 1;
    if (len > 4 && !strcmp(name + len - 4, ".pyc")) return 1;
    return 0;
}
typedef struct { char *name; uint16_t len; uint8_t is_dir; } DirItem;
static int item_cmp(const void *a, const void *b) {
    const DirItem *x = a, *y = b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->name, y->name);
}
static uint32_t pool_add(Project *p, const char *s, size_t n) {
    if (p->pool_len + n + 1 > p->pool_cap) {
        uint64_t nc = p->pool_cap ? p->pool_cap * 2 : (1u << 20);
        while (nc < p->pool_len + n + 1) nc *= 2;
        p->pool = xrealloc(p->pool, nc);
        p->pool_cap = nc;
    }
    uint32_t off = (uint32_t)p->pool_len;
    memcpy(p->pool + off, s, n);
    p->pool[off + n] = 0;
    p->pool_len += n + 1;
    return off;
}
static DirItem *read_dir(const char *abs, size_t *count) {
    *count = 0;
    DIR *dir = opendir(abs);
    if (!dir) return NULL;
    DirItem *items = NULL;
    size_t ni = 0, ci = 0;
    struct dirent *de;
    while ((de = readdir(dir))) {
        const char *nm = de->d_name;
        if (nm[0] == '.' && (nm[1] == 0 || (nm[1] == '.' && nm[2] == 0))) continue;
        size_t len = strlen(nm);
        if (ignored(nm, len)) continue;
        int is_dir = de->d_type == DT_DIR;
        if (de->d_type == DT_UNKNOWN) {
            struct stat st;
            char tmp[PATH_MAX];
            snprintf(tmp, sizeof(tmp), "%s/%s", abs, nm);
            if (lstat(tmp, &st) == 0) is_dir = S_ISDIR(st.st_mode);
        }
        PAP_GROW(items, ci, ni + 1);
        items[ni].name = xmalloc(len + 1);
        memcpy(items[ni].name, nm, len + 1);
        items[ni].len = (uint16_t)PAP_MIN(len, 65535);
        items[ni].is_dir = (uint8_t)is_dir;
        ni++;
    }
    closedir(dir);
    if (ni > 1) qsort(items, ni, sizeof(DirItem), item_cmp);
    *count = ni;
    return items;
}
typedef struct { DirItem *items; size_t ni, k, alen; uint32_t dir; int depth; } ScanFrame;
static void scan_tree(Project *p, char *abs, size_t rootlen) {
    ScanFrame *st = NULL;
    size_t sp = 0, cap = 0, n0;
    PAP_GROW(st, cap, 1);
    DirItem *top = read_dir(abs, &n0);
    st[sp++] = (ScanFrame){ top, n0, 0, rootlen, PROJ_NONE, 0 };
    while (sp) {
        ScanFrame *f = &st[sp - 1];
        if (f->k == f->ni) {
            free(f->items);
            if (f->dir != PROJ_NONE) p->e[f->dir].next = p->n;
            sp--;
            if (sp) abs[st[sp - 1].alen] = 0;
            continue;
        }
        DirItem *it = &f->items[f->k++];
        size_t alen = f->alen, nalen = alen + 1 + it->len;
        if (nalen + 2 >= PATH_MAX) { free(it->name); continue; }
        abs[alen] = '/';
        memcpy(abs + alen + 1, it->name, it->len + 1);
        size_t rlen = nalen - rootlen - 1;
        PAP_GROW(p->e, p->cap, p->n + 1);
        uint32_t idx = p->n++;
        PEntry *e = &p->e[idx];
        e->parent = f->dir;
        e->path_off = pool_add(p, abs + rootlen + 1, rlen);
        e->name_off = e->path_off + (uint32_t)(rlen - it->len);
        e->name_len = it->len;
        e->depth = (uint16_t)f->depth;
        e->is_dir = it->is_dir;
        e->expanded = 0;
        e->next = idx + 1;
        int depth = f->depth, is_dir = it->is_dir;
        free(it->name);
        atomic_store_explicit(&p->progress, p->n, memory_order_relaxed);
        if (is_dir) {
            p->ndirs++;
            if (depth < 200) {
                size_t nk;
                DirItem *kids = read_dir(abs, &nk);
                PAP_GROW(st, cap, sp + 1);
                st[sp++] = (ScanFrame){ kids, nk, 0, nalen, idx, depth + 1 };
                continue;
            }
        } else {
            p->nfiles++;
        }
        abs[alen] = 0;
    }
    free(st);
}
static void *scan_main(void *arg) {
    Project *p = arg;
    double t0 = now_ms();
    char *abs = xmalloc(PATH_MAX + 8);
    size_t rl = strlen(p->root);
    memcpy(abs, p->root, rl + 1);
    if (rl > 1 && abs[rl - 1] == '/') abs[--rl] = 0;
    scan_tree(p, abs, rl);
    free(abs);
    p->files = xmalloc((p->nfiles ? p->nfiles : 1) * sizeof(uint32_t));
    uint32_t k = 0;
    for (uint32_t i = 0; i < p->n; i++)
        if (!p->e[i].is_dir) p->files[k++] = i;
    p->scan_ms = now_ms() - t0;
    proj_rebuild_rows(p);
    atomic_store(&p->done, 1);
    app_post_wakeup();
    return NULL;
}
Project *proj_open(const char *root) {
    char real[PATH_MAX];
    if (!realpath(root, real)) return NULL;
    struct stat st;
    if (stat(real, &st) != 0 || !S_ISDIR(st.st_mode)) return NULL;
    Project *p = xcalloc(1, sizeof(Project));
    p->root = xstrdup(real);
    const char *b = strrchr(real, '/');
    p->name = xstrdup(b && b[1] ? b + 1 : real);
    atomic_init(&p->done, 0);
    atomic_init(&p->progress, 0);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 16u << 20);
    if (pthread_create(&p->th, &at, scan_main, p) == 0) p->has_thread = 1;
    else scan_main(p);
    pthread_attr_destroy(&at);
    return p;
}
void proj_wait(Project *p) {
    if (p->has_thread) { pthread_join(p->th, NULL); p->has_thread = 0; }
}
void proj_free(Project *p) {
    if (!p) return;
    proj_wait(p);
    free(p->root); free(p->name); free(p->e); free(p->pool); free(p->files); free(p->rows);
    free(p);
}
void proj_rebuild_rows(Project *p) {
    p->nrows = 0;
    uint32_t i = 0;
    while (i < p->n) {
        PAP_GROW(p->rows, p->caprows, p->nrows + 1);
        p->rows[p->nrows++] = i;
        PEntry *e = &p->e[i];
        i = (e->is_dir && !e->expanded) ? e->next : i + 1;
    }
}
void proj_toggle(Project *p, uint32_t idx) {
    if (idx >= p->n || !p->e[idx].is_dir) return;
    p->e[idx].expanded = !p->e[idx].expanded;
    proj_rebuild_rows(p);
}
void proj_reveal(Project *p, uint32_t idx) {
    if (idx >= p->n) return;
    uint32_t q = p->e[idx].parent;
    int changed = 0;
    while (q != PROJ_NONE) {
        if (!p->e[q].expanded) { p->e[q].expanded = 1; changed = 1; }
        q = p->e[q].parent;
    }
    if (changed) proj_rebuild_rows(p);
}
int64_t proj_find_rel(Project *p, const char *rel) {
    if (!proj_ready(p)) return -1;
    for (uint32_t i = 0; i < p->n; i++)
        if (!strcmp(p->pool + p->e[i].path_off, rel)) return i;
    return -1;
}
int64_t proj_find_basename(Project *p, const char *name) {
    if (!proj_ready(p)) return -1;
    for (uint32_t k = 0; k < p->nfiles; k++) {
        uint32_t i = p->files[k];
        if (!strcmp(p->pool + p->e[i].name_off, name)) return i;
    }
    return -1;
}
static inline int is_sep(char c) { return c == '/' || c == '_' || c == '-' || c == '.' || c == ' '; }
static int match_score(const char *s, int n, const char *q, int qn) {
    int score = 0, qi = 0, last = -2, first = -1;
    for (int i = 0; i < n && qi < qn; i++) {
        char c = s[i];
        char lc = (char)tolower((unsigned char)c);
        if (lc != q[qi]) continue;
        int bonus = 1;
        if (i == 0 || is_sep(s[i - 1])) bonus += 8;
        else if (isupper((unsigned char)c) && islower((unsigned char)s[i - 1])) bonus += 6;
        if (last == i - 1) bonus += 10;
        else if (last >= 0) score -= PAP_MIN(i - last, 12);
        if (first < 0) first = i;
        score += bonus;
        last = i;
        qi++;
    }
    if (qi < qn) return -1;
    return score - first / 2;
}
typedef struct { uint32_t idx; int score; } Hit;
typedef struct {
    Project *p;
    const char *q;
    int qn, k;
    uint32_t chunk;
    Hit *hits;
    int *nhits;
} FuzzJob;
static void hit_insert(Hit *h, int *n, int k, Hit v) {
    if (*n == k && h[k - 1].score >= v.score) return;
    int i = *n < k ? (*n)++ : k - 1;
    while (i > 0 && h[i - 1].score < v.score) { h[i] = h[i - 1]; i--; }
    h[i] = v;
}
static void fuzz_chunk(void *ctx, size_t ci) {
    FuzzJob *j = ctx;
    Project *p = j->p;
    uint32_t a = (uint32_t)ci * j->chunk, b = PAP_MIN(a + j->chunk, p->nfiles);
    Hit *h = j->hits + ci * (size_t)j->k;
    int nh = 0;
    for (uint32_t f = a; f < b; f++) {
        uint32_t i = p->files[f];
        PEntry *e = &p->e[i];
        const char *name = p->pool + e->name_off;
        int sc = match_score(name, e->name_len, j->q, j->qn);
        if (sc >= 0) {
            sc += 1000;
            if (e->name_len == j->qn) sc += 200;
            else if (!strncasecmp(name, j->q, (size_t)j->qn)) sc += 100;
        } else {
            const char *path = p->pool + e->path_off;
            int plen = (int)(e->name_off - e->path_off) + e->name_len;
            sc = match_score(path, plen, j->q, j->qn);
            if (sc < 0) continue;
        }
        sc -= e->depth * 2 + e->name_len / 8;
        hit_insert(h, &nh, j->k, (Hit){ i, sc });
    }
    j->nhits[ci] = nh;
}
static int hit_cmp(const void *a, const void *b) {
    const Hit *x = a, *y = b;
    return y->score - x->score;
}
int proj_fuzzy(Project *p, const char *query, uint32_t *out, int max) {
    if (!proj_ready(p) || max <= 0) return 0;
    char q[256];
    int qn = 0;
    for (const char *s = query; *s && qn < 255; s++)
        if (*s != ' ') q[qn++] = (char)tolower((unsigned char)*s);
    q[qn] = 0;
    if (qn == 0) {
        int n = (int)PAP_MIN((uint32_t)max, p->nfiles);
        for (int i = 0; i < n; i++) out[i] = p->files[i];
        return n;
    }
    uint32_t nchunks = p->nfiles > 20000 ? 16 : 1;
    FuzzJob j = { p, q, qn, max, (p->nfiles + nchunks - 1) / nchunks, NULL, NULL };
    if (j.chunk == 0) return 0;
    j.hits = xmalloc(sizeof(Hit) * (size_t)max * nchunks);
    j.nhits = xcalloc(nchunks, sizeof(int));
    if (nchunks > 1) dispatch_apply_f(nchunks, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), &j, fuzz_chunk);
    else fuzz_chunk(&j, 0);
    Hit *all = xmalloc(sizeof(Hit) * (size_t)max * nchunks);
    int na = 0;
    for (uint32_t c = 0; c < nchunks; c++)
        for (int k = 0; k < j.nhits[c]; k++) all[na++] = j.hits[c * (size_t)max + k];
    qsort(all, (size_t)na, sizeof(Hit), hit_cmp);
    int n = PAP_MIN(na, max);
    for (int i = 0; i < n; i++) out[i] = all[i].idx;
    free(all);
    free(j.hits);
    free(j.nhits);
    return n;
}
