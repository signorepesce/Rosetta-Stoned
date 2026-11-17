#include "appint.h"
static void asm_drop(void);
static const char *const ASM_OPT[5] = { "-O0", "-O1", "-O2", "-O3", "-Os" };
static const uint32_t ASM_BAR[8] = { 0xe07a5f, 0x3d9970, 0x5b8def, 0xd4a017, 0xa66cc1, 0x2bb3b1, 0xe66fa1, 0x8a9a3b };
static const uint32_t ASM_BG[8] = { 0xfbe3dc, 0xdaf0e4, 0xdfe8fc, 0xf8edc8, 0xeee0f5, 0xd6f2f1, 0xfbe0ec, 0xebefd5 };
static struct {
    Doc *src, *out, *lfoc;
    int opt, x86, intel, sched, *map, nmap;
    uint8_t *has;
    int64_t nhas, lline, act;
    uint64_t gen, req, seen;
    double seen_at;
    char title[300], flags[1600], base[256];
} AS = { .opt = 2, .x86 = -1, .act = -1 };
int asm_lang_ok(Doc *d) {
    const char *id = d ? lang_get(d->lang)->id : "";
    return !strcmp(id, "c") || !strcmp(id, "cpp") || !strcmp(id, "objc");
}
static int asm_alive(void) { return AS.src && AS.out && doc_alive(AS.src) && doc_alive(AS.out); }
void asm_forget(Doc *d) { if (d && (d == AS.src || d == AS.out)) asm_drop(); }
void asm_swap(Doc *o, Doc *n) { if (AS.src == o) AS.src = n; }
static void asm_drop(void) {
    AS.src = AS.out = AS.lfoc = NULL;
    free(AS.map);
    free(AS.has);
    AS.map = NULL;
    AS.has = NULL;
    AS.nmap = 0;
    AS.nhas = 0;
    AS.act = -1;
    AS.req++;
}
static void asm_tmp(char *dir, size_t cap) {
    const char *t = getenv("TMPDIR");
    char b[PATH_MAX];
    snprintf(b, sizeof(b), "%s", t && *t ? t : "/tmp");
    size_t n = strlen(b);
    while (n > 1 && b[n - 1] == '/') b[--n] = 0;
    snprintf(dir, cap, "%s/rosetta-asm-%d", b, (int)getpid());
    mkdir(dir, 0700);
}
static void asm_flags(Doc *d) {
    Str c = { 0 };
    RunCfg *r = rc_cur();
    int cpp = !strcmp(lang_get(d->lang)->id, "cpp");
    if (r && r->std[0] && (strstr(r->std, "++") != NULL) == cpp) { str_cat(&c, " -std="); str_cat(&c, r->std); }
    char fl[512];
    snprintf(fl, sizeof(fl), "%s", r ? r->f[RC_FLAGS] : "");
    static const char *const KEEP[] = { "-D", "-U", "-I", "-f", "-m", "-include", "-isystem", "-iquote", "-std=" };
    static const char *const ARG[] = { "-D", "-U", "-I", "-include", "-isystem", "-iquote" };
    int take = 0;
    char *sv = NULL;
    for (char *t = strtok_r(fl, " \t", &sv); t; t = strtok_r(NULL, " \t", &sv)) {
        int keep = take;
        take = 0;
        for (size_t i = 0; i < PAP_COUNTOF(KEEP) && !keep; i++) keep = !strncmp(t, KEEP[i], strlen(KEEP[i]));
        if (!strncmp(t, "-flto", 5) || !strncmp(t, "-fembed", 7) || (!strncmp(t, "-std=", 5) && c.s && strstr(c.s, "-std="))) keep = 0;
        for (size_t i = 0; i < PAP_COUNTOF(ARG) && keep; i++) if (!strcmp(t, ARG[i])) take = 1;
        if (keep) { str_cat(&c, " "); str_cat(&c, t); }
    }
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", d->path ? d->path : G.proj ? G.proj->root : ".");
    char *sl = d->path ? strrchr(dir, '/') : NULL;
    if (sl && sl != dir) *sl = 0;
    str_cat(&c, " -iquote ");
    str_q(&c, dir);
    str_cat(&c, " -I ");
    str_q(&c, dir);
    if (G.proj) { str_cat(&c, " -I "); str_q(&c, G.proj->root); }
    snprintf(AS.flags, sizeof(AS.flags), "%s", c.s ? c.s : "");
    free(c.s);
}
static void asm_head(char *h, size_t cap) {
    snprintf(h, cap, "; %s · %s · %s%s — right-click for options", AS.base, ASM_OPT[AS.opt], AS.x86 ? "x86-64" : "arm64", AS.x86 && AS.intel ? " Intel" : "");
}
static void asm_set(const char *t, size_t n, int *map, int nmap) {
    free(AS.map);
    free(AS.has);
    AS.map = map;
    AS.nmap = nmap;
    AS.nhas = 0;
    for (int i = 0; i < nmap; i++) if (map[i] + 1 > AS.nhas) AS.nhas = map[i] + 1;
    AS.has = xcalloc((size_t)AS.nhas + 1, 1);
    for (int i = 0; i < nmap; i++) if (map[i] >= 0) AS.has[map[i]] = 1;
    AS.lfoc = NULL;
    Doc *o = AS.out, *nd = doc_new_mem(AS.title, t, n);
    nd->ro = 1;
    nd->want_col = -1;
    nd->lang = lang_by_id("asm");
    nd->lang_set = 1;
    if (!o) {
        PAP_GROW(G.docs, G.capdocs, G.ndocs + 1);
        G.docs[G.ndocs++] = nd;
        AS.out = nd;
        return;
    }
    nd->sy = o->sy;
    nd->cur = nd->anchor = PAP_MIN(o->cur, nd->len);
    nd->vp = o->vp;
    for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == o) G.docs[i] = nd;
    for (int q = 0; q < G.npane; q++) {
        if (G.pane[q].vdoc == o) pane_unpark(q);
        if (G.pane[q].doc == o) G.pane[q].doc = nd;
    }
    if (G.comp_doc == o) { comp_close(); G.comp_doc = NULL; }
    if (G.sig_doc == o) G.sig_doc = NULL;
    doc_free(o);
    AS.out = nd;
    plat_redraw();
}
static void on_asm(void *ctx, char *out) {
    if ((uint64_t)(uintptr_t)ctx != AS.req || !asm_alive()) return;
    char *mk = strstr(out, "\n\001"), head[400];
    int rc = mk ? atoi(mk + 2) : 1;
    const char *body = "";
    if (mk) {
        *mk = 0;
        char *nl = strchr(mk + 2, '\n');
        body = nl ? nl + 1 : "";
    }
    asm_head(head, sizeof(head));
    int *map = NULL, nmap = 0;
    size_t n = 0;
    if (rc || !*body) {
        Str e = { 0 };
        str_cat(&e, head);
        str_cat(&e, "\n\n; The compiler stopped. Fix the code and the assembly comes back by itself.\n\n");
        for (const char *p = out; *p;) {
            const char *q = strchr(p, '\n');
            size_t k = q ? (size_t)(q - p) : strlen(p);
            str_cat(&e, "; ");
            str_catn(&e, p, k);
            str_cat(&e, "\n");
            p += k + (q != NULL);
        }
        int lines = 0;
        for (size_t i = 0; i < e.n; i++) lines += e.s[i] == '\n';
        map = xmalloc((size_t)(lines + 1) * sizeof(int));
        for (int i = 0; i <= lines; i++) map[i] = -1;
        asm_set(e.s, e.n, map, lines + 1);
        free(e.s);
        msg("Assembly: the compiler stopped with errors");
        return;
    }
    char dir[PATH_MAX], tok[64];
    asm_tmp(dir, sizeof(dir));
    snprintf(tok, sizeof(tok), "/rosetta-asm-%d", (int)getpid());
    char *t = asm_parse(body, AS.base, tok, AS.x86, head, &map, &nmap, &n);
    asm_set(t, n, map, nmap);
    free(t);
}
static void asm_run(void) {
    Doc *d = AS.src;
    char dir[PATH_MAX], path[PATH_MAX + 300], cc[PATH_MAX], o[64];
    asm_tmp(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s", dir, AS.base);
    char *t = doc_text(d, 0, d->len);
    FILE *f = fopen(path, "wb");
    size_t w = f ? fwrite(t, 1, d->len, f) : 0;
    if (f) fclose(f);
    free(t);
    if (!f || w != d->len) { msg("Assembly: cannot write %s", path); return; }
    AS.gen = AS.seen = d->gen;
    int cpp = !strcmp(lang_get(d->lang)->id, "cpp");
    if (!tool_resolve(cpp ? "c++" : "cc", cc, sizeof(cc))) snprintf(cc, sizeof(cc), "/usr/bin/%s", cpp ? "c++" : "cc");
    if (AS.x86 < 0) {
#if defined(__x86_64__)
        AS.x86 = 1;
#else
        AS.x86 = 0;
#endif
    }
    snprintf(o, sizeof(o), "r%llu.s", (unsigned long long)(AS.req + 1));
    Str c = { 0 };
    str_cat(&c, "cd ");
    str_q(&c, dir);
    str_cat(&c, " && ");
    str_q(&c, cc);
    str_cat(&c, " -S -gline-tables-only -fno-asynchronous-unwind-tables -w -fno-color-diagnostics ");
    str_cat(&c, ASM_OPT[AS.opt]);
    str_cat(&c, AS.x86 ? " -arch x86_64" : " -arch arm64");
    if (AS.x86 && AS.intel) str_cat(&c, " -masm=intel");
    str_cat(&c, AS.flags);
    str_cat(&c, " ");
    str_q(&c, AS.base);
    str_cat(&c, " -o ");
    str_cat(&c, o);
    str_cat(&c, " 2>&1; printf '\\n\\001%d\\n' $?; cat ");
    str_cat(&c, o);
    str_cat(&c, " 2>/dev/null; rm -f ");
    str_cat(&c, o);
    prof_bg(c.s, on_asm, (void *)(uintptr_t)++AS.req);
    free(c.s);
}
static void asm_kick(void *ctx) {
    (void)ctx;
    AS.sched = 0;
    if (!asm_alive() || AS.src->gen == AS.gen) return;
    double left = 600 - (now_ms() - AS.seen_at);
    if (left > 20) {
        AS.sched = 1;
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, (int64_t)left * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, asm_kick);
        return;
    }
    asm_run();
}
static void asm_scroll(Doc *o, int64_t first, int64_t last) {
    int p = -1;
    for (int q = 0; q < G.npane; q++) if (q != G.fpane && G.pane[q].doc == o) p = q;
    if (p < 0 || first < 0) return;
    double h = G.pane[p].r.h - 30, y0 = (double)app_line_to_row(o, first) * G.lh, y1 = (double)(app_line_to_row(o, last) + 1) * G.lh;
    if (y0 >= o->sy && y1 <= o->sy + h) return;
    o->sy = PAP_MAX(0.0, y0 - h / 3);
}
static void asm_sync(void) {
    Doc *f = app_doc();
    AS.act = -1;
    if (!f || (f != AS.src && f != AS.out) || !AS.map) return;
    int64_t L = (int64_t)doc_line_of(f, f->cur);
    int fo = f == AS.out;
    AS.act = fo ? (L < AS.nmap ? AS.map[L] : -1) : L;
    if (f == AS.lfoc && L == AS.lline) return;
    AS.lfoc = f;
    AS.lline = L;
    if (fo) { asm_scroll(AS.src, AS.act, AS.act); return; }
    int64_t first = -1, last = -1;
    for (int i = 0; i < AS.nmap; i++) if (AS.map[i] == L) { if (first < 0) first = i; last = i; }
    asm_scroll(AS.out, first, last);
}
void asm_poll(void) {
    if (!AS.src) return;
    if (!asm_alive()) { asm_drop(); return; }
    if (AS.src->gen != AS.seen) { AS.seen = AS.src->gen; AS.seen_at = now_ms(); }
    if (AS.src->gen != AS.gen && !AS.sched) {
        AS.sched = 1;
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 600 * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, asm_kick);
    }
    asm_sync();
}
int app_line_tint(Doc *d, int64_t L, uint32_t *bar, uint32_t *bg) {
    if (!AS.map || !d || (d != AS.src && d != AS.out) || L < 0) return 0;
    int64_t s = L;
    if (d == AS.out) {
        if (L >= AS.nmap || AS.map[L] < 0) return 0;
        s = AS.map[L];
    } else if (L >= AS.nhas || !AS.has[L]) return 0;
    *bar = ASM_BAR[s % 8];
    *bg = ASM_BG[s % 8];
    return s == AS.act ? 2 : 1;
}
void asm_show(Doc *d) {
    if (d && d == AS.out && asm_alive()) { asm_run(); return; }
    if (!asm_lang_ok(d)) { msg("Show Assembly works on C, C++ and Objective-C files"); return; }
    if (AS.src && !asm_alive()) asm_drop();
    AS.src = d;
    const char *dot = strrchr(d->name, '.');
    snprintf(AS.base, sizeof(AS.base), "%s%s", d->name, dot && dot != d->name ? "" : !strcmp(lang_get(d->lang)->id, "cpp") ? ".cpp" : ".c");
    for (char *p = AS.base; *p; p++) if (*p == '/' || *p == '\'') *p = '_';
    snprintf(AS.title, sizeof(AS.title), "Assembly · %s", d->name);
    asm_flags(d);
    char head[400], *t;
    asm_head(head, sizeof(head));
    size_t n = strlen(head) + 32;
    t = xmalloc(n);
    snprintf(t, n, "%s\n\n; compiling…\n", head);
    int *map = xmalloc(4 * sizeof(int));
    for (int i = 0; i < 4; i++) map[i] = -1;
    int fresh = AS.out == NULL;
    asm_set(t, strlen(t), map, 4);
    free(t);
    int shown = 0;
    for (int q = 0; q < G.npane; q++) shown |= G.pane[q].doc == AS.out;
    if (!shown) {
        if (G.npane == 1) {
            split_toggle();
            pane_set_doc(G.fpane, AS.out);
            pane_focus(1 - G.fpane);
        } else pane_set_doc(1 - G.fpane, AS.out);
    }
    app_layout();
    msg("%s: %s. Lines with the same colour belong together; right-click it for -O, arm64 / x86-64 and Intel syntax", fresh ? "Assembly" : "Assembly updated", d->name);
    asm_run();
}
int asm_word(Doc *d, uint64_t off, char *w, size_t cap, uint64_t *at) {
    uint64_t L = doc_line_of(d, off), ls = doc_line_start(d, L), le = doc_line_end(d, L);
    char b[200];
    size_t n = (size_t)doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)sizeof(b) - 1), b);
    b[n] = 0;
    size_t i = 0;
    while (i < n && b[i] == ' ') i++;
    if (i == 0 || i >= n || b[i] == '.' || b[i] == ';') return 0;
    size_t j = i;
    while (j < n && b[j] != ' ' && j - i < cap - 1) j++;
    if (off < ls + i || off > ls + j) return 0;
    snprintf(w, cap, "%.*s", (int)(j - i), b + i);
    *at = ls + i;
    return 1;
}
int asm_menu(Doc *d, double x, double y) {
    if (d != AS.out || !asm_alive()) return 0;
    char lab[8][96];
    MItem m[14];
    int n = 0;
    for (int i = 0; i < 5; i++) { snprintf(lab[i], sizeof(lab[i]), "%s%s", AS.opt == i ? "✓ " : "", ASM_OPT[i]); m[n++] = (MItem){ lab[i], 1 + i, 1 }; }
    m[n++] = (MItem){ "-", 0, 0 };
    snprintf(lab[5], sizeof(lab[5]), "%sApple Silicon (arm64)", AS.x86 ? "" : "✓ ");
    snprintf(lab[6], sizeof(lab[6]), "%sIntel (x86-64)", AS.x86 ? "✓ " : "");
    snprintf(lab[7], sizeof(lab[7]), "%sIntel Syntax", AS.intel ? "✓ " : "");
    m[n++] = (MItem){ lab[5], 11, 1 };
    m[n++] = (MItem){ lab[6], 12, 1 };
    m[n++] = (MItem){ lab[7], 13, AS.x86 == 1 };
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "Documentation", M_DOCS, 1 };
    m[n++] = (MItem){ "Copy", M_COPY, has_sel(d) };
    m[n++] = (MItem){ "Compile Again", 20, 1 };
    int a = pop_menu(m, n, x, y);
    if (a >= 1 && a <= 5) AS.opt = a - 1;
    else if (a == 11 || a == 12) AS.x86 = a == 12;
    else if (a == 13) AS.intel = !AS.intel;
    else if (a == M_DOCS || a == M_COPY) { app_menu(a); return 1; }
    else if (a != 20) return 1;
    asm_run();
    return 1;
}
