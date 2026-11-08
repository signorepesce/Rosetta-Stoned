#include "appint.h"
typedef struct { int n, utf8; LspEdit e[8]; FxEdit fx[2]; } QfEd;
static QfEd QFE[16];
static Doc *QF_DOC;
static int64_t QF_LINE;
static struct { Doc *d; int n, cap; int64_t *line; int *sev; const char **msg; } ISS;
void app_issues_begin(Doc *d) {
    ISS.d = d;
    ISS.n = 0;
    if (!d || !d->path) return;
    prob_collect();
    for (int i = 0; i < NPALL; i++) {
        Problem *p = &PALL[i];
        if (p->depth || p->line < 0 || p->severity > 2 || strcmp(p->path, d->path)) continue;
        int k = 0;
        while (k < ISS.n && ISS.line[k] != p->line) k++;
        if (k == ISS.n) {
            if (ISS.n >= ISS.cap) {
                ISS.cap = ISS.cap ? ISS.cap * 2 : 64;
                ISS.line = xrealloc(ISS.line, (size_t)ISS.cap * sizeof(int64_t));
                ISS.sev = xrealloc(ISS.sev, (size_t)ISS.cap * sizeof(int));
                ISS.msg = xrealloc(ISS.msg, (size_t)ISS.cap * sizeof(char *));
            }
            ISS.line[k] = p->line;
            ISS.sev[k] = 9;
            ISS.n++;
        }
        if (p->severity < ISS.sev[k]) { ISS.sev[k] = p->severity; ISS.msg[k] = p->msg; }
    }
}
int app_line_issue(int64_t L, const char **msg) {
    for (int k = 0; k < ISS.n; k++)
        if (ISS.line[k] == L) { *msg = ISS.msg[k]; return ISS.sev[k]; }
    return 0;
}
static void qf_free(void) {
    for (int i = 0; i < G.qf_n; i++) for (int k = 0; k < QFE[i].n; k++) { free(QFE[i].e[k].path); free(QFE[i].e[k].text); }
    G.qf_n = 0;
    G.qf_nmsg = 0;
}
void qf_close(void) {
    qf_free();
    G.qf_open = 0;
}
int qf_row(const char *title, const char *why, int kind) {
    if (G.qf_n >= (int)PAP_COUNTOF(G.qf_row)) return -1;
    for (int i = 0; i < G.qf_n; i++) if (!strcmp(G.qf_row[i].title, title)) return -1;
    int i = G.qf_n++;
    snprintf(G.qf_row[i].title, sizeof(G.qf_row[i].title), "%s", title);
    snprintf(G.qf_row[i].why, sizeof(G.qf_row[i].why), "%s", why);
    G.qf_row[i].kind = kind;
    memset(&QFE[i], 0, sizeof(QFE[i]));
    return i;
}
static void qf_lsp(int i, const LspEdit *e, int n, int utf8) {
    if (i < 0) return;
    QFE[i].utf8 = utf8;
    for (int k = 0; k < n && k < 8; k++) {
        QFE[i].e[k] = e[k];
        QFE[i].e[k].path = xstrdup(e[k].path ? e[k].path : "");
        QFE[i].e[k].text = xstrdup(e[k].text ? e[k].text : "");
        QFE[i].n++;
    }
}
static void qf_rules(const char *m, const char *code, const char *src, size_t n, int64_t L, int col) {
    FxSug sg[8];
    int ns = fx_suggest(m, code, src, n, (int)L, col, sg, 8);
    for (int s = 0; s < ns; s++) {
        int i = qf_row(sg[s].title, sg[s].why, sg[s].ne ? 2 : 3);
        if (i < 0) continue;
        QFE[i].n = sg[s].ne;
        memcpy(QFE[i].fx, sg[s].e, sizeof(FxEdit) * (size_t)sg[s].ne);
    }
}
static int qf_build(Doc *d, int64_t L) {
    qf_free();
    QF_DOC = d;
    QF_LINE = L;
    char *src = doc_text(d, 0, d->len);
    if (d->path) {
        prob_collect();
        for (int pi = 0; pi < NPALL; pi++) {
            Problem *p = &PALL[pi];
            if (p->depth || p->line != L || strcmp(p->path, d->path)) continue;
            int dup = 0;
            for (int k = 0; k < G.qf_nmsg; k++) dup |= !strcmp(G.qf_msg[k], p->msg);
            if (!dup && G.qf_nmsg < 3) {
                snprintf(G.qf_msg[G.qf_nmsg], sizeof(G.qf_msg[0]), "%s%s%s", p->msg, p->code[0] ? "  ·  " : "", p->code);
                G.qf_msev[G.qf_nmsg++] = p->severity;
            }
            const Diag *g = prob_diag(p);
            if (g) {
                char t[200];
                for (int a = 0; a < g->nalt; a++) { snprintf(t, sizeof(t), "%s", g->atitle[a]); qf_lsp(qf_row(t, "Suggested by clangd, from the compiler's own analysis", 0), g->afe[a], g->an[a], g->utf8); }
                if (!g->nalt && g->nfix) qf_lsp(qf_row(g->fix, "Suggested by clangd, from the compiler's own analysis", 0), g->fe, g->nfix, g->utf8);
            } else if (prob_fresh(p)) {
                char t[300];
                LspEdit e = { p->path, p->fxl, p->fxc, p->fxel, p->fxec, p->fxt };
                app_prob_fix_title(p, t, sizeof(t));
                qf_lsp(qf_row(t, "The compiler's fix-it for this error", 1), &e, 1, 1);
            }
            qf_rules(p->msg, p->code, src, d->len, L, PAP_MAX(0, p->col));
        }
    }
    qf_rules("", "", src, d->len, L, 0);
    free(src);
    G.qf_sel = 0;
    for (int i = 0; i < G.qf_n; i++) if (G.qf_row[i].kind != 3) { G.qf_sel = i; break; }
    return G.qf_nmsg || G.qf_n;
}
void qf_open_at(Doc *d, int64_t L, double x, double y) {
    if (!d || !qf_build(d, L)) { qf_close(); msg("No problems or suggestions on line %lld", (long long)L + 1); return; }
    G.qf_open = 1;
    G.qf_x = x;
    G.qf_y = y;
    G.hover_visible = 0;
    plat_redraw();
}
static uint64_t qf_off(Doc *d, int line, int col) {
    if (line < 0) return 0;
    if ((uint64_t)line > d->lf) return d->len;
    uint64_t a = doc_line_start(d, (uint64_t)line), b = doc_line_end(d, (uint64_t)line);
    return PAP_MIN(a + (uint64_t)PAP_MAX(0, col), b);
}
void qf_apply(int i) {
    if (i < 0 || i >= G.qf_n || !G.qf_open) return;
    Doc *d = QF_DOC;
    QfRow r = G.qf_row[i];
    if (r.kind == 3) { msg("%s — no automatic change; %s", r.title, r.why); return; }
    if (!doc_alive(d)) { qf_close(); return; }
    if (r.kind == 2) {
        uint64_t ea[2], eb[2];
        const char *tx[2];
        int n = QFE[i].n;
        for (int k = 0; k < n; k++) { ea[k] = qf_off(d, QFE[i].fx[k].line, QFE[i].fx[k].col); eb[k] = qf_off(d, QFE[i].fx[k].eline, QFE[i].fx[k].ecol); tx[k] = QFE[i].fx[k].text; }
        if (n == 2 && ea[1] > ea[0]) {
            uint64_t t0 = ea[0], t1 = eb[0];
            const char *t2 = tx[0];
            ea[0] = ea[1]; eb[0] = eb[1]; tx[0] = tx[1];
            ea[1] = t0; eb[1] = t1; tx[1] = t2;
        }
        apply_edits(d, ea, eb, tx, n);
    } else {
        int files = 0, places = 0, opened = 0;
        LspEdit e[8];
        int n = QFE[i].n;
        for (int k = 0; k < n; k++) { e[k] = QFE[i].e[k]; e[k].path = xstrdup(QFE[i].e[k].path); e[k].text = xstrdup(QFE[i].e[k].text); }
        apply_lsp_edits(e, n, QFE[i].utf8, &files, &places, &opened);
        for (int k = 0; k < n; k++) { free(e[k].path); free(e[k].text); }
        if (r.kind == 1 && d->path) prob_drop_fixed(d->path, 0, (int)QF_LINE);
    }
    qf_close();
    msg("Fixed: %s", r.title);
    plat_redraw();
}
int fix_items(Doc *d, int64_t L, MItem *m, char (*lab)[160]) {
    if (!d || d->tool || !qf_build(d, L)) { qf_free(); return 0; }
    int n = 0, total = 0;
    for (int k = 0; k < G.qf_nmsg; k++, n++) {
        snprintf(lab[n], 160, "%s %.140s", G.qf_msev[k] == 1 ? "✕" : G.qf_msev[k] == 2 ? "⚠" : "ℹ", G.qf_msg[k]);
        m[n] = (MItem){ lab[n], 0, 0 };
    }
    for (int i = 0; i < G.qf_n && n < 18; i++, n++) {
        snprintf(lab[n], 160, "%s%.140s", G.qf_row[i].kind == 3 ? "Tip: " : "Fix: ", G.qf_row[i].title);
        m[n] = (MItem){ lab[n], 9200 + i, 1 };
    }
    for (int i = 0; i < NPALL; i++) total += !PALL[i].depth && app_prob_fixable(&PALL[i]);
    if (total > 1) { snprintf(lab[n], 160, "Fix All Problems (%d)", total); m[n] = (MItem){ lab[n], 9099, 1 }; n++; }
    m[n++] = (MItem){ "-", 0, 0 };
    return n;
}
int fix_pick(int a) {
    if (a == 9099) { qf_free(); fix_all(); return 1; }
    if (a < 9200 || a >= 9200 + G.qf_n) { qf_free(); return 0; }
    G.qf_open = 1;
    qf_apply(a - 9200);
    qf_close();
    return 1;
}
void quick_fix(void) {
    Doc *d = app_doc();
    if (!d || d->tool) return;
    double x, y;
    app_off_xy(d, d->cur, &x, &y);
    qf_open_at(d, (int64_t)doc_line_of(d, d->cur), x, y + G.lh);
}
