#include "appint.h"
static RefRow *RR;
static int NRR, CAPRR, REFS_CALLERS;
static uint64_t REFS_TOKEN;
static char REFS_WORD[96];
int refs_rows(const RefRow **out, int *callers, const char **word) {
    *out = RR;
    if (callers) *callers = REFS_CALLERS;
    if (word) *word = REFS_WORD;
    return NRR;
}
static void line_text(const char *path, int line, char *out, size_t cap) {
    static char *fb;
    static size_t fn;
    static char fp[PATH_MAX];
    out[0] = 0;
    int di = find_doc(path);
    if (di >= 0) {
        Doc *d = G.docs[di];
        if ((uint64_t)line > d->lf) return;
        uint64_t s = doc_line_start(d, (uint64_t)line), e = doc_line_end(d, (uint64_t)line);
        size_t n = (size_t)PAP_MIN(e - s, (uint64_t)cap - 1);
        doc_read(d, s, n, out);
        out[n] = 0;
    } else {
        if (strcmp(fp, path)) {
            free(fb);
            fb = NULL;
            fn = 0;
            snprintf(fp, sizeof(fp), "%s", path);
            FILE *f = fopen(path, "rb");
            if (f) {
                Str t = { 0 };
                char b[16384];
                size_t g;
                for (int k = 0; k < 4096; k++) {
                    g = fread(b, 1, sizeof(b), f);
                    if (g) str_catn(&t, b, g);
                    if (g < sizeof(b) || t.n >= (64u << 20)) break;
                }
                fclose(f);
                fb = t.s;
                fn = t.n;
            }
        }
        const char *p = fb;
        for (int k = 0; p && k < line; k++) { p = memchr(p, '\n', fn - (size_t)(p - fb)); if (p) p++; }
        if (!p) return;
        size_t n = strcspn(p, "\n");
        snprintf(out, cap, "%.*s", (int)PAP_MIN(n, cap - 1), p);
    }
    char *q = out;
    while (*q == ' ' || *q == '\t') q++;
    memmove(out, q, strlen(q) + 1);
}
static void refs_add(const char *path, int line, int col, const char *name) {
    for (int i = 0; i < NRR; i++) if (RR[i].line == line && RR[i].col == col && !strcmp(RR[i].path, path)) return;
    PAP_GROW(RR, CAPRR, NRR + 1);
    RefRow *r = &RR[NRR++];
    snprintf(r->path, sizeof(r->path), "%s", path);
    r->line = line;
    r->col = col;
    snprintf(r->name, sizeof(r->name), "%s", name ? name : "");
    line_text(path, line, r->text, sizeof(r->text));
}
static void refs_show(int fallback) {
    if (!NRR) { msg(REFS_CALLERS ? "Nothing calls %s%s" : "No references to %s%s", REFS_WORD, fallback ? " in the open files" : ""); return; }
    ov_open(OV_REFS);
    msg("%d %s %s%s", NRR, REFS_CALLERS ? (NRR == 1 ? "call to" : "calls to") : (NRR == 1 ? "place uses" : "places use"), REFS_WORD,
        fallback ? " — matched by name in the open files (clangd is not running)" : "");
}
static void on_locs(void *ctx, const LspLoc *v, int n) {
    if ((uint64_t)(uintptr_t)ctx != REFS_TOKEN) return;
    if (n < 0) { msg("%s is not a function — put the cursor on a function name", REFS_WORD); plat_redraw(); return; }
    NRR = 0;
    for (int i = 0; i < n; i++) refs_add(v[i].path, v[i].line, v[i].col, v[i].name);
    refs_show(0);
    plat_redraw();
}
static void refs_by_name(Doc *d) {
    NRR = 0;
    size_t wl = strlen(REFS_WORD);
    for (int k = 0; k < G.ndocs && NRR < 2000; k++) {
        Doc *o = G.docs[k];
        if (o->tool || o->ro || !o->path || o->lang != d->lang) continue;
        Sym *sy = NULL;
        int ns = REFS_CALLERS ? struct_symbols(o, &sy) : 0;
        char *t = doc_text(o, 0, o->len);
        for (const char *p = t; (p = strstr(p, REFS_WORD)) && NRR < 2000; p += wl) {
            uint64_t at = (uint64_t)(p - t);
            if ((at && is_idc((unsigned char)p[-1])) || is_idc((unsigned char)p[wl])) continue;
            const char *q = p + wl;
            while (*q == ' ' || *q == '\t') q++;
            if (REFS_CALLERS && *q != '(') continue;
            int64_t L = (int64_t)doc_line_of(o, at);
            const char *in = "";
            for (int i = 0; i < ns; i++) if (sy[i].line <= L && (sy[i].kind[0] == 'f' || sy[i].kind[0] == 'm')) in = sy[i].name;
            if (REFS_CALLERS && (!in[0] || !strcmp(in, REFS_WORD))) continue;
            refs_add(o->path, (int)L, (int)(at - doc_line_start(o, (uint64_t)L)), in);
        }
        free(t);
        free(sy);
    }
    refs_show(1);
}
void refs_find(Doc *d, int callers) {
    if (!d || d->tool || d->ro) return;
    word_under_cursor(d, REFS_WORD, sizeof(REFS_WORD));
    if (!REFS_WORD[0] || strchr(REFS_WORD, '\n') || !is_idc((unsigned char)REFS_WORD[0])) { msg("Put the cursor on a name first"); return; }
    REFS_CALLERS = callers;
    REFS_TOKEN++;
    if (lsp_references(d, d->cur, callers, on_locs, (void *)(uintptr_t)REFS_TOKEN)) { msg(callers ? "Looking for the callers of %s…" : "Looking for references to %s…", REFS_WORD); return; }
    refs_by_name(d);
}
void refs_filter(void) {
    G.ov_nres = 0;
    for (int i = 0; i < NRR && G.ov_nres < (int)PAP_COUNTOF(G.ov_res); i++) {
        const RefRow *r = &RR[i];
        if (G.ov_len && !strcasestr(r->text, G.ov_text) && !strcasestr(r->path, G.ov_text) && !strcasestr(r->name, G.ov_text)) continue;
        G.ov_res[G.ov_nres++] = (uint32_t)i;
    }
    if (G.ov_sel >= G.ov_nres) G.ov_sel = 0;
}
void refs_go(int i) {
    if (i < 0 || i >= NRR) return;
    goto_path_line(RR[i].path, RR[i].line, RR[i].col);
}
