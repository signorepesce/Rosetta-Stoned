#include "prof.h"
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <ctype.h>
static void prof_parse_sample(const char *s);
static void prof_parse_vmmap(const char *vm, const char *hp);
extern void app_post_wakeup(void);
typedef struct { int kind, pid, secs; char *out, *out2; } PJob;
static Prof PF;
static pthread_mutex_t MU = PTHREAD_MUTEX_INITIALIZER;
static PJob *READY[PJ_COUNT];
const Prof *prof_get(void) { return &PF; }
static char *run(const char *cmd) {
    size_t n = 0, cap = 65536;
    char *o = xmalloc(cap);
    FILE *f = popen(cmd, "r");
    if (f) {
        size_t r;
        while ((r = fread(o + n, 1, cap - n - 1, f)) > 0) {
            n += r;
            if (n + 1 >= cap && cap < (64u << 20)) { cap *= 2; o = xrealloc(o, cap); }
            else if (n + 1 >= cap) break;
        }
        pclose(f);
    }
    o[n] = 0;
    return o;
}
static char *run_retry(const char *cmd) {
    char *o = run(cmd);
    for (int t = 0; t < 6 && strstr(o, "has not started"); t++) {
        free(o);
        usleep(400000);
        o = run(cmd);
    }
    return o;
}
typedef struct BgJ { char *cmd, *out; void (*cb)(void *, char *); void *ctx; struct BgJ *next; } BgJ;
static BgJ *BG_DONE;
static void bg_job(void *a) {
    BgJ *j = a;
    j->out = run(j->cmd);
    pthread_mutex_lock(&MU);
    j->next = BG_DONE;
    BG_DONE = j;
    pthread_mutex_unlock(&MU);
    app_post_wakeup();
}
void prof_bg(const char *cmd, void (*cb)(void *ctx, char *out), void *ctx) {
    BgJ *j = xcalloc(1, sizeof(BgJ));
    j->cmd = xstrdup(cmd);
    j->cb = cb;
    j->ctx = ctx;
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), j, bg_job);
}
static void job(void *a) {
    PJob *j = a;
    char cmd[256];
    if (j->kind == PJ_SAMPLE) snprintf(cmd, sizeof(cmd), "/usr/bin/sample %d %d -mayDie 2>&1", j->pid, j->secs);
    else if (j->kind == PJ_LEAKS) snprintf(cmd, sizeof(cmd), "/usr/bin/leaks %d 2>&1", j->pid);
    else snprintf(cmd, sizeof(cmd), "/usr/bin/vmmap --summary %d 2>&1", j->pid);
    j->out = j->kind == PJ_SAMPLE ? run(cmd) : run_retry(cmd);
    if (j->kind == PJ_VMMAP) {
        snprintf(cmd, sizeof(cmd), "/usr/bin/heap %d 2>&1", j->pid);
        j->out2 = run_retry(cmd);
    }
    pthread_mutex_lock(&MU);
    READY[j->kind] = j;
    pthread_mutex_unlock(&MU);
    app_post_wakeup();
}
int prof_start(int kind, int pid, int secs) {
    if (kind < 0 || kind >= PJ_COUNT || PF.busy[kind] || pid <= 1) return 0;
    PJob *j = xcalloc(1, sizeof(PJob));
    j->kind = kind;
    j->pid = pid;
    j->secs = PAP_CLAMP(secs, 1, 60);
    PF.busy[kind] = 1;
    PF.started[kind] = now_ms();
    PF.secs = j->secs;
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), j, job);
    return 1;
}
void prof_pump(void) {
    pthread_mutex_lock(&MU);
    BgJ *bj = BG_DONE;
    BG_DONE = NULL;
    pthread_mutex_unlock(&MU);
    while (bj) {
        BgJ *nx = bj->next;
        bj->cb(bj->ctx, bj->out);
        free(bj->out);
        free(bj->cmd);
        free(bj);
        bj = nx;
    }
    for (int k = 0; k < PJ_COUNT; k++) {
        pthread_mutex_lock(&MU);
        PJob *j = READY[k];
        READY[k] = NULL;
        pthread_mutex_unlock(&MU);
        if (!j) continue;
        PF.busy[k] = 0;
        if (k == PJ_SAMPLE) prof_parse_sample(j->out);
        else if (k == PJ_LEAKS) prof_parse_leaks(j->out);
        else prof_parse_vmmap(j->out, j->out2 ? j->out2 : "");
        PF.when[k] = now_ms();
        free(j->out);
        free(j->out2);
        free(j);
        PF.gen++;
    }
}
static void first_line(char *dst, size_t cap, const char *s, const char *def) {
    while (*s == '\n' || *s == ' ') s++;
    snprintf(dst, cap, "%.*s", (int)PAP_MIN(strcspn(s, "\n"), cap - 1), *s ? s : def);
}
static void split_file(const char *t, char *file, size_t cap, int *line) {
    file[0] = 0;
    *line = 0;
    const char *c = strrchr(t, ':');
    if (!c || !isdigit((unsigned char)c[1])) return;
    const char *b = c;
    while (b > t && b[-1] != ' ') b--;
    snprintf(file, cap, "%.*s", (int)PAP_MIN((size_t)(c - b), cap - 1), b);
    *line = atoi(c + 1);
}
static void prof_parse_sample(const char *s) {
    free(PF.tree);
    free(PF.hot);
    PF.tree = NULL;
    PF.hot = NULL;
    PF.ntree = PF.nhot = PF.total = 0;
    PF.err[PJ_SAMPLE][0] = 0;
    const char *cg = s ? strstr(s, "Call graph:") : NULL;
    if (!cg) { first_line(PF.err[PJ_SAMPLE], sizeof(PF.err[0]), s ? s : "", "sample produced no data"); return; }
    char *buf = xstrdup(cg);
    int cap = 0;
    char *line = strchr(buf, '\n');
    line = line ? line + 1 : NULL;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (!*line || !strncmp(line, "Total number", 12)) break;
        size_t q = strspn(line, " +!:|");
        if (isdigit((unsigned char)line[q])) {
            PNode nd;
            memset(&nd, 0, sizeof(nd));
            nd.depth = PAP_MAX(0, ((int)q - 4) / 2);
            char *e;
            nd.count = (int)strtol(line + q, &e, 10);
            while (*e == ' ') e++;
            char *in = strstr(e, "  (in ");
            if (in) {
                snprintf(nd.func, sizeof(nd.func), "%.*s", (int)PAP_MIN((size_t)(in - e), sizeof(nd.func) - 1), e);
                char *me = strchr(in + 6, ')');
                if (me) snprintf(nd.module, sizeof(nd.module), "%.*s", (int)PAP_MIN((size_t)(me - in - 6), sizeof(nd.module) - 1), in + 6);
                char *br = strstr(in, "]  ");
                if (br) split_file(br + 3, nd.file, sizeof(nd.file), &nd.line);
            } else snprintf(nd.func, sizeof(nd.func), "%s", e);
            if (PF.ntree + 1 > cap) { cap = cap ? cap * 2 : 256; PF.tree = xrealloc(PF.tree, (size_t)cap * sizeof(PNode)); }
            PF.tree[PF.ntree++] = nd;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
    int stack[256], sp = 0;
    for (int i = 0; i < PF.ntree; i++) {
        PNode *n = &PF.tree[i];
        n->self = n->count;
        while (sp && PF.tree[stack[sp - 1]].depth >= n->depth) sp--;
        if (sp) PF.tree[stack[sp - 1]].self -= n->count;
        else PF.total += n->count;
        if (sp < 256) stack[sp++] = i;
    }
    for (int i = 0; i < PF.ntree; i++) PF.tree[i].open = PF.total > 0 && PF.tree[i].count * 20 >= PF.total;
    const char *hs = strstr(cg, "Sort by top of stack");
    if (!hs) return;
    buf = xstrdup(hs);
    cap = 0;
    line = strchr(buf, '\n');
    line = line ? line + 1 : NULL;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *t = line;
        while (*t == ' ') t++;
        if (!*t) break;
        char *in = strstr(t, "  (in ");
        size_t l = strlen(t);
        while (l && t[l - 1] == ' ') l--;
        size_t ds = l;
        while (ds && isdigit((unsigned char)t[ds - 1])) ds--;
        if (in && ds < l) {
            PHot h;
            memset(&h, 0, sizeof(h));
            h.count = atoi(t + ds);
            snprintf(h.func, sizeof(h.func), "%.*s", (int)PAP_MIN((size_t)(in - t), sizeof(h.func) - 1), t);
            char *me = strchr(in + 6, ')');
            if (me) snprintf(h.module, sizeof(h.module), "%.*s", (int)PAP_MIN((size_t)(me - in - 6), sizeof(h.module) - 1), in + 6);
            if (PF.nhot + 1 > cap) { cap = cap ? cap * 2 : 64; PF.hot = xrealloc(PF.hot, (size_t)cap * sizeof(PHot)); }
            PF.hot[PF.nhot++] = h;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
}
void prof_toggle(int node) {
    if (node >= 0 && node < PF.ntree) PF.tree[node].open = !PF.tree[node].open;
}
static PLeak *leak_for(const char *desc, int *cap) {
    for (int i = 0; i < PF.nleaks; i++) if (!strcmp(PF.leaks[i].desc, desc)) return &PF.leaks[i];
    if (PF.nleaks + 1 > *cap) { *cap = *cap ? *cap * 2 : 16; PF.leaks = xrealloc(PF.leaks, (size_t)*cap * sizeof(PLeak)); }
    PLeak *l = &PF.leaks[PF.nleaks++];
    memset(l, 0, sizeof(*l));
    snprintf(l->desc, sizeof(l->desc), "%s", desc);
    l->frames = PF.nlframes;
    return l;
}
void prof_parse_leaks(const char *s) {
    free(PF.leaks);
    free(PF.lframes);
    PF.leaks = NULL;
    PF.lframes = NULL;
    PF.nleaks = PF.nlframes = PF.leak_count = PF.leak_stacks = 0;
    PF.leak_bytes = 0;
    PF.leak_done = 1;
    PF.err[PJ_LEAKS][0] = 0;
    const char *ps = s ? strstr(s, " leaks for ") : NULL;
    if (!ps) ps = s ? strstr(s, " leak for ") : NULL;
    if (!ps) { first_line(PF.err[PJ_LEAKS], sizeof(PF.err[0]), s ? s : "", "leaks produced no report"); return; }
    const char *ls = ps;
    while (ls > s && ls[-1] != ' ') ls--;
    PF.leak_count = atoi(ls);
    PF.leak_bytes = strtoull(strstr(ps, " for ") + 5, NULL, 10);
    char *buf = xstrdup(ps);
    int lcap = 0, fcap = 0, instack = 0;
    PLeak *cur = NULL;
    int f0 = 0;
    for (char *line = buf; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *t = line;
        while (*t == ' ') t++;
        char *rl = strstr(t, "ROOT LEAK: ");
        if (!strncmp(t, "STACK OF ", 9) && rl) {
            char d[200];
            const char *a = rl + 11;
            if (*a == '<') a++;
            snprintf(d, sizeof(d), "%.*s", (int)strcspn(a, ">'"), a);
            cur = leak_for(d, &lcap);
            cur->instances = atoi(t + 9);
            cur->frames = PF.nlframes;
            f0 = PF.nlframes;
            instack = 1;
            PF.leak_stacks = 1;
        } else if (instack && !strncmp(t, "====", 4)) {
            if (cur) {
                for (int a = f0, b = PF.nlframes - 1; a < b; a++, b--) { PNode x = PF.lframes[a]; PF.lframes[a] = PF.lframes[b]; PF.lframes[b] = x; }
                cur->nframes = PF.nlframes - f0;
            }
            instack = 0;
            cur = NULL;
        } else if (instack && isdigit((unsigned char)*t)) {
            PNode nd;
            memset(&nd, 0, sizeof(nd));
            char *p = t;
            while (isdigit((unsigned char)*p)) p++;
            while (*p == ' ') p++;
            size_t ml = strcspn(p, " ");
            snprintf(nd.module, sizeof(nd.module), "%.*s", (int)PAP_MIN(ml, sizeof(nd.module) - 1), p);
            p += ml;
            while (*p == ' ') p++;
            if (!strncmp(p, "0x", 2)) { p += strcspn(p, " "); while (*p == ' ') p++; }
            char *plus = strstr(p, " + ");
            snprintf(nd.func, sizeof(nd.func), "%.*s", (int)PAP_MIN(plus ? (size_t)(plus - p) : strlen(p), sizeof(nd.func) - 1), p);
            char *two = plus ? strstr(plus + 3, "  ") : NULL;
            if (two) split_file(two + 2, nd.file, sizeof(nd.file), &nd.line);
            if (PF.nlframes + 1 > fcap) { fcap = fcap ? fcap * 2 : 64; PF.lframes = xrealloc(PF.lframes, (size_t)fcap * sizeof(PNode)); }
            PF.lframes[PF.nlframes++] = nd;
        } else if (rl && strstr(t, "bytes)")) {
            const char *a = rl + 11;
            char d[200];
            if (*a == '<') { a++; snprintf(d, sizeof(d), "%.*s", (int)strcspn(a, ">"), a); char *sp = strstr(d, " 0x"); if (sp) *sp = 0; }
            else snprintf(d, sizeof(d), "allocation of unknown origin");
            const char *br = strchr(t, '(');
            PLeak *l = leak_for(d, &lcap);
            l->bytes += br ? strtoull(br + 1, NULL, 10) : 0;
            if (!PF.leak_stacks) l->instances++;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
}
static double size_of(const char *t) {
    char *e;
    double v = strtod(t, &e);
    return *e == 'K' ? v * 1024 : *e == 'M' ? v * 1048576 : *e == 'G' ? v * 1073741824.0 : v;
}
static int cat_of(const char *n) {
    if (!strncmp(n, "MALLOC", 6)) return 0;
    if (!strncmp(n, "Stack", 5) || !strncmp(n, "STACK", 5)) return 1;
    if (!strcmp(n, "__TEXT")) return 2;
    if (!strncmp(n, "__DATA", 6) || !strncmp(n, "__AUTH", 6) || !strcmp(n, "__OBJC_RW") || !strncmp(n, "__TPRO", 6)) return !strcmp(n, "__AUTH_CONST") || !strcmp(n, "__DATA_CONST") ? 4 : 3;
    if (!strncmp(n, "__", 2) || strstr(n, "shlib")) return 4;
    return 5;
}
static void prof_parse_vmmap(const char *vm, const char *hp) {
    free(PF.prev);
    PF.prev = PF.reg;
    PF.nprev = PF.nreg;
    PF.prev_nodes = PF.heap_nodes;
    PF.prev_bytes = PF.heap_bytes;
    PF.reg = NULL;
    PF.nreg = 0;
    free(PF.heap);
    PF.heap = NULL;
    PF.nheap = 0;
    PF.heap_nodes = 0;
    PF.heap_bytes = PF.zone_alloc = PF.zone_frag = 0;
    PF.err[PJ_VMMAP][0] = 0;
    const char *rt = vm ? strstr(vm, "\nREGION TYPE") : NULL;
    if (!rt) { first_line(PF.err[PJ_VMMAP], sizeof(PF.err[0]), vm ? vm : "", "vmmap produced no data"); return; }
    char *buf = xstrdup(rt + 1);
    char *sep = strstr(buf, "\n===");
    int g2 = 32, cap = 0;
    if (sep) {
        const char *q = sep + 1;
        while (*q == '=') q++;
        while (*q == ' ') q++;
        g2 = (int)(q - (sep + 1));
    }
    char *line = sep ? strchr(sep + 1, '\n') : NULL;
    line = line ? line + 1 : NULL;
    while (line && *line && strncmp(line, "===", 3)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if ((int)strlen(line) > g2) {
            PRegion r;
            memset(&r, 0, sizeof(r));
            int k = g2;
            while (k > 0 && line[k - 1] == ' ') k--;
            snprintf(r.type, sizeof(r.type), "%.*s", PAP_MIN(k, 63), line);
            char *p = line + g2;
            double v[8] = { 0 };
            for (int i = 0; i < 8 && *p; i++) {
                while (*p == ' ') p++;
                v[i] = size_of(p);
                p += strcspn(p, " ");
            }
            r.virt = v[0];
            r.resident = v[1];
            r.dirty = v[2];
            r.count = (int)v[7];
            r.cat = cat_of(r.type);
            if (PF.nreg + 1 > cap) { cap = cap ? cap * 2 : 32; PF.reg = xrealloc(PF.reg, (size_t)cap * sizeof(PRegion)); }
            PF.reg[PF.nreg++] = r;
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
    const char *mz = vm ? strstr(vm, "\nMALLOC ZONE") : NULL;
    const char *tot = mz ? strstr(mz, "\nTOTAL") : NULL;
    if (tot) {
        const char *p = tot + 6;
        double v[9] = { 0 };
        for (int i = 0; i < 9 && *p && *p != '\n'; i++) {
            while (*p == ' ') p++;
            v[i] = size_of(p);
            p += strcspn(p, " \n");
        }
        PF.zone_alloc = v[5];
        PF.zone_frag = v[7];
    }
    const char *az = hp ? strstr(hp, "All zones: ") : NULL;
    const char *az2 = az ? strstr(az + 10, "All zones: ") : NULL;
    if (az2) az = az2;
    if (az) {
        PF.heap_nodes = atoi(az + 11);
        const char *b = strchr(az, '(');
        PF.heap_bytes = b ? strtod(b + 1, NULL) : 0;
    }
    const char *ct = hp ? strstr(hp, "   COUNT      BYTES") : NULL;
    const char *ce = ct ? strstr(ct, "\n") : NULL;
    ce = ce ? strstr(ce + 1, "\n") : NULL;
    if (!ce) return;
    cap = 0;
    for (const char *src = ce + 1; *src && PF.nheap < 40;) {
        size_t ll = strcspn(src, "\n");
        char l2[512];
        snprintf(l2, sizeof(l2), "%.*s", (int)PAP_MIN(ll, sizeof(l2) - 1), src);
        src += ll + (src[ll] == '\n');
        char *t = l2;
        while (*t == ' ') t++;
        if (!isdigit((unsigned char)*t)) break;
        PHeapRow h;
        memset(&h, 0, sizeof(h));
        char *e;
        h.count = (int)strtol(t, &e, 10);
        h.bytes = strtod(e, &e);
        strtod(e, &e);
        while (*e == ' ') e++;
        char *gap = strstr(e, "  ");
        snprintf(h.name, sizeof(h.name), "%.*s", (int)PAP_MIN(gap ? (size_t)(gap - e) : strlen(e), sizeof(h.name) - 1), e);
        size_t L = strlen(t);
        while (L && t[L - 1] == ' ') L--;
        size_t bs = L;
        while (bs && t[bs - 1] != ' ') bs--;
        snprintf(h.binary, sizeof(h.binary), "%.*s", (int)PAP_MIN(L - bs, sizeof(h.binary) - 1), t + bs);
        if (PF.nheap + 1 > cap) { cap = cap ? cap * 2 : 16; PF.heap = xrealloc(PF.heap, (size_t)cap * sizeof(PHeapRow)); }
        PF.heap[PF.nheap++] = h;
    }
}
