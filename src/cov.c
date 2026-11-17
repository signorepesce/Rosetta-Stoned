#include "appint.h"
typedef struct { char name[96]; int line, b0, b2, dyn0, dyn2, nc, worst, next, cyc; int calls[48]; } SFn;
static struct { char path[PATH_MAX]; uint64_t gen; int32_t *cnt; int n; } COV;
static char COV_RAW[PATH_MAX], COV_BIN[PATH_MAX], COV_SRC[PATH_MAX];
int cov_line(Doc *d, int64_t line) {
    if (!d || !d->path || !COV.cnt || d->gen != COV.gen || strcmp(d->path, COV.path) || line < 0 || line >= COV.n) return -1;
    return COV.cnt[line];
}
static void stem_of(const char *path, char *out, size_t cap) {
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    snprintf(out, cap, "%.*s", (int)strcspn(b, "."), b);
}
static int su_parse(const char *t, SFn *f, int max, int lvl, int nf) {
    for (const char *l = t; l && *l;) {
        const char *e = strchr(l, '\n');
        size_t ln = e ? (size_t)(e - l) : strlen(l);
        char row[600];
        snprintf(row, sizeof(row), "%.*s", (int)PAP_MIN(ln, sizeof(row) - 1), l);
        l = e ? e + 1 : NULL;
        char *tab = strchr(row, '\t');
        if (!tab) continue;
        *tab = 0;
        long bytes = strtol(tab + 1, NULL, 10);
        int dyn = strstr(tab + 1, "dynamic") != NULL;
        char *fn = strrchr(row, ':');
        if (!fn) continue;
        *fn++ = 0;
        char *lp = strrchr(row, ':');
        int line = lp ? atoi(lp + 1) - 1 : 0;
        if (lp) {
            *lp = 0;
            char *lp2 = strrchr(row, ':');
            if (lp2 && lp2[1] && strspn(lp2 + 1, "0123456789") == strlen(lp2 + 1)) line = atoi(lp2 + 1) - 1;
        }
        int k = -1;
        for (int i = 0; i < nf; i++) if (!strcmp(f[i].name, fn)) k = i;
        if (k < 0 && nf < max) { k = nf++; memset(&f[k], 0, sizeof(f[k])); snprintf(f[k].name, sizeof(f[k].name), "%s", fn); f[k].line = line; f[k].b0 = f[k].b2 = -1; }
        if (k < 0) continue;
        if (lvl) { f[k].b2 = (int)bytes; f[k].dyn2 = dyn; }
        else { f[k].b0 = (int)bytes; f[k].dyn0 = dyn; }
    }
    return nf;
}
static void call_graph(Doc *d, SFn *f, int nf) {
    char *t = doc_text(d, 0, d->len);
    size_t n = (size_t)d->len;
    for (int i = 0; i < nf; i++) {
        if ((uint64_t)f[i].line > d->lf) continue;
        size_t p = (size_t)doc_line_start(d, (uint64_t)f[i].line);
        while (p < n && t[p] != '{' && t[p] != ';') p++;
        if (p >= n || t[p] != '{') continue;
        int depth = 0;
        for (size_t q = p; q < n; q++) {
            char ch = t[q];
            if (ch == '"' || ch == '\'') { q++; while (q < n && t[q] != ch && t[q] != '\n') q += t[q] == '\\' ? 2 : 1; continue; }
            if (ch == '/' && q + 1 < n && t[q + 1] == '/') { while (q < n && t[q] != '\n') q++; continue; }
            if (ch == '/' && q + 1 < n && t[q + 1] == '*') { q += 2; while (q + 1 < n && !(t[q] == '*' && t[q + 1] == '/')) q++; q++; continue; }
            if (ch == '{') depth++;
            if (ch == '}' && --depth == 0) break;
            if (!is_idc((unsigned char)ch) || (q && is_idc((unsigned char)t[q - 1]))) continue;
            size_t e = q;
            while (e < n && is_idc((unsigned char)t[e])) e++;
            size_t z = e;
            while (z < n && (t[z] == ' ' || t[z] == '\t')) z++;
            if (z < n && t[z] == '(')
                for (int j = 0; j < nf && f[i].nc < (int)PAP_COUNTOF(f[i].calls); j++)
                    if (strlen(f[j].name) == e - q && !memcmp(f[j].name, t + q, e - q)) {
                        int dup = 0;
                        for (int c = 0; c < f[i].nc; c++) dup |= f[i].calls[c] == j;
                        if (!dup) f[i].calls[f[i].nc++] = j;
                    }
            q = e - 1;
        }
    }
    free(t);
    for (int i = 0; i < nf; i++) { f[i].worst = PAP_MAX(f[i].b0, 0); f[i].next = -1; }
    int changed = 1;
    for (int it = 0; it <= nf && changed; it++) {
        changed = 0;
        for (int i = 0; i < nf; i++)
            for (int c = 0; c < f[i].nc; c++) {
                int j = f[i].calls[c], w = PAP_MAX(f[i].b0, 0) + f[j].worst;
                if (w > f[i].worst && w < (1 << 28)) { f[i].worst = w; f[i].next = j; changed = 1; if (it == nf) f[i].cyc = 1; }
            }
    }
    for (int i = 0; i < nf; i++)
        for (int c = 0; c < f[i].nc; c++) {
            int j = f[i].calls[c], hops = 0;
            for (int k = j; k >= 0 && hops <= nf; hops++) {
                if (k == i) { f[i].cyc = 1; break; }
                int nx = -1;
                for (int q = 0; q < f[k].nc && nx < 0; q++) nx = f[k].calls[q] == i ? i : -1;
                k = nx >= 0 ? nx : f[k].next;
            }
        }
}
static void on_stack(void *ctx, char *out) {
    Doc *d = ctx;
    if (!doc_alive(d) || !out) return;
    char *mid = strstr(out, "\n@@O2@@\n");
    if (mid) *mid = 0;
    static SFn f[512];
    int nf = su_parse(out, f, 512, 0, 0);
    if (mid) nf = su_parse(mid + 8, f, 512, 1, nf);
    if (!nf) {
        char first[240];
        snprintf(first, sizeof(first), "%.*s", (int)strcspn(out, "\n"), out);
        msg("Stack usage: the file did not compile%s%s", first[0] ? " — " : "", first);
        plat_redraw();
        return;
    }
    call_graph(d, f, nf);
    Str s = { 0 };
    char line[700];
    snprintf(line, sizeof(line), "STACK USAGE · %s\n%d functions, measured by clang -fstack-usage with the flags of the run configuration\n\n", d->name, nf);
    str_cat(&s, line);
    snprintf(line, sizeof(line), "    %-28s %6s %10s %10s   %s\n", "FUNCTION", "LINE", "-O0 BYTES", "-O2 BYTES", "DEEPEST CHAIN FROM HERE (-O0)");
    str_cat(&s, "FUNCTIONS\n");
    str_cat(&s, line);
    int order[512];
    for (int i = 0; i < nf; i++) order[i] = i;
    for (int a = 1; a < nf; a++) { int t2 = order[a], b = a; while (b > 0 && f[order[b - 1]].worst < f[t2].worst) { order[b] = order[b - 1]; b--; } order[b] = t2; }
    int links[512], nl = 0;
    for (int k = 0; k < nf; k++) {
        const SFn *x = &f[order[k]];
        char b0[24], b2[24], chain[300];
        snprintf(b0, sizeof(b0), x->b0 < 0 ? "—" : "%d%s", x->b0, x->dyn0 ? "+dyn" : "");
        snprintf(b2, sizeof(b2), x->b2 < 0 ? "inlined" : "%d%s", x->b2, x->dyn2 ? "+dyn" : "");
        size_t cl = 0;
        chain[0] = 0;
        int hops = 0;
        for (int j = order[k]; j >= 0 && hops < 12 && cl < sizeof(chain) - 100; j = f[j].next, hops++)
            cl += (size_t)snprintf(chain + cl, sizeof(chain) - cl, "%s%s", hops ? " → " : "", f[j].name);
        if (x->cyc) snprintf(line, sizeof(line), "    %-28s %6d %10s %10s   unbounded — recursion (NASA rule 1, MISRA 17.2)\n", x->name, x->line + 1, b0, b2);
        else snprintf(line, sizeof(line), "    %-28s %6d %10s %10s   %d bytes%s%s\n", x->name, x->line + 1, b0, b2, x->worst, x->nc ? ": " : "", x->nc ? chain : "");
        links[nl++] = x->line;
        str_cat(&s, line);
    }
    int mi = -1;
    for (int i = 0; i < nf; i++) if (!strcmp(f[i].name, "main")) mi = i;
    if (mi >= 0) {
        str_cat(&s, "\nDEEPEST PATH FROM main (-O0)\n    ");
        int hops = 0;
        for (int j = mi; j >= 0 && hops < 64; j = f[j].next, hops++) {
            snprintf(line, sizeof(line), "%s%s (%d)", hops ? " → " : "", f[j].name, PAP_MAX(f[j].b0, 0));
            str_cat(&s, line);
            if (f[j].cyc) { str_cat(&s, " → … recursion"); break; }
        }
        snprintf(line, sizeof(line), "\n    = %s%d bytes of stack, plus what the C library functions it calls use\n", f[mi].cyc ? "at least " : "", f[mi].worst);
        str_cat(&s, line);
    }
    str_cat(&s, "\nNOTES\n"
                "    Click a function to go to it.\n"
                "    Calls into the C library (printf, malloc…) and through function pointers are not counted.\n"
                "    +dyn means a variable-length array or alloca: the real size depends on values at run time.\n"
                "    “inlined” at -O2 means the optimiser merged the function into its callers.\n"
                "    The main thread gets 8 MB of stack on macOS, other threads 512 KB.\n");
    char title[300];
    snprintf(title, sizeof(title), "Stack · %s", d->name);
    Doc *pg = page_show(title, s.s, s.n);
    free(s.s);
    if (mi >= 0) msg(f[mi].cyc ? "Stack: main has recursion — its depth has no bound" : "Stack: main needs %d bytes at -O0 through its own functions", f[mi].worst);
    else msg("Stack: %d functions measured", nf);
    if (pg)
        for (int k = 0; k < nl; k++) {
            char act[PATH_MAX + 32];
            snprintf(act, sizeof(act), "go:%d:%s", links[k], d->path);
            page_link(pg, 5 + k, act);
        }
    plat_redraw();
}
void stack_usage(Doc *d) {
    if (!d || !d->path || !asm_lang_ok(d)) { msg(d && !d->path ? "Save the file first (⌘S)" : "Stack usage works on C and C++ files"); return; }
    char cc[PATH_MAX];
    if (!tool_resolve("clang", cc, sizeof(cc))) { msg("Stack usage needs clang (xcode-select --install)"); return; }
    if (doc_modified(d)) save_doc(d);
    char stem[256], o0[PATH_MAX + 300], o2[PATH_MAX + 300];
    stem_of(d->path, stem, sizeof(stem));
    snprintf(o0, sizeof(o0), "%s/%s-su0.o", build_dir(d->path), stem);
    snprintf(o2, sizeof(o2), "%s/%s-su2.o", build_dir(d->path), stem);
    RunCfg *r = rc_cur();
    Str c = { 0 };
    build_mkdir(d->path);
    for (int lvl = 0; lvl < 2; lvl++) {
        const char *o = lvl ? o2 : o0;
        char su[PATH_MAX + 300];
        snprintf(su, sizeof(su), "%.*s.su", (int)(strlen(o) - 2), o);
        if (lvl) str_cat(&c, "; printf '\\n@@O2@@\\n'; ");
        str_cat(&c, "rm -f ");
        str_q(&c, su);
        str_cat(&c, "; ");
        str_q(&c, cc);
        if (r && r->std[0]) { str_cat(&c, " -std="); str_cat(&c, r->std); }
        str_cat(&c, lvl ? " -O2" : " -O0");
        str_cat(&c, " -fstack-usage -c ");
        if (r && r->f[RC_FLAGS][0]) { str_cat(&c, r->f[RC_FLAGS]); str_cat(&c, " "); }
        str_q(&c, d->path);
        str_cat(&c, " -o ");
        str_q(&c, o);
        str_cat(&c, lvl ? " >/dev/null 2>&1; cat " : " -fno-caret-diagnostics 2>&1 | grep -v warning: | head -3; cat ");
        str_q(&c, su);
        str_cat(&c, " 2>/dev/null");
    }
    prof_bg(c.s, on_stack, d);
    free(c.s);
    msg("Measuring the stack of every function in %s…", d->name);
}
static void on_cov(void *ctx, char *out) {
    (void)ctx;
    int di = find_doc(COV_SRC);
    if (di < 0 || !out) return;
    Doc *d = G.docs[di];
    free(COV.cnt);
    COV.cnt = xcalloc((size_t)d->lf + 2, sizeof(int32_t));
    COV.n = (int)d->lf + 1;
    for (int i = 0; i < COV.n; i++) COV.cnt[i] = -1;
    int run = 0, code = 0, rows = 0;
    for (const char *l = out; l && *l;) {
        const char *e = strchr(l, '\n');
        const char *bar = memchr(l, '|', e ? (size_t)(e - l) : strlen(l));
        if (bar) {
            int ln = atoi(l);
            const char *cp = bar + 1;
            while (*cp == ' ') cp++;
            const char *bar2 = strchr(cp, '|');
            if (ln > 0 && ln <= COV.n && bar2 && (!e || bar2 < e)) {
                rows++;
                if (cp < bar2 && isdigit((unsigned char)*cp)) {
                    double v = strtod(cp, NULL);
                    const char *u = cp;
                    while (u < bar2 && (isdigit((unsigned char)*u) || *u == '.')) u++;
                    if (*u == 'k') v *= 1e3;
                    else if (*u == 'M') v *= 1e6;
                    else if (*u == 'G') v *= 1e9;
                    COV.cnt[ln - 1] = (int32_t)PAP_MIN(v, 2e9);
                    code++;
                    run += COV.cnt[ln - 1] > 0;
                }
            }
        }
        l = e ? e + 1 : NULL;
    }
    snprintf(COV.path, sizeof(COV.path), "%s", d->path);
    COV.gen = d->gen;
    if (!rows) { char first[240]; snprintf(first, sizeof(first), "%.*s", (int)strcspn(out, "\n"), out); msg("Coverage: no data%s%s", first[0] ? " — " : "", first); }
    else msg("Coverage: %d of %d lines ran (%d%%) — lines with a red bar and a pink background never ran", run, code, code ? run * 100 / code : 0);
    plat_redraw();
}
void coverage_after_run(void) {
    if (!G.cov_run) return;
    G.cov_run = 0;
    char pd[PATH_MAX], lc[PATH_MAX], prof[PATH_MAX + 16];
    if (!tool_resolve("llvm-profdata", pd, sizeof(pd)) || !tool_resolve("llvm-cov", lc, sizeof(lc))) { msg("Coverage needs llvm-profdata and llvm-cov (Command Line Tools)"); return; }
    snprintf(prof, sizeof(prof), "%s.profdata", COV_RAW);
    Str c = { 0 };
    str_q(&c, pd);
    str_cat(&c, " merge -sparse ");
    str_q(&c, COV_RAW);
    str_cat(&c, " -o ");
    str_q(&c, prof);
    str_cat(&c, " 2>&1 && ");
    str_q(&c, lc);
    str_cat(&c, " show ");
    str_q(&c, COV_BIN);
    str_cat(&c, " -instr-profile=");
    str_q(&c, prof);
    str_cat(&c, " -use-color=false ");
    str_q(&c, COV_SRC);
    str_cat(&c, " 2>&1");
    prof_bg(c.s, on_cov, NULL);
    free(c.s);
}
void coverage_wrap(Str *cmd) {
    if (!G.cov_run || !cmd->s) return;
    char *last = NULL;
    for (char *p = strstr(cmd->s, " && "); p; p = strstr(p + 4, " && ")) last = p;
    size_t pre = last ? (size_t)(last - cmd->s) + 4 : 0;
    Str o = { 0 };
    str_catn(&o, cmd->s, pre);
    str_cat(&o, "LLVM_PROFILE_FILE=");
    str_q(&o, COV_RAW);
    str_cat(&o, " ");
    str_cat(&o, cmd->s + pre);
    free(cmd->s);
    *cmd = o;
}
void coverage_run(Doc *d) {
    if (!d || !d->path || !asm_lang_ok(d)) { msg(d && !d->path ? "Save the file first (⌘S)" : "Coverage works on C and C++ files"); return; }
    if (run_state() != RS_IDLE) { msg("Stop the program first (⌘.), then Run with Coverage"); return; }
    RunCfg *r = rc_cur();
    if (r && (r->f[RC_BUILD][0] || r->f[RC_RUN][0])) { msg("Run with Coverage uses the built-in build — clear Build and Run in Edit Configurations…"); return; }
    char stem[256];
    stem_of(d->path, stem, sizeof(stem));
    snprintf(COV_RAW, sizeof(COV_RAW), "%s/%s.profraw", build_dir(d->path), stem);
    snprintf(COV_BIN, sizeof(COV_BIN), "%s/%s", build_dir(d->path), stem);
    snprintf(COV_SRC, sizeof(COV_SRC), "%s", d->path);
    unlink(COV_RAW);
    free(COV.cnt);
    COV.cnt = NULL;
    G.cov_run = 1;
    app_menu(M_RUN);
    if (run_state() == RS_IDLE) G.cov_run = 0;
}
