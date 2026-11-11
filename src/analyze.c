#include "analyze.h"
#include "rpc.h"
#include "json.h"
#include "rules.h"
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdatomic.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
extern void app_post_wakeup(void);
typedef struct { char *s; size_t n, cap; } B;
typedef struct {
    char **files, **outc, **outt, **outr;
    int n, has_tidy, rules;
    char root[PATH_MAX], clang[PATH_MAX], tidy[PATH_MAX], dbdir[PATH_MAX];
    JArena ar;
    JVal *db;
    char *dbtext;
} Job;
static atomic_int RUN, DONE, TOTAL;
static pthread_mutex_t MU = PTHREAD_MUTEX_INITIALIZER;
static AnResult *READY;
static void bput(B *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 1024;
        while (c < b->n + n + 1) c *= 2;
        b->s = xrealloc(b->s, c);
        b->cap = c;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
static void bcat(B *b, const char *s) { bput(b, s, strlen(s)); }
static void bq(B *b, const char *s) {
    bput(b, "'", 1);
    for (; *s; s++) {
        if (*s == '\'') bput(b, "'\\''", 4);
        else bput(b, s, 1);
    }
    bput(b, "' ", 2);
}
static char *run(const char *cmd) {
    B o = { 0 };
    FILE *f = popen(cmd, "r");
    if (f) {
        char buf[8192];
        size_t r;
        while ((r = fread(buf, 1, sizeof(buf), f)) > 0 && o.n < (8u << 20)) bput(&o, buf, r);
        pclose(f);
    }
    if (!o.s) bput(&o, "", 0);
    return o.s;
}
static int is_skip(const char *a, const char *file) {
    static const char *const one[] = { "-c", "-MD", "-MMD", "-MP", "-fcolor-diagnostics", "-fdiagnostics-color" };
    for (size_t i = 0; i < PAP_COUNTOF(one); i++) if (!strcmp(a, one[i])) return 1;
    const char *bn = strrchr(file, '/');
    return !strcmp(a, file) || (bn && !strcmp(a, bn + 1));
}
static int takes_arg(const char *a) { return !strcmp(a, "-o") || !strcmp(a, "-MF") || !strcmp(a, "-MT") || !strcmp(a, "-MQ"); }
static int db_flags(Job *j, const char *file, B *flags, char *cwd, size_t cap) {
    for (size_t i = 0; i < jlen(j->db); i++) {
        JVal *e = jat(j->db, i);
        const char *dir = jstr(e, "directory", j->root), *f = jstr(e, "file", "");
        char abs[PATH_MAX * 2];
        if (f[0] == '/') snprintf(abs, sizeof(abs), "%s", f);
        else snprintf(abs, sizeof(abs), "%s/%s", dir, f);
        char ra[PATH_MAX];
        if (realpath(abs, ra) && strcmp(ra, file)) continue;
        if (!realpath(abs, ra) && strcmp(abs, file)) continue;
        snprintf(cwd, cap, "%s", dir);
        JVal *args = jget(e, "arguments");
        char *tok[512];
        int nt = 0;
        char *cmdcopy = NULL;
        if (jlen(args)) {
            for (size_t k = 0; k < jlen(args) && nt < 512; k++) { JVal *a = jat(args, k); if (a && a->t == J_STR) tok[nt++] = a->str; }
        } else {
            cmdcopy = xstrdup(jstr(e, "command", ""));
            for (char *p = cmdcopy; *p && nt < 512;) {
                while (*p == ' ') p++;
                if (!*p) break;
                char q = *p == '"' || *p == '\'' ? *p++ : 0;
                tok[nt++] = p;
                while (*p && (q ? *p != q : *p != ' ')) p++;
                if (*p) *p++ = 0;
            }
        }
        for (int k = 1; k < nt; k++) {
            if (takes_arg(tok[k])) { k++; continue; }
            if (is_skip(tok[k], file)) continue;
            bq(flags, tok[k]);
        }
        free(cmdcopy);
        return 1;
    }
    return 0;
}
static void default_flags(Job *j, const char *file, B *flags, char *cwd, size_t cap) {
    const char *dot = strrchr(file, '.');
    int cpp = dot && (!strcmp(dot, ".cpp") || !strcmp(dot, ".cc") || !strcmp(dot, ".cxx") || !strcmp(dot, ".hpp") || !strcmp(dot, ".mm"));
    bcat(flags, cpp ? "-std=c++20 " : "-std=gnu17 ");
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", file);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    snprintf(cwd, cap, "%s", dir);
    static const char *const inc[] = { "", "/include", "/src", "/inc" };
    char p[PATH_MAX * 2];
    snprintf(p, sizeof(p), "-I%s", dir);
    bq(flags, p);
    for (size_t i = 0; i < PAP_COUNTOF(inc); i++) {
        snprintf(p, sizeof(p), "%s%s", j->root, inc[i]);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        char q[PATH_MAX * 2 + 4];
        snprintf(q, sizeof(q), "-I%s", p);
        bq(flags, q);
    }
}
static void rule_line(B *o, const char *path, int line, int col, const RuleHit *h) {
    char t[1600];
    snprintf(t, sizeof(t), "R\t%s\t%d\t%d\t%d\t%d\t%s\t%s\n", path, line, col, h->sev, h->set, h->code, h->msg);
    bcat(o, t);
}
static void rule_pass(Job *j, size_t i, const char *f, const char *cwd, const char *flags) {
    B cmd = { 0 }, o = { 0 };
    bcat(&cmd, "cd ");
    bq(&cmd, cwd);
    bcat(&cmd, "&& ");
    bq(&cmd, j->clang);
    bcat(&cmd, "-fsyntax-only -fno-color-diagnostics -fdiagnostics-show-option ");
    bcat(&cmd, rules_cflags());
    bcat(&cmd, " ");
    bcat(&cmd, flags);
    bq(&cmd, f);
    bcat(&cmd, "2>&1");
    char *out = run(cmd.s);
    for (char *l = out; l && *l;) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        char *w = strstr(l, ": warning: "), *ob = strrchr(l, '[');
        if (w && ob && ob[1] == '-' && ob[2] == 'W') {
            char opt[96], path[PATH_MAX], msg[600];
            snprintf(opt, sizeof(opt), "%.*s", (int)strcspn(ob + 1, ",]"), ob + 1);
            snprintf(msg, sizeof(msg), "%.*s", (int)(ob - w - 11 > 0 ? ob - w - 12 : 0), w + 11);
            int ln = 0, cl = 0;
            const char *c1 = NULL;
            for (const char *q = l; q < w; q++) if (*q == ':' && q[1] >= '0' && q[1] <= '9') { c1 = q; break; }
            if (c1) {
                snprintf(path, sizeof(path), "%.*s", (int)(c1 - l), l);
                sscanf(c1 + 1, "%d:%d", &ln, &cl);
                RuleHit h;
                if (ln > 0 && rules_map(opt, msg, j->rules, &h)) {
                    char full[PATH_MAX * 2];
                    if (path[0] == '/') snprintf(full, sizeof(full), "%s", path);
                    else snprintf(full, sizeof(full), "%s/%s", cwd, path);
                    snprintf(h.msg, sizeof(h.msg), "%.236s", msg);
                    rule_line(&o, full, ln, cl, &h);
                }
            }
        }
        l = nl ? nl + 1 : NULL;
    }
    free(out);
    FILE *fp = fopen(f, "rb");
    if (fp) {
        B src = { 0 };
        char buf[65536];
        for (int g = 0; g < 64; g++) {
            size_t r = fread(buf, 1, sizeof(buf), fp);
            if (r) bput(&src, buf, r);
            if (r < sizeof(buf)) break;
        }
        fclose(fp);
        if (src.s) {
            RuleHit *h = xcalloc(2000, sizeof(RuleHit));
            int nh = rules_scan(src.s, src.n, j->rules, h, 2000);
            for (int k = 0; k < nh; k++) rule_line(&o, f, h[k].line, h[k].col + 1, &h[k]);
            free(h);
            free(src.s);
        }
    }
    j->outr[i] = o.s;
    free(cmd.s);
}
static void one(void *ctx, size_t i) {
    Job *j = ctx;
    const char *f = j->files[i];
    B flags = { 0 }, cmd = { 0 };
    char cwd[PATH_MAX];
    if (!j->db || !db_flags(j, f, &flags, cwd, sizeof(cwd))) default_flags(j, f, &flags, cwd, sizeof(cwd));
    if (!flags.s) bcat(&flags, "");
    bcat(&cmd, "cd ");
    bq(&cmd, cwd);
    bcat(&cmd, "&& ");
    bq(&cmd, j->clang);
    bcat(&cmd, "--analyze -Xanalyzer -analyzer-output=text -fno-color-diagnostics -o /dev/null ");
    if (j->rules) { bcat(&cmd, "-Xanalyzer -analyzer-checker="); bcat(&cmd, rules_checkers()); bcat(&cmd, " "); }
    bcat(&cmd, flags.s);
    bq(&cmd, f);
    bcat(&cmd, "2>&1");
    j->outc[i] = run(cmd.s);
    if (j->rules) rule_pass(j, i, f, cwd, flags.s);
    if (j->has_tidy) {
        cmd.n = 0;
        bcat(&cmd, "cd ");
        bq(&cmd, cwd);
        bcat(&cmd, "&& ");
        bq(&cmd, j->tidy);
        bcat(&cmd, "-quiet ");
        if (j->rules & RU_CERT) bcat(&cmd, "-checks=cert-* ");
        if (j->db && j->dbdir[0]) { bcat(&cmd, "-p "); bq(&cmd, j->dbdir); bq(&cmd, f); }
        else { bq(&cmd, f); bcat(&cmd, "-- "); bcat(&cmd, flags.s); }
        bcat(&cmd, "2>&1");
        j->outt[i] = run(cmd.s);
    }
    free(flags.s);
    free(cmd.s);
    atomic_fetch_add(&DONE, 1);
    app_post_wakeup();
}
static void load_db(Job *j) {
    static const char *const where[] = { "", "/build", "/out", "/cmake-build-debug" };
    for (size_t i = 0; i < PAP_COUNTOF(where); i++) {
        char p[PATH_MAX * 2];
        snprintf(p, sizeof(p), "%s%s/compile_commands.json", j->root, where[i]);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        B t = { 0 };
        char buf[65536];
        for (int guard = 0; guard < 1024; guard++) {
            size_t r = fread(buf, 1, sizeof(buf), f);
            if (r) bput(&t, buf, r);
            if (r < sizeof(buf) || t.n >= (64u << 20)) break;
        }
        fclose(f);
        if (!t.s) continue;
        j->dbtext = t.s;
        j->db = json_parse(&j->ar, t.s, t.n);
        snprintf(j->dbdir, sizeof(j->dbdir), "%s%s", j->root, where[i]);
        if (j->db) return;
    }
}
static void job(void *ctx) {
    Job *j = ctx;
    int ok = tool_resolve("clang", j->clang, sizeof(j->clang));
    j->has_tidy = tool_resolve("clang-tidy", j->tidy, sizeof(j->tidy));
    if (j->root[0]) load_db(j);
    if (ok) dispatch_apply_f((size_t)j->n, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), j, one);
    AnResult *r = xcalloc(1, sizeof(AnResult));
    B c = { 0 }, t = { 0 }, rr = { 0 };
    if (!ok) bcat(&c, "Rosetta Stoned: clang was not found — install Apple's Command Line Tools with: xcode-select --install\n");
    for (int i = 0; i < j->n; i++) {
        if (j->outc[i]) bcat(&c, j->outc[i]);
        if (j->outt[i]) bcat(&t, j->outt[i]);
        if (j->outr[i]) bcat(&rr, j->outr[i]);
        free(j->outc[i]);
        free(j->outt[i]);
        free(j->outr[i]);
    }
    r->clang = c.s ? c.s : xstrdup("");
    r->tidy = t.s ? t.s : xstrdup("");
    r->rules = rr.s ? rr.s : xstrdup("");
    r->rules_set = j->rules;
    r->have_tidy = j->has_tidy;
    r->dir = xstrdup(j->root);
    r->files = j->files;
    r->nfiles = j->n;
    free(j->outc);
    free(j->outt);
    free(j->outr);
    json_arena_free(&j->ar);
    free(j->dbtext);
    free(j);
    pthread_mutex_lock(&MU);
    an_free(READY);
    READY = r;
    pthread_mutex_unlock(&MU);
    atomic_store(&RUN, 0);
    app_post_wakeup();
}
int an_start(char *const *files, int n, const char *root, int rules) {
    if (n <= 0 || atomic_exchange(&RUN, 1)) return 0;
    Job *j = xcalloc(1, sizeof(Job));
    j->n = n;
    j->files = xcalloc((size_t)n, sizeof(char *));
    j->outc = xcalloc((size_t)n, sizeof(char *));
    j->outt = xcalloc((size_t)n, sizeof(char *));
    j->outr = xcalloc((size_t)n, sizeof(char *));
    j->rules = rules;
    for (int i = 0; i < n; i++) j->files[i] = xstrdup(files[i]);
    snprintf(j->root, sizeof(j->root), "%s", root ? root : "");
    atomic_store(&DONE, 0);
    atomic_store(&TOTAL, n);
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), j, job);
    return 1;
}
int an_progress(int *done, int *total) {
    *done = atomic_load(&DONE);
    *total = atomic_load(&TOTAL);
    return atomic_load(&RUN);
}
AnResult *an_take(void) {
    pthread_mutex_lock(&MU);
    AnResult *r = READY;
    READY = NULL;
    pthread_mutex_unlock(&MU);
    return r;
}
void an_free(AnResult *r) {
    if (!r) return;
    for (int i = 0; i < r->nfiles; i++) free(r->files[i]);
    free(r->files);
    free(r->clang);
    free(r->tidy);
    free(r->rules);
    free(r->dir);
    free(r);
}
