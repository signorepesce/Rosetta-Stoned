#include "gitdiff.h"
#include "rpc.h"
#include <dispatch/dispatch.h>
#include <limits.h>
extern void app_post_wakeup(void);
typedef struct { char *path; GitMark *m; int n; } Entry;
static Entry *E;
static int NE, CAPE;
typedef struct { char *path; GitMark *m; int n; } Result;
static void publish(void *arg) {
    Result *r = arg;
    Entry *e = NULL;
    for (int i = 0; i < NE; i++) if (!strcmp(E[i].path, r->path)) e = &E[i];
    if (!e) {
        PAP_GROW(E, CAPE, NE + 1);
        e = &E[NE++];
        e->path = xstrdup(r->path);
        e->m = NULL;
        e->n = 0;
    }
    free(e->m);
    e->m = r->m;
    e->n = r->n;
    free(r->path);
    free(r);
    app_post_wakeup();
}
static void shell_quote(char *out, size_t cap, const char *s) {
    size_t k = 0;
    if (k + 1 < cap) out[k++] = '\'';
    for (; *s && k + 5 < cap; s++) {
        if (*s == '\'') { memcpy(out + k, "'\\''", 4); k += 4; }
        else out[k++] = *s;
    }
    if (k + 1 < cap) out[k++] = '\'';
    out[k] = 0;
}
static void run_diff(void *arg) {
    char *path = arg;
    char dir[PATH_MAX], qd[PATH_MAX * 2], qf[PATH_MAX * 2], cmd[PATH_MAX * 14];
    snprintf(dir, sizeof(dir), "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    shell_quote(qd, sizeof(qd), dir);
    shell_quote(qf, sizeof(qf), path);
    char git[PATH_MAX], qg[PATH_MAX * 2];
    int has = tool_resolve("git", git, sizeof(git));
    shell_quote(qg, sizeof(qg), git);
    snprintf(cmd, sizeof(cmd), "cd %s 2>/dev/null && %s rev-parse --is-inside-work-tree >/dev/null 2>&1 && ! %s check-ignore -q -- %s && { %s ls-files --error-unmatch -- %s >/dev/null 2>&1 && %s diff --no-color --no-ext-diff --unified=0 HEAD -- %s 2>/dev/null || printf '@@ -0,0 +1,%%d @@\n' \"$(grep -c '' %s)\"; }", qd, qg, qg, qf, qg, qf, qg, qf, qf);
    FILE *f = has ? popen(cmd, "r") : NULL;
    Result *r = xcalloc(1, sizeof(Result));
    r->path = path;
    int cap = 0;
    if (f) {
        char line[4096];
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "@@ -", 4)) continue;
            char *p = line + 4;
            long b = 1, c = 0, dd = 1;
            strtol(p, &p, 10);
            if (*p == ',') b = strtol(p + 1, &p, 10);
            p = strchr(p, '+');
            if (!p) continue;
            c = strtol(p + 1, &p, 10);
            if (*p == ',') dd = strtol(p + 1, &p, 10);
            if (dd == 0) {
                if (r->n + 1 > cap) { cap = cap ? cap * 2 : 64; r->m = xrealloc(r->m, (size_t)cap * sizeof(GitMark)); }
                r->m[r->n++] = (GitMark){ (int)PAP_MAX(c - 1, 0), 'd' };
                continue;
            }
            for (long k = 0; k < dd && r->n < 200000; k++) {
                if (r->n + 1 > cap) { cap = cap ? cap * 2 : 64; r->m = xrealloc(r->m, (size_t)cap * sizeof(GitMark)); }
                r->m[r->n++] = (GitMark){ (int)(c - 1 + k), b == 0 ? 'a' : 'm' };
            }
        }
        pclose(f);
    }
    dispatch_async_f(dispatch_get_main_queue(), r, publish);
}
void git_refresh(const char *path) {
    if (!path) return;
    static dispatch_queue_t q;
    if (!q) q = dispatch_queue_create("rosetta.git", DISPATCH_QUEUE_SERIAL);
    dispatch_async_f(q, xstrdup(path), run_diff);
}
int git_marks(const char *path, const GitMark **out) {
    if (!path) return 0;
    for (int i = 0; i < NE; i++) if (!strcmp(E[i].path, path)) { *out = E[i].m; return E[i].n; }
    return 0;
}
