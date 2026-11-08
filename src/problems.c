#include "appint.h"
static void prob_push(Problem **a, int *n, int *cap, const Problem *p) {
    if (*n + 1 > *cap) { *cap = *cap ? *cap * 2 : 32; *a = xrealloc(*a, (size_t)*cap * sizeof(Problem)); }
    (*a)[(*n)++] = *p;
}
void prob_code(Problem *p) {
    size_t l = strlen(p->msg);
    if (l < 4 || p->msg[l - 1] != ']') return;
    char *o = strrchr(p->msg, '[');
    if (!o || o == p->msg || o[-1] != ' ') return;
    snprintf(p->code, sizeof(p->code), "%.*s", (int)(p->msg + l - 1 - o - 1), o + 1);
    o[-1] = 0;
}
void prob_init(Problem *p) {
    memset(p, 0, sizeof(*p));
    p->doc = p->diag = -1;
    p->line = -1;
}
static void prob_abs(Problem *p, const char *cwd) {
    if (!p->path[0] || p->path[0] == '/' || !cwd || !cwd[0]) return;
    char full[2048];
    snprintf(full, sizeof(full), "%s/%s", cwd, p->path);
    snprintf(p->path, sizeof(p->path), "%s", full);
}
void prob_parse(const char *s, int src, const char *cwd, Problem **arr, int *n, int *cap) {
    int top = -1, san = 0, skip = 0, kids = 0;
    char *buf = xstrdup(s ? s : "");
    for (char *line = buf; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        size_t ll = strlen(line);
        if (ll && line[ll - 1] == '\r') line[ll - 1] = 0;
        const char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        Problem p;
        const char *e = NULL;
        if (parse_compile(line, &p)) {
            if (!p.src) p.src = src;
            prob_abs(&p, cwd);
            if (p.severity == 3 && top >= 0 && !san) { p.depth = 1; p.src = (*arr)[top].src; if (kids < 200) { prob_push(arr, n, cap, &p); kids++; } }
            else { prob_push(arr, n, cap, &p); top = *n - 1; kids = 0; san = 0; skip = 0; }
        } else if ((e = strstr(line, "ERROR: AddressSanitizer: ")) || (e = strstr(line, "WARNING: ThreadSanitizer: ")) ||
                   (e = strstr(line, "ERROR: ThreadSanitizer: ")) || (e = strstr(line, "ERROR: LeakSanitizer: "))) {
            skip = 0;
            kids = 0;
            if (strstr(e, "LeakSanitizer")) { san = 2; top = -1; }
            else {
                prob_init(&p);
                p.severity = 1;
                p.src = PS_SAN;
                const char *m = strchr(e, ' ') + 1;
                snprintf(p.msg, sizeof(p.msg), "%s", m);
                char *cut = strstr(p.msg, " on address ");
                if (!cut) cut = strstr(p.msg, " (pid=");
                if (cut) *cut = 0;
                prob_push(arr, n, cap, &p);
                top = *n - 1;
                san = 1;
            }
        } else if (san) {
            if (!strncmp(t, "SUMMARY: ", 9)) { san = 0; skip = 0; }
            else if (strstr(t, "Shadow bytes around") || strstr(t, "Shadow byte legend")) skip = 1;
            else if (skip) {}
            else if (san == 2 && (!strncmp(t, "Direct leak of", 14) || !strncmp(t, "Indirect leak of", 16))) {
                prob_init(&p);
                p.severity = t[0] == 'D' ? 1 : 2;
                p.src = PS_SAN;
                snprintf(p.msg, sizeof(p.msg), "%s", t);
                char *cut = strstr(p.msg, " allocated from:");
                if (cut) *cut = 0;
                prob_push(arr, n, cap, &p);
                top = *n - 1;
                kids = 0;
            } else if (frame_parse(line, &p)) {
                if (top >= 0 && kids < 64) {
                    prob_push(arr, n, cap, &p);
                    kids++;
                    Problem *tp = &(*arr)[top];
                    if (tp->line < 0 && !p.sys) { snprintf(tp->path, sizeof(tp->path), "%s", p.path); tp->line = p.line; tp->col = p.col; }
                }
            } else if (*t && *t != '=' && top >= 0 && kids < 64) {
                Problem *tp = &(*arr)[top];
                if ((!strncmp(t, "READ of size", 12) || !strncmp(t, "WRITE of size", 13)) && !strstr(tp->msg, " — ")) {
                    size_t ml = strlen(tp->msg);
                    snprintf(tp->msg + ml, sizeof(tp->msg) - ml, " — %.*s", (int)strcspn(t, "a"), t);
                    size_t k = strlen(tp->msg);
                    while (k && tp->msg[k - 1] == ' ') tp->msg[--k] = 0;
                }
                prob_init(&p);
                p.depth = 1;
                p.severity = 4;
                p.src = PS_SAN;
                snprintf(p.msg, sizeof(p.msg), "%s", t);
                prob_push(arr, n, cap, &p);
                kids++;
            }
        } else if (top >= 0 && (*arr)[top].src == PS_SAN && frame_parse(line, &p)) {
            if (kids < 64) { prob_push(arr, n, cap, &p); kids++; }
        } else if ((e = strstr(line, "File \"")) != NULL) {
            const char *q = strchr(e + 6, '"');
            const char *lp = q ? strstr(q, ", line ") : NULL;
            if (q && lp && e[6] != '<') {
                prob_init(&p);
                snprintf(p.path, sizeof(p.path), "%.*s", (int)(q - e - 6), e + 6);
                p.line = atoi(lp + 7) - 1;
                p.severity = 1;
                p.src = PS_RUN;
                snprintf(p.msg, sizeof(p.msg), "traceback");
                prob_abs(&p, cwd);
                if (p.line >= 0) { prob_push(arr, n, cap, &p); top = *n - 1; kids = 0; }
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
}
void prob_fixits(void) {
    PROB_GEN++;
    char *fx = xmalloc(32768);
    run_fixits(fx, 32768);
    for (char *l = fx; l && *l;) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        char *q = l + 8, *qe = strstr(q, "\":{"), *tq = qe ? strstr(qe, "}:\"") : NULL;
        int l1, c1, l2, c2;
        if (qe && tq && sscanf(qe + 3, "%d:%d-%d:%d", &l1, &c1, &l2, &c2) == 4) {
            char path[1024], text[96];
            if (q[0] == '/') snprintf(path, sizeof(path), "%.*s", (int)(qe - q), q);
            else snprintf(path, sizeof(path), "%s/%.*s", G.run_cwd, (int)(qe - q), q);
            size_t k = 0;
            for (const char *t = tq + 3; *t && *t != '"' && k + 1 < sizeof(text); t++) {
                if (*t == '\\' && t[1]) { t++; text[k++] = *t == 'n' ? '\n' : *t == 't' ? '\t' : *t; }
                else text[k++] = *t;
            }
            text[k] = 0;
            for (int i = 0; i < G.ncprob; i++) {
                Problem *p = &G.cprob[i];
                if (p->depth || p->fx || p->line != l1 - 1 || strcmp(p->path, path)) continue;
                int di = find_doc(path);
                p->fx = 1;
                p->fxl = l1 - 1;
                p->fxc = c1 - 1;
                p->fxel = l2 - 1;
                p->fxec = c2 - 1;
                p->fxline[0] = 0;
                if (di >= 0 && (uint64_t)p->fxl <= G.docs[di]->lf) {
                    Doc *fd = G.docs[di];
                    uint64_t ls = doc_line_start(fd, (uint64_t)p->fxl), le = doc_line_end(fd, (uint64_t)p->fxl);
                    size_t ln = (size_t)PAP_MIN(le - ls, (uint64_t)sizeof(p->fxline) - 1);
                    doc_read(fd, ls, ln, p->fxline);
                    p->fxline[ln] = 0;
                }
                snprintf(p->fxt, sizeof(p->fxt), "%s", text);
                break;
            }
        }
        l = nl ? nl + 1 : NULL;
    }
    free(fx);
}
static int prob_cmp(const void *a, const void *b) {
    const Problem *x = &PTMP[*(const int *)a], *y = &PTMP[*(const int *)b];
    int c = strcmp(x->path, y->path);
    if (c) return c;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    if (x->col != y->col) return x->col < y->col ? -1 : 1;
    return x->severity - y->severity;
}
void prob_collect(void) {
    uint64_t sig = PROB_GEN * 1000003u + lsp_gen() * 7919u + (uint64_t)G.ndocs * 131u + ((uint64_t)G.ncprob << 20) + ((uint64_t)G.naprob << 40);
    for (int i = 0; i < G.ndocs; i++) sig = sig * 31u + (uint64_t)(uintptr_t)G.docs[i] + (uint64_t)(uintptr_t)G.docs[i]->path;
    sig |= 1;
    if (sig == PROB_SIG) return;
    PROB_SIG = sig;
    NPTMP = 0;
    for (int i = 0; i < G.ndocs; i++) {
        const Diag *dg;
        int m = lsp_diags(G.docs[i], &dg);
        for (int j = 0; j < m; j++) {
            Problem p;
            prob_init(&p);
            snprintf(p.path, sizeof(p.path), "%s", G.docs[i]->path);
            p.line = dg[j].line;
            p.col = dg[j].col;
            p.severity = dg[j].severity >= 3 ? 3 : dg[j].severity;
            p.src = dg[j].source && strstr(dg[j].source, "tidy") ? PS_TIDY : PS_CLANGD;
            p.doc = i;
            p.diag = j;
            snprintf(p.msg, sizeof(p.msg), "%s", dg[j].msg);
            if (dg[j].code) snprintf(p.code, sizeof(p.code), "%s", dg[j].code);
            prob_push(&PTMP, &NPTMP, &CAPPTMP, &p);
        }
    }
    for (int i = 0; i < G.ncprob; i++) prob_push(&PTMP, &NPTMP, &CAPPTMP, &G.cprob[i]);
    for (int i = 0; i < G.naprob; i++) prob_push(&PTMP, &NPTMP, &CAPPTMP, &G.aprob[i]);
    static int *idx;
    static int capidx;
    if (NPTMP > capidx) { capidx = NPTMP + 64; idx = xrealloc(idx, (size_t)capidx * sizeof(int)); }
    int nt = 0;
    for (int i = 0; i < NPTMP; i++) if (!PTMP[i].depth) idx[nt++] = i;
    qsort(idx, (size_t)nt, sizeof(int), prob_cmp);
    NPALL = 0;
    for (int k = 0; k < nt; k++) {
        int i = idx[k];
        prob_push(&PALL, &NPALL, &CAPPALL, &PTMP[i]);
        for (int j = i + 1; j < NPTMP && PTMP[j].depth; j++) prob_push(&PALL, &NPALL, &CAPPALL, &PTMP[j]);
    }
}
int prob_pass(const Problem *p) {
    int s = p->severity >= 3 ? 3 : p->severity;
    if (s >= 1 && s <= 3 && G.prob_hide[s]) return 0;
    if (!G.prob_filter[0]) return 1;
    return strcasestr(p->msg, G.prob_filter) || strcasestr(p->path, G.prob_filter) || strcasestr(p->code, G.prob_filter);
}
int prob_open(const Problem *p) {
    uint64_t k = pkey(p->path, p->msg, p->line);
    return (p->src == PS_SAN) ^ pset_has(k);
}
void prob_goto(const Problem *p) {
    if (!p->path[0] || p->line < 0 || access(p->path, R_OK) != 0) { msg("%s", p->msg); return; }
    goto_path_line(p->path, p->line, p->col);
    msg("%s%s%s%s", p->msg, p->code[0] ? " [" : "", p->code, p->code[0] ? "]" : "");
}
const Diag *prob_diag(const Problem *p) {
    if (p->doc < 0 || p->doc >= G.ndocs || p->diag < 0) return NULL;
    const Diag *dg;
    int m = lsp_diags(G.docs[p->doc], &dg);
    return p->diag < m && dg[p->diag].nfix ? &dg[p->diag] : NULL;
}
int prob_fresh(const Problem *p) {
    if (!p->fx) return 0;
    int di = find_doc(p->path);
    if (di < 0) return 1;
    Doc *d = G.docs[di];
    if ((uint64_t)p->fxl > d->lf) return 0;
    char ln[200];
    uint64_t ls = doc_line_start(d, (uint64_t)p->fxl), le = doc_line_end(d, (uint64_t)p->fxl);
    size_t n = (size_t)PAP_MIN(le - ls, (uint64_t)sizeof(ln) - 1);
    doc_read(d, ls, n, ln);
    ln[n] = 0;
    return !strcmp(ln, p->fxline);
}
static int prob_edits(const Problem *p, LspEdit *e, int max, int *utf8) {
    const Diag *g = prob_diag(p);
    if (g) {
        int n = PAP_MIN(g->nfix, max);
        for (int k = 0; k < n; k++) { e[k] = g->fe[k]; e[k].path = xstrdup(g->fe[k].path); e[k].text = xstrdup(g->fe[k].text); }
        *utf8 = g->utf8;
        return n;
    }
    if (!prob_fresh(p) || max < 1) return 0;
    e[0] = (LspEdit){ xstrdup(p->path), p->fxl, p->fxc, p->fxel, p->fxec, xstrdup(p->fxt) };
    *utf8 = 1;
    return 1;
}
void prob_drop_fixed(const char *path, int all, int line) {
    PROB_GEN++;
    for (int i = 0; i < G.ncprob; i++) if (G.cprob[i].fx && !strcmp(G.cprob[i].path, path) && (all || G.cprob[i].line == line)) G.cprob[i].fx = 0;
}
void prob_fix(int pi) {
    prob_collect();
    if (pi < 0 || pi >= NPALL) return;
    Problem *p = &PALL[pi];
    LspEdit e[32];
    int utf8 = 0, nf = prob_edits(p, e, 32, &utf8);
    if (!nf) { msg(p->fx ? "The file changed since the build — run it again to refresh the fixes" : "No automatic fix for this one"); return; }
    char title[300], path[1024];
    app_prob_fix_title(p, title, sizeof(title));
    snprintf(path, sizeof(path), "%s", p->path);
    int files = 0, places = 0, opened = 0, comp = !prob_diag(p), line = p->line;
    apply_lsp_edits(e, nf, utf8, &files, &places, &opened);
    for (int k = 0; k < nf; k++) { free(e[k].path); free(e[k].text); }
    if (comp) prob_drop_fixed(path, 0, line);
    msg("Fixed: %s", title);
}
int fix_all(void) {
    prob_collect();
    int cap = 256, n[2] = { 0, 0 }, fixed = 0, np = 0;
    LspEdit *e[2] = { xcalloc((size_t)cap, sizeof(LspEdit)), xcalloc((size_t)cap, sizeof(LspEdit)) };
    static char paths[64][1024];
    for (int i = 0; i < NPALL; i++) {
        Problem *p = &PALL[i];
        if (p->depth || !app_prob_fixable(p)) continue;
        int skip = 0;
        for (int j = 0; j < NPALL && !prob_diag(p) && !skip; j++) skip = !PALL[j].depth && prob_diag(&PALL[j]) && !strcmp(PALL[j].path, p->path);
        if (skip) continue;
        LspEdit tmp[16];
        int utf8 = 0, m = prob_edits(p, tmp, 16, &utf8), g = utf8 ? 1 : 0, used = 0;
        for (int k = 0; k < m; k++) {
            int dup = 0;
            for (int q = 0; q < n[g] && !dup; q++)
                dup = !strcmp(e[g][q].path, tmp[k].path) && e[g][q].line == tmp[k].line && e[g][q].character == tmp[k].character && e[g][q].eline == tmp[k].eline &&
                      e[g][q].echaracter == tmp[k].echaracter && !strcmp(e[g][q].text, tmp[k].text);
            if (dup || n[g] >= cap) { free(tmp[k].path); free(tmp[k].text); continue; }
            e[g][n[g]++] = tmp[k];
            used = 1;
        }
        if (used && !prob_diag(p) && np < 64) {
            int seen = 0;
            for (int q = 0; q < np; q++) seen |= !strcmp(paths[q], p->path);
            if (!seen) snprintf(paths[np++], sizeof(paths[0]), "%s", p->path);
        }
        fixed += used;
    }
    int files = 0, places = 0, opened = 0;
    for (int g = 0; g < 2; g++) {
        if (n[g]) apply_lsp_edits(e[g], n[g], g, &files, &places, &opened);
        for (int k = 0; k < n[g]; k++) { free(e[g][k].path); free(e[g][k].text); }
        free(e[g]);
    }
    for (int q = 0; q < np; q++) prob_drop_fixed(paths[q], 1, 0);
    if (fixed) msg("Fixed %d problem%s in %d file%s%s", fixed, fixed == 1 ? "" : "s", files, files == 1 ? "" : "s", opened ? " (opened in tabs, unsaved)" : "");
    else msg("No automatic fixes right now");
    return fixed;
}
int prob_row(int r, const PRow **out) {
    const PRow *rows;
    int n = app_prob_rows(&rows);
    if (r < 0 || r >= n) return 0;
    *out = &rows[r];
    return 1;
}
void prob_toggle(int r) {
    const PRow *w;
    if (!prob_row(r, &w)) return;
    const Problem *p = &PALL[w->idx];
    if (w->kind == 0) pset_toggle(pkey("group", p->path, 0));
    else if (w->kind == 1) pset_toggle(pkey(p->path, p->msg, p->line));
}
void prob_click(int r) {
    const PRow *w;
    if (!prob_row(r, &w)) return;
    if (w->kind == 0) { prob_toggle(r); return; }
    G.prob_sel = w->idx;
    Problem p = PALL[w->idx];
    prob_goto(&p);
}
void prob_menu(double x, double y) {
    Hot *h = hot_at(x, y);
    const PRow *w;
    if (!h || (h->id != HOT_PROB_ROW && h->id != HOT_PROB_FIX && h->id != HOT_PROB_TOGGLE) || !prob_row(h->arg, &w)) {
        MItem m[] = { { "Analyze File", M_ANALYZE, 1 }, { "Analyze Project", M_ANALYZE_ALL, G.proj != NULL } };
        int a = pop_menu(m, 2, x, y);
        if (a) app_menu(a);
        return;
    }
    Problem p = PALL[w->idx];
    const Diag *dg = NULL;
    int hasfix = p.doc >= 0 && p.doc < G.ndocs && p.diag < lsp_diags(G.docs[p.doc], &dg) && dg[p.diag].nfix;
    char fl[340];
    snprintf(fl, sizeof(fl), "Fix: %s", hasfix && dg[p.diag].fix ? dg[p.diag].fix : "");
    MItem m[] = { { "Go to", 1, p.path[0] && p.line >= 0 }, { hasfix ? fl : "Fix", 2, hasfix }, { "-", 0, 0 }, { "Copy Message", 3, 1 }, { "Copy Location", 4, p.path[0] != 0 } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    char t[1200];
    if (a == 1) prob_goto(&p);
    else if (a == 2) prob_fix(w->idx);
    else if (a == 3) { snprintf(t, sizeof(t), "%s%s%s%s", p.msg, p.code[0] ? " [" : "", p.code, p.code[0] ? "]" : ""); plat_clipboard_set(t, strlen(t)); msg("Message copied"); }
    else if (a == 4) { snprintf(t, sizeof(t), "%s:%d:%d", p.path, p.line + 1, p.col + 1); plat_clipboard_set(t, strlen(t)); msg("Location copied"); }
}
static int AN_QUIET;
static int set_of(const char *f) { return strcasestr(f, "NASA") ? RU_NASA : strcasestr(f, "MISRA") ? RU_MISRA : RU_CERT; }
static void analyze_with(int project, int rules) {
    AN_QUIET = 0;
    char *files[400];
    int n = 0;
    Doc *d = app_doc();
    if (!project) {
        if (!d || !d->path || !analyzable(d->path)) { msg("Static analysis works on C, C++ and Objective-C files"); return; }
        if (doc_modified(d)) save_doc(d);
        files[n++] = d->path;
    } else {
        if (!G.proj || !proj_ready(G.proj)) { msg("Open a folder first (⌘O) to analyze a project"); return; }
        static char paths[400][PATH_MAX];
        for (uint32_t i = 0; i < G.proj->nfiles && n < 400; i++) {
            const char *rel = proj_rel(G.proj, G.proj->files[i]);
            if (!rel || !analyzable(rel)) continue;
            snprintf(paths[n], PATH_MAX, "%s/%s", G.proj->root, rel);
            files[n] = paths[n];
            n++;
        }
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->path && doc_modified(G.docs[i]) && analyzable(G.docs[i]->path)) save_doc(G.docs[i]);
        if (!n) { msg("No C or C++ files in %s", G.proj->name); return; }
    }
    G.analyze_project = project;
    if (!an_start(files, n, G.proj ? G.proj->root : NULL, rules)) { msg("Static analysis is already running"); return; }
    static int tidy = -1;
    if (tidy < 0) { char tb[PATH_MAX]; tidy = tool_resolve("clang-tidy", tb, sizeof(tb)); }
    if (!AN_QUIET) msg("Analyzing %d file%s with clang%s%s%s%s…", n, n == 1 ? "" : "s", tidy ? " and clang-tidy" : "", rules & RU_MISRA ? " · MISRA C" : "", rules & RU_CERT ? " · CERT C" : "", rules & RU_NASA ? " · NASA Power of 10" : "");
    G.show_panel = 1;
    G.panel_tab = PT_PROBLEMS;
}
void analyze_on_save(Doc *d) {
    if (G.headless || !d || !d->path || !analyzable(d->path)) return;
    char *files[1] = { d->path };
    G.analyze_project = 0;
    if (an_start(files, 1, G.proj ? G.proj->root : NULL, G.rules)) AN_QUIET = 1;
}
void analyze(int project) { analyze_with(project & 1, project & 2 ? G.rules | set_of(G.prob_filter) : G.rules); }
void rules_menu(double x, double y) {
    char l1[80], l2[80];
    snprintf(l1, sizeof(l1), "%sMISRA C:2012 (a subset)", G.rules & RU_MISRA ? "✓ " : "");
    snprintf(l2, sizeof(l2), "%sCERT C (a subset)", G.rules & RU_CERT ? "✓ " : "");
    char l5[80];
    snprintf(l5, sizeof(l5), "%sNASA Power of 10", G.rules & RU_NASA ? "✓ " : "");
    MItem m[] = { { l1, 1, 1 }, { l2, 2, 1 }, { l5, 5, 1 }, { "-", 0, 0 }, { "Check This File Now", 3, 1 }, { "Check the Whole Project", 4, G.proj != NULL } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    if (a == 1 || a == 2 || a == 5) {
        int bit = a == 1 ? RU_MISRA : a == 2 ? RU_CERT : RU_NASA;
        const char *nm = a == 1 ? "MISRA C" : a == 2 ? "CERT C" : "NASA Power of 10";
        G.rules ^= bit;
        msg("%s %s — Analyze File, Analyze Project and every save %s it", nm, G.rules & bit ? "on" : "off", G.rules & bit ? "now include" : "no longer include");
    } else if (a == 3 || a == 4) analyze_with(a == 4, G.rules ? G.rules : RU_MISRA | RU_CERT | RU_NASA);
}
void analyze_take(void) {
    AnResult *r = an_take();
    if (!r) return;
    Problem *np = NULL;
    int nn = 0, cap = 0;
    prob_parse(r->clang, PS_ANALYZER, r->dir, &np, &nn, &cap);
    prob_parse(r->tidy, PS_TIDY, r->dir, &np, &nn, &cap);
    for (int i = 0; r->rules_set && i < nn; i++) {
        Problem *p = &np[i];
        RuleHit h;
        if (p->depth || (p->src != PS_ANALYZER && p->src != PS_TIDY) || !p->code[0]) continue;
        const char *ck = p->code;
        int tidy_cert = p->src == PS_TIDY && !strncmp(ck, "cert-", 5);
        if (!tidy_cert && !rules_map(ck, p->msg, r->rules_set, &h)) continue;
        if (tidy_cert) { snprintf(h.code, sizeof(h.code), "CERT %.40s", ck + 5); h.set = RU_CERT; h.sev = 2; }
        snprintf(p->code, sizeof(p->code), "%.50s", h.code);
        p->src = h.set == RU_MISRA ? PS_MISRA : h.set == RU_NASA ? PS_NASA : PS_CERT;
        if (p->severity == 2 || p->severity == 3) p->severity = h.sev;
    }
    for (char *l = r->rules; l && *l;) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        char *f[8];
        int nf = 0;
        for (char *q = l; nf < 8;) {
            f[nf++] = q;
            char *tb = strchr(q, '\t');
            if (!tb) break;
            *tb = 0;
            q = tb + 1;
        }
        if (nf == 8 && f[0][0] == 'R') {
            Problem p;
            prob_init(&p);
            snprintf(p.path, sizeof(p.path), "%s", f[1]);
            p.line = atoi(f[2]) - 1;
            p.col = PAP_MAX(0, atoi(f[3]) - 1);
            p.severity = PAP_CLAMP(atoi(f[4]), 1, 3);
            p.src = atoi(f[5]) == RU_MISRA ? PS_MISRA : atoi(f[5]) == RU_NASA ? PS_NASA : PS_CERT;
            snprintf(p.code, sizeof(p.code), "%s", f[6]);
            snprintf(p.msg, sizeof(p.msg), "%s", f[7]);
            int dup = 0;
            for (int q = 0; q < nn && !dup; q++) dup = !np[q].depth && np[q].line == p.line && !strcmp(np[q].path, p.path) && !strcmp(np[q].code, p.code);
            if (!dup) prob_push(&np, &nn, &cap, &p);
        }
        l = nl ? nl + 1 : NULL;
    }
    int bad = 0, kept = 0;
    PROB_GEN++;
    if (G.analyze_project) G.naprob = 0;
    else {
        int k = 0;
        for (int i = 0; i < G.naprob;) {
            int j = i + 1;
            while (j < G.naprob && G.aprob[j].depth) j++;
            int drop = 0;
            for (int f = 0; f < r->nfiles && !drop; f++) drop = !strcmp(G.aprob[i].path, r->files[f]);
            for (int q = i; q < j && !drop; q++) G.aprob[k++] = G.aprob[q];
            i = j;
        }
        G.naprob = k;
    }
    for (int i = 0; i < nn;) {
        int j = i + 1;
        while (j < nn && np[j].depth) j++;
        Problem *p = &np[i];
        int noise = (p->src == PS_ANALYZER && (p->code[0] == '-' || (!p->code[0] && p->severity != 3))) || (p->src == PS_TIDY && !strncmp(p->code, "clang-diagnostic-", 17));
        if (p->severity == 1 && !p->code[0]) bad++;
        if (!noise) for (int q = i; q < j; q++) { prob_push(&G.aprob, &G.naprob, &G.capaprob, &np[q]); kept += !np[q].depth; }
        i = j;
    }
    free(np);
    if (AN_QUIET) AN_QUIET = 0;
    else if (bad) msg("Static analysis: %d issue%s · %d error%s while compiling for analysis — add a compile_commands.json for the right flags", kept, kept == 1 ? "" : "s", bad, bad == 1 ? "" : "s");
    else msg("Static analysis: %d issue%s found in %d file%s%s", kept, kept == 1 ? "" : "s", r->nfiles, r->nfiles == 1 ? "" : "s", r->have_tidy ? " (clang + clang-tidy)" : " (clang)");
    an_free(r);
    plat_redraw();
}
