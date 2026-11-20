#include "appint.h"
enum { SK_TEXT, SK_CLIP, SK_DOC };
typedef struct { int kind; char path[PATH_MAX]; Doc *doc; const Doc *seen; uint64_t gen; } Side;
static Side SD[2];
static DiffView V;
static CommitView CV;
static char CREL[PATH_MAX], CHASH[41], CA[256], CB[256];
const DiffView *diff_view(void) { return &V; }
const CommitView *commit_view(void) { return &CV; }
double *diff_sx(void) { return &V.sx; }
static Doc *side_doc(const Side *s) {
    if (s->kind != SK_DOC) return NULL;
    if (!s->path[0]) return doc_alive(s->doc) ? s->doc : NULL;
    int i = find_doc(s->path);
    return i >= 0 ? G.docs[i] : NULL;
}
static void rebuild(void) {
    free(V.h);
    V.nh = diff_texts(&V.t[0], &V.t[1], &V.h);
    V.nr = V.cols = 0;
    int cap = 0, i = 0, j = 0;
    for (int k = 0; k <= V.nh; k++) {
        DHunk h = k < V.nh ? V.h[k] : (DHunk){ V.t[0].nl, V.t[0].nl, V.t[1].nl, V.t[1].nl };
        int eq = h.a0 - i, ch = PAP_MAX(h.a1 - h.a0, h.b1 - h.b0);
        PAP_GROW(V.r, cap, V.nr + eq + ch + 1);
        for (int q = 0; q < eq; q++) V.r[V.nr++] = (DRow){ i + q, j + q, -1 };
        for (int q = 0; q < ch; q++) V.r[V.nr++] = (DRow){ h.a0 + q < h.a1 ? h.a0 + q : -1, h.b0 + q < h.b1 ? h.b0 + q : -1, k };
        i = h.a1;
        j = h.b1;
    }
    for (int s = 0; s < 2; s++)
        for (int l = 0; l < V.t[s].nl; l++) {
            const char *p;
            size_t n = dtext_line(&V.t[s], l, &p);
            V.cols = PAP_MAX(V.cols, (int)cols_in(p, PAP_MIN(n, (size_t)20000), 0));
        }
}
int diff_sync(void) {
    int ch = 0;
    for (int s = 0; s < 2; s++) {
        Doc *d = side_doc(&SD[s]);
        if (!d || (d == SD[s].seen && d->gen == SD[s].gen)) continue;
        dtext_set(&V.t[s], doc_text(d, 0, d->len), (size_t)d->len);
        SD[s].seen = d;
        SD[s].gen = d->gen;
        V.edit[s] = !d->ro;
        ch = 1;
    }
    if (ch) rebuild();
    return ch;
}
static int side_text(int s, char *t, size_t n, const char *title, int kind) {
    if (n > (32u << 20) || (n && memchr(t, 0, n))) { msg("%s is not a text file that can be compared", title); free(t); return 0; }
    SD[s] = (Side){ .kind = kind };
    dtext_set(&V.t[s], t ? t : xstrdup(""), n);
    V.edit[s] = kind == SK_CLIP;
    snprintf(V.title[s], sizeof(V.title[0]), "%s", title);
    return 1;
}
static int side_open(int s, Doc *d, const char *title) {
    if (!d || d->len > (32u << 20)) { msg("%s is too big to compare", d ? d->name : "It"); return 0; }
    SD[s] = (Side){ .kind = SK_DOC, .doc = d };
    snprintf(SD[s].path, sizeof(SD[s].path), "%s", d->path ? d->path : "");
    snprintf(V.title[s], sizeof(V.title[0]), "%s", title);
    return 1;
}
static void diff_show(const char *name, int commit) {
    V.commit = commit;
    V.sx = 0;
    diff_sync();
    rebuild();
    ref_open(5, NULL);
    Doc *d = app_doc();
    d->ro = 1;
    free(d->name);
    d->name = xstrdup(name);
    diff_go(1, -1);
    update_title();
    plat_redraw();
}
void compare_clip(Doc *d) {
    if (!d || d->tool) return;
    size_t n = 0;
    char *t = plat_clipboard_get(&n), nm[300];
    if (!t || !n) { free(t); msg("The clipboard has no text — copy something first"); return; }
    if (!side_text(0, t, n, "Clipboard", SK_CLIP) || !side_open(1, d, d->name)) return;
    snprintf(nm, sizeof(nm), "Clipboard ↔ %.200s", d->name);
    diff_show(nm, 0);
}
void compare_files(Doc *a, const char *path) {
    if (!a || a->tool) return;
    Doc *b = open_doc(path, 0);
    if (!b) return;
    char nm[700];
    if (!side_open(0, a, a->path ? a->path : a->name) || !side_open(1, b, b->path)) return;
    snprintf(nm, sizeof(nm), "%.200s ↔ %.200s", a->name, b->name);
    diff_show(nm, 0);
}
char *git_out(const char *a, const char *rev, const char *rel, size_t *n) {
    char git[PATH_MAX];
    *n = 0;
    if (!tool_resolve("git", git, sizeof(git))) return NULL;
    Str c = { 0 }, o = { 0 };
    str_q(&c, git);
    str_cat(&c, " -C ");
    str_q(&c, git_info()->root);
    str_cat(&c, a);
    if (rel) {
        char obj[PATH_MAX + 64];
        snprintf(obj, sizeof(obj), "%s:%s", rev, rel);
        str_q(&c, obj);
    } else str_q(&c, rev);
    str_cat(&c, " 2>/dev/null");
    FILE *f = popen(c.s, "r");
    free(c.s);
    if (!f) return NULL;
    char b[65536];
    size_t g = 1;
    for (int k = 0; k < 4096 && g; k++) {
        g = fread(b, 1, sizeof(b), f);
        str_catn(&o, b, g);
    }
    int ok = pclose(f) == 0;
    *n = ok ? o.n : 0;
    return o.s;
}
void commit_close(void) {
    for (int i = 0; i < CV.n; i++) free(CV.f[i].path);
    CV.n = 0;
    CV.on = 0;
}
static void cv_load(const char *a, const char *rev) {
    size_t n;
    char *t = git_out(a, rev, NULL, &n);
    for (size_t k = 0; t && k < n;) {
        const char *st = t + k, *p = st + strlen(st) + 1;
        if (p >= t + n) break;
        PAP_GROW(CV.f, CV.cap, CV.n + 1);
        CV.f[CV.n++] = (GitFile){ st[0], ' ', xstrdup(p) };
        k = (size_t)(p - t) + strlen(p) + 1;
    }
    free(t);
    CV.on = 1;
    CV.sel = -1;
    G.gitf_sy = 0;
}
void commit_open(int i) {
    const GitInfo *g = git_info();
    commit_close();
    CA[0] = 0;
    if (i < 0 || i >= g->nlog) return;
    snprintf(CV.hash, sizeof(CV.hash), "%s", g->log[i].hash);
    snprintf(CV.subject, sizeof(CV.subject), "%s", g->log[i].subject);
    cv_load(" show --format= --name-status -z --no-renames -m --first-parent ", CV.hash);
}
void compare_refs(const char *a, const char *b) {
    char rev[520];
    commit_close();
    snprintf(CA, sizeof(CA), "%s", a);
    snprintf(CB, sizeof(CB), "%s", b ? b : "");
    if (b) snprintf(rev, sizeof(rev), "%s..%s", a, b);
    else snprintf(rev, sizeof(rev), "%s", a);
    CV.hash[0] = 0;
    snprintf(CV.subject, sizeof(CV.subject), "%s ↔ %s", a, b ? b : "Working Tree");
    cv_load(" diff --name-status -z --no-renames ", rev);
}
static void compare_two(void) {
    char ta[600], tb[600], path[PATH_MAX * 2], nm[300];
    size_t na, nb;
    const char *bn = strrchr(CREL, '/');
    char *a = git_out(" show ", CA, CREL, &na);
    snprintf(ta, sizeof(ta), "%.120s · %.400s%s", CA, CREL, na ? "" : " (not there)");
    if (!side_text(0, a, na, ta, SK_TEXT)) return;
    snprintf(path, sizeof(path), "%s/%s", git_info()->root, CREL);
    if (!CB[0] && !access(path, R_OK)) {
        snprintf(tb, sizeof(tb), "Working Tree · %.500s", CREL);
        if (!side_open(1, open_doc(path, 0), tb)) return;
    } else {
        char *b = CB[0] ? git_out(" show ", CB, CREL, &nb) : NULL;
        if (!CB[0]) nb = 0;
        snprintf(tb, sizeof(tb), "%.120s · %.400s%s", CB[0] ? CB : "Working Tree", CREL, nb ? "" : " (not there)");
        if (!side_text(1, b, nb, tb, SK_TEXT)) return;
    }
    snprintf(nm, sizeof(nm), "%.120s · %.160s", bn ? bn + 1 : CREL, CV.subject);
    diff_show(nm, 0);
}
static void compare_rev(int now) {
    char rev[64], ta[600], tb[600], path[PATH_MAX * 2], nm[300];
    size_t na, nb;
    const char *bn = strrchr(CREL, '/');
    int head = !CHASH[0];
    snprintf(rev, sizeof(rev), "%s%s", head ? "HEAD" : CHASH, head ? "" : "^");
    char *a = git_out(" show ", rev, CREL, &na);
    snprintf(ta, sizeof(ta), "%s %.7s · %.400s%s", head ? "Last commit" : "Before", head ? "" : CHASH, CREL, na ? "" : " (not there yet)");
    if (!side_text(0, a, na, ta, SK_TEXT)) return;
    snprintf(path, sizeof(path), "%s/%s", git_info()->root, CREL);
    if (now && !access(path, R_OK)) {
        snprintf(tb, sizeof(tb), "Now · %.500s", CREL);
        if (!side_open(1, open_doc(path, 0), tb)) return;
    } else {
        char *b = now ? NULL : git_out(" show ", CHASH, CREL, &nb);
        if (now) nb = 0;
        snprintf(tb, sizeof(tb), now ? "Now · %.400s (deleted)" : "After %.7s · %.400s", now ? CREL : CHASH, CREL);
        if (!side_text(1, b, nb, tb, SK_TEXT)) return;
    }
    snprintf(nm, sizeof(nm), "%.7s · %.200s", head ? "Changes" : CHASH, bn ? bn + 1 : CREL);
    diff_show(nm, head ? 0 : now ? 1 : 2);
}
void compare_head(const char *rel) {
    snprintf(CREL, sizeof(CREL), "%s", rel);
    CHASH[0] = 0;
    compare_rev(1);
}
int git_rollback_lines(Doc *d, int64_t L) {
    char rel[PATH_MAX];
    size_t n = 0;
    if (!d || d->ro || !git_rel(d, rel, sizeof(rel))) return 0;
    char *t = git_out(" show ", "HEAD", rel, &n);
    DText a = { 0 }, b = { 0 };
    DHunk *h = NULL;
    dtext_set(&a, t ? t : xstrdup(""), n);
    dtext_set(&b, doc_text(d, 0, d->len), (size_t)d->len);
    int nh = diff_texts(&a, &b, &h), done = 0;
    for (int k = 0; k < nh && !done; k++) {
        DHunk q = h[k];
        if (q.b0 < q.b1 ? L < q.b0 || L >= q.b1 : L != q.b0 && L != q.b0 - 1) continue;
        mc_clear(d);
        d->anchor = b.off[q.b0];
        d->cur = b.off[q.b1];
        ed_replace_sel(d, a.t + a.off[q.a0], a.off[q.a1] - a.off[q.a0], CO_NONE);
        d->cur = d->anchor = b.off[q.b0];
        d->want_col = -1;
        done = 1;
    }
    free(h);
    free(a.t);
    free(a.off);
    free(b.t);
    free(b.off);
    return done;
}
void commit_file(int i) {
    if (i < 0 || i >= CV.n) return;
    CV.sel = i;
    snprintf(CREL, sizeof(CREL), "%s", CV.f[i].path);
    if (CA[0]) { compare_two(); return; }
    snprintf(CHASH, sizeof(CHASH), "%s", CV.hash);
    compare_rev(1);
}
void diff_go(int dir, int from) {
    int cur = (int)(G.tool_sy / G.lh + 0.5) + 3, best = -1;
    for (int i = 0; i < V.nr; i++) {
        if (V.r[i].h < 0 || (i && V.r[i - 1].h == V.r[i].h)) continue;
        if (from < 0 ? best < 0 : dir > 0 ? (i > cur && best < 0) : i < cur) best = i;
    }
    if (best >= 0) G.tool_sy = PAP_MAX(0.0, (best - 3) * G.lh);
}
static void diff_move(int k, int to) {
    if (diff_sync()) { msg("The text changed — look again before you copy"); return; }
    if (k < 0 || k >= V.nh || !V.edit[to]) return;
    const DText *src = &V.t[!to], *dst = &V.t[to];
    DHunk h = V.h[k];
    int s0 = to ? h.a0 : h.b0, s1 = to ? h.a1 : h.b1, d0 = to ? h.b0 : h.a0, d1 = to ? h.b1 : h.a1;
    size_t a = dst->off[d0], b = dst->off[d1];
    int end = b == dst->n, open = dst->n && dst->t[dst->n - 1] != '\n';
    Str t = { 0 };
    str_catn(&t, "", 0);
    if (a == dst->n && open && s1 > s0) str_cat(&t, "\n");
    for (int i = s0; i < s1; i++) {
        const char *p;
        size_t n = dtext_line(src, i, &p);
        str_catn(&t, p, n);
        if (!(end && open && i == s1 - 1)) str_cat(&t, "\n");
    }
    if (SD[to].kind == SK_CLIP) {
        Str o = { 0 };
        str_catn(&o, dst->t, a);
        str_catn(&o, t.s, t.n);
        str_catn(&o, dst->t + b, dst->n - b);
        plat_clipboard_set(o.s, o.n);
        dtext_set(&V.t[to], o.s, o.n);
        rebuild();
        msg("Copied into the clipboard");
    } else {
        Doc *d = side_doc(&SD[to]);
        if (!d && SD[to].path[0]) { open_doc(SD[to].path, 0); diff_sync(); msg("The file was closed — it is open again, look before you copy"); free(t.s); return; }
        if (d && !d->ro) {
            mc_clear(d);
            d->anchor = a;
            d->cur = b;
            ed_replace_sel(d, t.s, t.n, CO_NONE);
            d->cur = d->anchor = a;
            d->want_col = -1;
            diff_sync();
            msg("Copied into %s — ⌘S saves it, undo is in its own tab", d->name);
            update_title();
        }
    }
    free(t.s);
}
void diff_hot(int arg) {
    if (arg == -1 || arg == -2) diff_go(arg == -1 ? -1 : 1, 0);
    else if (arg == -3 || arg == -4) { if (V.commit) compare_rev(arg == -3); }
    else diff_move(arg / 2, arg % 2);
}
int diff_status(char *out, size_t cap) {
    int ed = V.edit[0] || V.edit[1];
    snprintf(out, cap, V.nh ? "%d difference%s%s" : "The two are the same", V.nh, V.nh == 1 ? "" : "s", ed ? " · the arrows copy one across · ⌘S saves" : "");
    return V.nh;
}
