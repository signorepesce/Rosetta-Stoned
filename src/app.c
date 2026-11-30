#include "appint.h"
#include <fts.h>
#include "reap.h"
#include "memx.h"
#include "toolkit.h"
#include "rules.h"
#include "dap.h"
#include "words.h"
#include "tools.h"
#include "structure.h"
#include "wrap.h"
#include "search.h"
#include "gitdiff.h"
#include "api.h"
#include "rpc.h"
#include "perf.h"
#include "keys.h"
#include "git.h"
#include "analyze.h"
#include "prof.h"
#include "conv.h"
#include "flags.h"
#include "asmv.h"
#include "fixadv.h"
#include <copyfile.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <dispatch/dispatch.h>
App G;
#define SIDE_HDR 26.0
#define SIDE_ROW 20.0
#define OV_ROW 30.0
static void manual_open(void);
static int proc_limit(void);
MemInfo MI;
static void redraw_edit(void);
static void nav_go(int dir);
static void watch_doc(Doc *d);
static void unwatch(Doc *d);
static void watch_ignore_save(Doc *d);
static int is_regex_query(const char *q);
static int64_t regex_find(Doc *d, uint64_t from, int dir, uint64_t *mlen);
static int64_t visual_lines(Doc *d);
static void wrap_sync(void);
static void parked_edit(Doc *d, uint64_t at, uint64_t del, uint64_t ins, int64_t L0, int64_t old_last, int64_t new_last);
static int parked_any(Doc *d);
static void fold_reveal(Doc *d, int64_t L);
static void show_docs(Doc *d, uint64_t off);
static void watchdog_arm(void);
static void term_send(const char *s, size_t n);
static int term_tab(void);
static void panel_show(int tab, int focus);
static void term_mouse_sel(double x, double y, int clicks, int drag);
static void term_wheel(double dy);
static void lldb_line(const char *line);
static void sync_side_sel(void);
void msg(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(G.msg, sizeof(G.msg), fmt, ap);
    va_end(ap);
    G.msg_until = now_ms() + 7000;
}
uint64_t PROB_GEN = 1, PROB_SIG;
void str_catn(Str *b, const char *s, size_t n) {
    if (!b->s || b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 256;
        while (nc < b->n + n + 1) nc *= 2;
        b->s = xrealloc(b->s, nc);
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
void str_cat(Str *b, const char *s) { str_catn(b, s, strlen(s)); }
void str_q(Str *b, const char *s) {
    str_cat(b, "'");
    for (; *s; s++) {
        if (*s == '\'') str_cat(b, "'\\''");
        else str_catn(b, s, 1);
    }
    str_cat(b, "'");
}
static void fmt_num(char *out, size_t cap, uint64_t v) {
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "%llu", (unsigned long long)v);
    size_t o = 0;
    for (int i = 0; i < n && o + 2 < cap; i++) {
        if (i && (n - i) % 3 == 0) out[o++] = ',';
        out[o++] = tmp[i];
    }
    out[o] = 0;
}
static void fmt_size(char *out, size_t cap, uint64_t b) {
    if (b < 1024) snprintf(out, cap, "%llu B", (unsigned long long)b);
    else if (b < (1u << 20)) snprintf(out, cap, "%.1f KB", b / 1024.0);
    else if (b < (1ull << 30)) snprintf(out, cap, "%.1f MB", b / 1048576.0);
    else snprintf(out, cap, "%.2f GB", b / 1073741824.0);
}
Doc *app_doc(void) { return (G.cur >= 0 && G.cur < G.ndocs) ? G.docs[G.cur] : NULL; }
static inline uint64_t sel_a(Doc *d) { return PAP_MIN(d->cur, d->anchor); }
static inline uint64_t sel_b(Doc *d) { return PAP_MAX(d->cur, d->anchor); }
int64_t cols_in(const char *s, size_t n, int64_t col) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\t') col = (col / TABW + 1) * TABW;
        else if ((c & 0xC0) != 0x80 && c != '\r') col++;
    }
    return col;
}
int64_t col_of_off(Doc *d, uint64_t off) {
    uint64_t ls = doc_line_start(d, doc_line_of(d, off));
    char buf[65536];
    int64_t col = 0;
    uint64_t p = ls;
    while (p < off) {
        uint64_t k = PAP_MIN((uint64_t)sizeof(buf), off - p);
        doc_read(d, p, k, buf);
        col = cols_in(buf, k, col);
        p += k;
    }
    return col;
}
static uint64_t vis_line_end(Doc *d, uint64_t L) {
    uint64_t le = doc_line_end(d, L), ls = doc_line_start(d, L);
    if (le > ls && doc_byte(d, le - 1) == '\r') le--;
    return le;
}
static uint64_t off_of_col(Doc *d, uint64_t L, int64_t want) {
    uint64_t ls = doc_line_start(d, L), le = vis_line_end(d, L);
    char buf[65536];
    int64_t col = 0;
    uint64_t p = ls;
    while (p < le) {
        uint64_t k = PAP_MIN((uint64_t)sizeof(buf), le - p);
        doc_read(d, p, k, buf);
        for (uint64_t i = 0; i < k; i++) {
            unsigned char c = (unsigned char)buf[i];
            if ((c & 0xC0) == 0x80) continue;
            if (col >= want) return p + i;
            int64_t next = c == '\t' ? (col / TABW + 1) * TABW : col + 1;
            if (next > want) return (want - col <= next - want) ? p + i : p + i + 1;
            col = next;
        }
        p += k;
    }
    return le;
}
static char WB[LINE_CAP];
static int WBRK[LINE_CAP + 2];
static int line_segments(Doc *d, uint64_t L, int *n, int *ind) {
    uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
    *n = (int)doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)LINE_CAP), WB);
    return wrap_breaks(WB, *n, d->wrap_cols, WBRK, LINE_CAP + 2, ind);
}
static int seg_of(int rows, int rel) {
    int k = 0;
    while (k + 1 < rows && WBRK[k + 1] <= rel) k++;
    return k;
}
static void off_rowcol(Doc *d, uint64_t off, int64_t *row, int64_t *vcol) {
    uint64_t L = doc_line_of(d, off);
    *row = app_line_to_row(d, (int64_t)L);
    if (!wrap_extra(d, (int64_t)L)) { *vcol = col_of_off(d, off); return; }
    int n, ind;
    int rows = line_segments(d, L, &n, &ind);
    int rel = (int)PAP_MIN(off - doc_line_start(d, L), (uint64_t)n);
    int k = seg_of(rows, rel);
    *row += k;
    *vcol = (k ? ind : 0) + cols_in(WB, (size_t)rel, 0) - cols_in(WB, (size_t)WBRK[k], 0);
}
static int row_bounds(Doc *d, uint64_t off, uint64_t *a, uint64_t *b) {
    uint64_t L = doc_line_of(d, off);
    if (!wrap_extra(d, (int64_t)L)) return 0;
    int n, ind;
    int rows = line_segments(d, L, &n, &ind);
    uint64_t ls = doc_line_start(d, L);
    int k = seg_of(rows, (int)PAP_MIN(off - ls, (uint64_t)n));
    int e = WBRK[k + 1];
    if (k + 1 < rows) { e--; while (e > WBRK[k] && ((unsigned char)WB[e] & 0xC0) == 0x80) e--; }
    else while (e > WBRK[k] && WB[e - 1] == '\r') e--;
    *a = ls + (uint64_t)WBRK[k];
    *b = ls + (uint64_t)e;
    return 1;
}
static uint64_t rowcol_off(Doc *d, int64_t row, int64_t vcol) {
    if (row < 0) return 0;
    int seg = 0;
    int64_t L = app_row_to_lineseg(d, row, &seg);
    if (L > (int64_t)d->lf) return d->len;
    if (!wrap_extra(d, L)) return off_of_col(d, (uint64_t)L, vcol);
    int n, ind;
    int rows = line_segments(d, (uint64_t)L, &n, &ind);
    if (seg >= rows) seg = rows - 1;
    int a = WBRK[seg], b = WBRK[seg + 1], last = seg + 1 == rows;
    if (last) while (b > a && WB[b - 1] == '\r') b--;
    uint64_t ls = doc_line_start(d, (uint64_t)L);
    int64_t col = cols_in(WB, (size_t)a, 0);
    int64_t want = col + PAP_MAX((int64_t)0, vcol - (seg ? ind : 0));
    for (int i = a; i < b; i++) {
        unsigned char c = (unsigned char)WB[i];
        if ((c & 0xC0) == 0x80) continue;
        if (col >= want) return ls + (uint64_t)i;
        int64_t next = c == '\t' ? (col / TABW + 1) * TABW : col + 1;
        if (next > want) return ls + (uint64_t)((want - col <= next - want) ? i : i + 1);
        col = next;
    }
    if (!last) {
        int e = b - 1;
        while (e > a && ((unsigned char)WB[e] & 0xC0) == 0x80) e--;
        return ls + (uint64_t)e;
    }
    return ls + (uint64_t)b;
}
void app_off_xy(Doc *d, uint64_t off, double *x, double *y) {
    int64_t row, vcol;
    off_rowcol(d, off, &row, &vcol);
    *x = G.r_text.x + (double)vcol * G.cw - d->sx;
    *y = G.r_text.y + (double)row * G.lh - d->sy;
}
static int wrap_width(void) { return PAP_MAX(20, (int)(G.r_text.w / G.cw) - 1); }
static void wrap_sync(void) {
    Doc *d = app_doc();
    if (!d || !d->wrap || G.r_text.w <= 0 || G.cw <= 0) return;
    int W = wrap_width();
    if (d->wrap_cols == W) return;
    int64_t trow = (int64_t)(d->sy / G.lh);
    double frac = d->sy - (double)trow * G.lh;
    int seg = 0;
    int64_t L = app_row_to_lineseg(d, trow, &seg);
    wrap_build(d, W);
    if (L >= 0 && L <= (int64_t)d->lf) d->sy = (double)(app_line_to_row(d, L) + PAP_MIN(seg, wrap_extra(d, L))) * G.lh + frac;
    d->sx = 0;
}
static void set_wrap(Doc *d, int on) {
    if (!d || !!d->wrap == !!on) return;
    int64_t trow = (int64_t)(d->sy / G.lh);
    int64_t L = app_row_to_line(d, trow);
    d->wrap = on;
    d->wrap_cols = 0;
    d->nw = 0;
    d->sx = 0;
    app_layout();
    if (L >= 0 && L <= (int64_t)d->lf) d->sy = (double)app_line_to_row(d, L) * G.lh;
    d->want_col = -1;
}
void app_resize(double w, double h) { G.w = w / UZ; G.h = h / UZ; }
static void editor_rects(PRect r, Doc *d) {
    G.r_edit = r;
    int digits = 3;
    if (d) {
        uint64_t n = doc_line_count(d);
        int k = 1;
        while (n >= 10) { n /= 10; k++; }
        digits = PAP_MAX(3, k);
    }
    double gauto = digits * (G.cw * 0.84) + 44, gmin = digits * (G.cw * 0.84) + 12;
    G.gutter_w = d ? (G.gutter_set > 0 ? PAP_CLAMP(G.gutter_set, gmin, PAP_MAX(gmin, r.w * 0.5)) : gauto) : 0;
    double bw = d && !d->tool ? PAP_MIN(git_blame_w(d), r.w * 0.4) : 0;
    G.r_blame = rect(r.x, r.y, bw, r.h);
    r.x += bw;
    r.w -= bw;
    G.r_gutter = rect(r.x, r.y, G.gutter_w, r.h);
    G.r_text = rect(r.x + G.gutter_w + 6, r.y, PAP_MAX(0, r.w - G.gutter_w - 6 - 11), r.h);
    G.r_vbar = rect(r.x + r.w - 11, r.y, 11, r.h);
}
#define PANE_HDR 22
static void panes_layout(void) {
    PRect A = G.r_editors;
    if (G.npane < 2) {
        G.pane[0].hdr = rect(A.x, A.y, A.w, 0);
        G.pane[0].r = A;
        G.pane[1].hdr = G.pane[1].r = rect(0, 0, 0, 0);
        return;
    }
    PRect pr[2];
    if (G.split_stack) {
        double h0 = PAP_CLAMP(floor(A.h * G.split_frac), PANE_HDR + 40, PAP_MAX(PANE_HDR + 40, A.h - PANE_HDR - 41));
        pr[0] = rect(A.x, A.y, A.w, h0);
        pr[1] = rect(A.x, A.y + h0 + 1, A.w, PAP_MAX(0, A.h - h0 - 1));
    } else {
        double w0 = PAP_CLAMP(floor(A.w * G.split_frac), 160, PAP_MAX(160, A.w - 161));
        pr[0] = rect(A.x, A.y, w0, A.h);
        pr[1] = rect(A.x + w0 + 1, A.y, PAP_MAX(0, A.w - w0 - 1), A.h);
    }
    for (int i = 0; i < 2; i++) {
        G.pane[i].hdr = rect(pr[i].x, pr[i].y, pr[i].w, PANE_HDR);
        G.pane[i].r = rect(pr[i].x, pr[i].y + PANE_HDR, pr[i].w, PAP_MAX(0, pr[i].h - PANE_HDR));
    }
}
static int gutter_edge_hit(double x, double y) {
    if (!app_doc() || G.r_gutter.w <= 0) return 0;
    return fabs(x - (G.r_gutter.x + G.r_gutter.w + 1)) <= 3 && y >= G.r_gutter.y && y < G.r_gutter.y + G.r_gutter.h;
}
static double side_edge(void) { return G.side_right ? G.r_side.x - 0.5 : G.r_side.x + G.r_side.w; }
static int panel_edge_hit(double x, double y) {
    if (!G.show_panel || G.r_panel.w <= 0 || G.r_panel.h <= 0) return 0;
    if (G.panel_right) return fabs(x - G.r_panel.x) <= 4 && y > G.r_panel.y;
    return fabs(y - G.r_panel.y) <= 4 && x > G.r_panel.x && x < G.r_panel.x + G.r_panel.w;
}
void app_layout(void) {
    if (G.pane_inactive) return;
    asm_poll();
    const double TB = 30, ST = 22, HDR = 30;
    double W = G.w, H = G.h;
    G.tool_w = app_toolbar_w();
    G.r_tool = rect(0, 0, W, TB);
    G.r_status = rect(0, H - ST, W, ST);
    double top = TB, bot = H - ST;
    double sw = G.show_side ? PAP_CLAMP(G.side_w, 120, PAP_MAX(120, W * 0.6)) : 0;
    G.r_side = rect(G.side_right ? W - sw : 0, top, sw, bot - top);
    double mx = !G.side_right && sw ? sw + 1 : 0, mw = W - (sw ? sw + 1 : 0);
    G.r_main = rect(mx, top, mw, bot - top);
    double pw = G.show_panel && G.panel_right ? PAP_CLAMP(G.panel_w, 380, PAP_MAX(380, mw - 300)) : 0;
    double ew = mw - (pw ? pw + 1 : 0);
    double y = top;
    double tl = G.side_right ? 0 : mx, tr = W - (G.tool_w > 0 ? G.tool_w : 260) - 12;
    G.r_tabs = rect(tl, 0, G.ndocs > 0 ? PAP_MAX(0, tr - tl) : 0, TB);
    double ph = 0;
    if (G.show_panel && !G.panel_right) {
        double maxp = (bot - y) - 80;
        ph = PAP_CLAMP(G.panel_h, 90, PAP_MAX(90, maxp));
        if (ph > bot - y) ph = PAP_MAX(0, bot - y);
    }
    if (G.panel_right) {
        G.r_panel = rect(mx + ew + (pw ? 1 : 0), top, pw, pw ? bot - top : 0);
        G.r_panel_hdr = rect(G.r_panel.x, top, pw, pw ? HDR : 0);
        G.r_con = rect(G.r_panel.x, top + HDR, pw, pw ? bot - top - HDR : 0);
    } else {
        G.r_panel = rect(mx, bot - ph, mw, ph);
        G.r_panel_hdr = rect(mx, bot - ph, mw, ph ? HDR : 0);
        G.r_con = rect(mx, bot - ph + HDR, mw, ph > HDR ? ph - HDR : 0);
    }
    if (G.r_con.h > 30 && G.cw > 0) run_resize((int)((G.r_con.h - 12) / G.lh), (int)((G.r_con.w - 24) / G.cw));
    G.r_editors = rect(mx, y, ew, PAP_MAX(0, (bot - ph) - y));
    panes_layout();
    editor_rects(G.pane[G.fpane].r, app_doc());
    wrap_sync();
}
static double app_max_sy(Doc *d) {
    return PAP_MAX(0.0, (double)visual_lines(d) * G.lh - G.r_text.h * 0.5);
}
static void clamp_scroll(Doc *d) {
    double my = app_max_sy(d);
    if (d->sy > my) d->sy = my;
    if (d->sy < 0) d->sy = 0;
    double mxs = PAP_MAX(0.0, G.max_sx);
    if (d->sx > mxs) d->sx = mxs;
    if (d->sx < 0) d->sx = 0;
}
int app_vbar(Doc *d, double *ty, double *th) {
    double view = G.r_text.h, my = app_max_sy(d);
    if (my <= 0 || view <= 0) return 0;
    double track = G.r_vbar.h - 6;
    double t = PAP_MAX(30.0, track * view / (my + view));
    if (t > track) t = track;
    *th = t;
    *ty = G.r_vbar.y + 3 + (track - t) * (d->sy / my);
    return 1;
}
void ensure_visible(Doc *d) {
    app_layout();
    double th = G.r_text.h, tw = G.r_text.w;
    if (th <= 0) return;
    uint64_t L = doc_line_of(d, d->cur);
    fold_reveal(d, (int64_t)L);
    int64_t row, vcol;
    off_rowcol(d, d->cur, &row, &vcol);
    double y = (double)row * G.lh;
    double margin = th > G.lh * 6 ? G.lh : 0;
    if (y < d->sy + margin) d->sy = PAP_MAX(0.0, y - margin);
    else if (y + G.lh > d->sy + th - margin) d->sy = y + G.lh - th + margin;
    if (d->wrap) { d->sx = 0; return; }
    double x = (double)vcol * G.cw;
    if (x < d->sx) d->sx = PAP_MAX(0.0, x - tw / 3);
    else if (x + G.cw * 2 > d->sx + tw) d->sx = x - tw + tw / 3;
    if (d->sx > G.max_sx) G.max_sx = d->sx;
    if (d->sx < 0) d->sx = 0;
}
static void center_line(Doc *d, uint64_t L) {
    app_layout();
    fold_reveal(d, (int64_t)L);
    d->sy = (double)app_line_to_row(d, (int64_t)L) * G.lh - G.r_text.h / 2 + G.lh;
    clamp_scroll(d);
}
static void view_save(View *v, Doc *d) {
    v->cur = d->cur; v->anchor = d->anchor; v->want_col = d->want_col; v->sy = d->sy; v->sx = d->sx;
    v->wrap = d->wrap; v->wrap_cols = d->wrap_cols;
    v->wl = d->wl; v->wx = d->wx; v->nw = d->nw; v->capw = d->capw; v->wsum = d->wsum; v->capws = d->capws;
}
static void view_load(Doc *d, const View *v) {
    d->cur = v->cur; d->anchor = v->anchor; d->want_col = v->want_col; d->sy = v->sy; d->sx = v->sx;
    d->wrap = v->wrap; d->wrap_cols = v->wrap_cols;
    d->wl = v->wl; d->wx = v->wx; d->nw = v->nw; d->capw = v->capw; d->wsum = v->wsum; d->capws = v->capws;
}
void pane_unpark(int p) {
    if (!G.pane[p].vdoc) return;
    free(G.pane[p].v.wl);
    free(G.pane[p].v.wx);
    free(G.pane[p].v.wsum);
    memset(&G.pane[p].v, 0, sizeof(View));
    G.pane[p].vdoc = NULL;
}
static void *memdup_n(const void *s, size_t n) {
    if (!s || !n) return NULL;
    void *p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}
static void pane_bind(int p) {
    Doc *d = G.pane[p].doc;
    if (!d || d->vp == p + 1) return;
    int q = d->vp - 1;
    if (q >= 0 && q < G.npane && q != p && G.pane[q].doc == d) {
        view_save(&G.pane[q].v, d);
        G.pane[q].vdoc = d;
        if (G.pane[p].vdoc == d) {
            view_load(d, &G.pane[p].v);
            memset(&G.pane[p].v, 0, sizeof(View));
            G.pane[p].vdoc = NULL;
        } else {
            const View *o = &G.pane[q].v;
            d->wl = memdup_n(o->wl, (size_t)o->nw * sizeof(int64_t));
            d->wx = memdup_n(o->wx, (size_t)o->nw * sizeof(int32_t));
            d->wsum = o->wsum ? memdup_n(o->wsum, (size_t)(o->nw + 1) * sizeof(int64_t)) : NULL;
            d->capw = o->nw;
            d->capws = o->wsum ? o->nw + 1 : 0;
        }
    } else if (G.pane[p].vdoc == d) {
        free(d->wl);
        free(d->wx);
        free(d->wsum);
        view_load(d, &G.pane[p].v);
        memset(&G.pane[p].v, 0, sizeof(View));
        G.pane[p].vdoc = NULL;
    }
    d->vp = p + 1;
}
static int doc_index(Doc *d) {
    for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == d) return i;
    return -1;
}
void pane_set_doc(int p, Doc *d) {
    if (G.pane[p].doc != d) {
        pane_unpark(p);
        G.pane[p].doc = d;
        G.pane[p].max_sx = 0;
    }
    pane_bind(p);
    if (p != G.fpane && G.pane[G.fpane].doc) pane_bind(G.fpane);
}
static int parked_any(Doc *d) { return G.npane > 1 && (G.pane[0].vdoc == d || G.pane[1].vdoc == d); }
static void parked_edit(Doc *d, uint64_t at, uint64_t del, uint64_t ins, int64_t L0, int64_t old_last, int64_t new_last) {
    for (int q = 0; q < G.npane; q++) {
        if (G.pane[q].vdoc != d) continue;
        View *v = &G.pane[q].v;
        uint64_t *pos[2] = { &v->cur, &v->anchor };
        for (int k = 0; k < 2; k++) {
            uint64_t x = *pos[k];
            if (del) { if (x > at + del) x -= del; else if (x > at) x = at; }
            if (ins && x > at) x += ins;
            *pos[k] = x;
        }
        View live;
        view_save(&live, d);
        view_load(d, v);
        int64_t top = app_row_to_line(d, (int64_t)(d->sy / G.lh));
        if (d->wrap && d->wrap_cols) wrap_edit(d, L0, old_last, new_last);
        int64_t dl = new_last - old_last;
        if (dl && L0 < top) d->sy = PAP_MAX(0.0, d->sy + (double)dl * G.lh);
        view_save(v, d);
        view_load(d, &live);
    }
}
void pane_focus(int p) {
    if (p == G.fpane || p < 0 || p >= G.npane) return;
    Doc *od = app_doc();
    if (od) mc_clear(od);
    snip_end();
    comp_close();
    G.fpane = p;
    Doc *d = G.pane[p].doc;
    G.cur = d ? doc_index(d) : -1;
    if (d) pane_bind(p);
    G.focus = FOCUS_EDITOR;
    G.max_sx = G.pane[p].max_sx;
    app_layout();
    update_title();
    sync_side_sel();
}
void split_toggle(void) {
    if (G.npane == 2) {
        int k = G.fpane, o = 1 - k;
        G.pane[k].max_sx = G.max_sx;
        pane_unpark(o);
        if (k == 1) G.pane[0] = G.pane[1];
        memset(&G.pane[1], 0, sizeof(Pane));
        G.npane = 1;
        G.fpane = 0;
        for (int i = 0; i < G.ndocs; i++) G.docs[i]->vp = G.docs[i] == G.pane[0].doc ? 1 : 0;
        msg("One editor");
    } else {
        Doc *d = app_doc();
        if (!d) { msg("Open a file first"); return; }
        G.pane[0].max_sx = G.max_sx;
        memset(&G.pane[1], 0, sizeof(Pane));
        G.pane[1].doc = d;
        G.npane = 2;
        pane_focus(1);
        msg("Split editor: the tabs open files in the focused side, ⌃⌘O switches sides");
    }
    app_layout();
}
static struct { int on, p, cur; PRect r_edit, r_gutter, r_text, r_vbar, r_blame; double gutter_w, max_sx; } PC;
void app_pane_begin(int p) {
    PC.on = 0;
    if (p == G.fpane || p < 0 || p >= G.npane) return;
    PC.on = 1;
    PC.p = p;
    PC.cur = G.cur;
    PC.r_edit = G.r_edit; PC.r_gutter = G.r_gutter; PC.r_text = G.r_text; PC.r_vbar = G.r_vbar; PC.r_blame = G.r_blame;
    PC.gutter_w = G.gutter_w;
    PC.max_sx = G.max_sx;
    Doc *d = G.pane[p].doc;
    G.cur = d ? doc_index(d) : -1;
    if (d) pane_bind(p);
    editor_rects(G.pane[p].r, d);
    G.max_sx = G.pane[p].max_sx;
    if (d) { wrap_sync(); clamp_scroll(d); }
    G.pane_inactive = 1;
}
void app_pane_end(void) {
    if (!PC.on) return;
    PC.on = 0;
    G.pane[PC.p].max_sx = G.max_sx;
    G.pane_inactive = 0;
    G.cur = PC.cur;
    G.r_edit = PC.r_edit; G.r_gutter = PC.r_gutter; G.r_text = PC.r_text; G.r_vbar = PC.r_vbar; G.r_blame = PC.r_blame;
    G.gutter_w = PC.gutter_w;
    G.max_sx = PC.max_sx;
    if (G.pane[G.fpane].doc) pane_bind(G.fpane);
}
int64_t app_line_to_row(Doc *d, int64_t L) {
    int wr = d->wrap && d->nw;
    int64_t row = L;
    for (int i = 0; i < d->nfold; i++) {
        if (d->fe[i] < L) {
            row -= d->fe[i] - d->fs[i];
            if (wr) row -= wrap_before(d, d->fe[i] + 1) - wrap_before(d, d->fs[i] + 1);
        } else if (d->fs[i] < L) { row -= L - d->fs[i]; L = d->fs[i]; break; }
        else break;
    }
    if (wr) row += wrap_before(d, L);
    return row;
}
static int64_t fold_header(Doc *d, int64_t L) {
    for (int i = 0; i < d->nfold && d->fs[i] < L; i++) if (L <= d->fe[i]) return d->fs[i];
    return L;
}
int64_t app_row_to_lineseg(Doc *d, int64_t row, int *seg) {
    if (seg) *seg = 0;
    if (!(d->wrap && d->nw)) {
        int64_t L = row;
        for (int i = 0; i < d->nfold; i++) {
            if (d->fs[i] < L) L += d->fe[i] - d->fs[i];
            else break;
        }
        return L;
    }
    if (row < 0) return row;
    int64_t total = visual_lines(d);
    if (row >= total) return (int64_t)d->lf + 1 + (row - total);
    int64_t lo = 0, hi = (int64_t)d->lf;
    while (lo < hi) {
        int64_t mid = lo + (hi - lo + 1) / 2;
        if (app_line_to_row(d, mid) <= row) lo = mid;
        else hi = mid - 1;
    }
    int64_t L = fold_header(d, lo);
    if (seg) *seg = (int)(row - app_line_to_row(d, L));
    return L;
}
int64_t app_row_to_line(Doc *d, int64_t row) { return app_row_to_lineseg(d, row, NULL); }
int64_t app_fold_at(Doc *d, int64_t L) {
    for (int i = 0; i < d->nfold; i++) if (d->fs[i] == L) return i;
    return -1;
}
int64_t app_visual_lines(Doc *d);
int64_t app_visual_lines(Doc *d) { return visual_lines(d); }
static int64_t visual_lines(Doc *d) {
    int64_t n = (int64_t)doc_line_count(d);
    for (int i = 0; i < d->nfold; i++) n -= d->fe[i] - d->fs[i];
    if (d->wrap && d->nw) {
        n += wrap_before(d, (int64_t)d->lf + 1);
        for (int i = 0; i < d->nfold; i++) n -= wrap_before(d, d->fe[i] + 1) - wrap_before(d, d->fs[i] + 1);
    }
    return n;
}
static void fold_remove(Doc *d, int i) {
    memmove(d->fs + i, d->fs + i + 1, (size_t)(d->nfold - i - 1) * sizeof(int64_t));
    memmove(d->fe + i, d->fe + i + 1, (size_t)(d->nfold - i - 1) * sizeof(int64_t));
    d->nfold--;
}
static void fold_reveal(Doc *d, int64_t L) {
    for (int i = 0; i < d->nfold; i++)
        if (d->fs[i] < L && L <= d->fe[i]) { fold_remove(d, i); i--; }
}
static int fold_add(Doc *d, int64_t s0, int64_t e0) {
    if (e0 <= s0) return 0;
    for (int i = 0; i < d->nfold; i++) {
        if (d->fs[i] >= s0 && d->fe[i] <= e0) { fold_remove(d, i); i--; continue; }
        if (!(d->fe[i] < s0 || d->fs[i] > e0)) return 0;
    }
    if (d->nfold + 1 > d->capfold) {
        d->capfold = d->capfold ? d->capfold * 2 : 16;
        d->fs = xrealloc(d->fs, (size_t)d->capfold * sizeof(int64_t));
        d->fe = xrealloc(d->fe, (size_t)d->capfold * sizeof(int64_t));
    }
    int i = d->nfold;
    while (i > 0 && d->fs[i - 1] > s0) { d->fs[i] = d->fs[i - 1]; d->fe[i] = d->fe[i - 1]; i--; }
    d->fs[i] = s0;
    d->fe[i] = e0;
    d->nfold++;
    return 1;
}
static void fold_adjust_insert(Doc *d, uint64_t off, const char *s, size_t n) {
    if (!d->nfold) return;
    int64_t k = (int64_t)pap_count_nl(s, n);
    if (!k) return;
    int64_t L = (int64_t)doc_line_of(d, off);
    for (int i = 0; i < d->nfold; i++) {
        if (d->fs[i] > L) { d->fs[i] += k; d->fe[i] += k; }
        else if (L <= d->fe[i]) d->fe[i] += k;
    }
}
static void fold_adjust_delete(Doc *d, uint64_t a, uint64_t b) {
    if (!d->nfold) return;
    int64_t L1 = (int64_t)doc_line_of(d, a), L2 = (int64_t)doc_line_of(d, b), k = L2 - L1;
    if (!k) return;
    for (int i = 0; i < d->nfold; i++) {
        if (d->fs[i] > L2) { d->fs[i] -= k; d->fe[i] -= k; }
        else if (d->fe[i] >= L1) { fold_remove(d, i); i--; }
    }
}
static void fold_toggle(Doc *d) {
    int64_t L = (int64_t)doc_line_of(d, d->cur);
    int64_t f = app_fold_at(d, L);
    if (f >= 0) { fold_remove(d, (int)f); return; }
    for (int i = 0; i < d->nfold; i++)
        if (d->fs[i] < L && L <= d->fe[i]) { fold_remove(d, i); return; }
    int64_t last;
    if (struct_fold_range(d, L, &last) && fold_add(d, L, last)) {
        uint64_t ls = doc_line_start(d, (uint64_t)L);
        if (d->cur > doc_line_end(d, (uint64_t)L)) d->cur = d->anchor = ls;
    } else {
        msg("Nothing to fold here");
    }
}
int bp_has(Doc *d, int64_t L) {
    int lo = 0, hi = d->nbp - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (d->bp[m] == L) return 1;
        if (d->bp[m] < L) lo = m + 1;
        else hi = m - 1;
    }
    return 0;
}
static void bp_ensure(Doc *d, int n) {
    if (n <= d->capbp) return;
    int nc = d->capbp ? d->capbp * 2 : 16;
    while (nc < n) nc *= 2;
    d->bp = xrealloc(d->bp, (size_t)nc * sizeof(int64_t));
    d->bpcond = xrealloc(d->bpcond, (size_t)nc * sizeof(char *));
    d->bpoff = xrealloc(d->bpoff, (size_t)nc);
    d->capbp = nc;
}
static void bp_sync_debugger(Doc *d);
static void bp_toggle(Doc *d, int64_t L) {
    for (int i = 0; i < d->nbp; i++)
        if (d->bp[i] == L) {
            free(d->bpcond[i]);
            memmove(d->bp + i, d->bp + i + 1, (size_t)(d->nbp - i - 1) * sizeof(int64_t));
            memmove(d->bpcond + i, d->bpcond + i + 1, (size_t)(d->nbp - i - 1) * sizeof(char *));
            memmove(d->bpoff + i, d->bpoff + i + 1, (size_t)(d->nbp - i - 1));
            d->nbp--;
            bp_sync_debugger(d);
            return;
        }
    bp_ensure(d, d->nbp + 1);
    int i = d->nbp;
    while (i > 0 && d->bp[i - 1] > L) { d->bp[i] = d->bp[i - 1]; d->bpcond[i] = d->bpcond[i - 1]; d->bpoff[i] = d->bpoff[i - 1]; i--; }
    d->bp[i] = L;
    d->bpcond[i] = NULL;
    d->bpoff[i] = 0;
    d->nbp++;
    bp_sync_debugger(d);
}
static void bp_set_cond(Doc *d, int64_t L, const char *cond) {
    if (!bp_has(d, L)) bp_toggle(d, L);
    for (int i = 0; i < d->nbp; i++)
        if (d->bp[i] == L) {
            free(d->bpcond[i]);
            d->bpcond[i] = cond && *cond ? xstrdup(cond) : NULL;
        }
    bp_sync_debugger(d);
}
static int bp_index(Doc *d, int64_t L) {
    for (int i = 0; i < d->nbp; i++) if (d->bp[i] == L) return i;
    return -1;
}
int app_bp_off(Doc *d, int64_t L) {
    int i = bp_index(d, L);
    return G.bp_mute || (i >= 0 && d->bpoff[i]);
}
static void bp_enable(Doc *d, int64_t L, int on) {
    int i = bp_index(d, L);
    if (i < 0) return;
    d->bpoff[i] = !on;
    bp_sync_debugger(d);
}
static int bp_live(Doc *d, int64_t **lines, char ***conds) {
    *lines = xmalloc(sizeof(int64_t) * (size_t)(d->nbp + 2));
    *conds = xcalloc((size_t)(d->nbp + 2), sizeof(char *));
    int n = 0;
    for (int i = 0; i < d->nbp && !G.bp_mute; i++)
        if (!d->bpoff[i]) { (*lines)[n] = d->bp[i]; (*conds)[n] = d->bpcond[i]; n++; }
    return n;
}
const char *app_bp_cond(Doc *d, int64_t L) {
    for (int i = 0; i < d->nbp; i++) if (d->bp[i] == L) return d->bpcond ? d->bpcond[i] : NULL;
    return NULL;
}
static void bp_adjust_insert(Doc *d, uint64_t off, const char *s, size_t n) {
    if (!d->nbp) return;
    int64_t k = (int64_t)pap_count_nl(s, n);
    if (!k) return;
    int64_t L = (int64_t)doc_line_of(d, off);
    int at_bol = off == doc_line_start(d, (uint64_t)L);
    for (int i = 0; i < d->nbp; i++)
        if (d->bp[i] > L || (d->bp[i] == L && at_bol)) d->bp[i] += k;
}
static void bp_adjust_delete(Doc *d, uint64_t a, uint64_t b) {
    if (!d->nbp) return;
    int64_t L1 = (int64_t)doc_line_of(d, a), L2 = (int64_t)doc_line_of(d, b), k = L2 - L1;
    if (!k) return;
    int o = 0;
    for (int i = 0; i < d->nbp; i++) {
        int64_t v = d->bp[i];
        if ((v > L1 && v <= L2) || (v > L2 && o && d->bp[o - 1] == v - k)) { free(d->bpcond[i]); continue; }
        if (v > L2) v -= k;
        d->bp[o] = v;
        d->bpcond[o] = d->bpcond[i];
        d->bpoff[o] = d->bpoff[i];
        o++;
    }
    d->nbp = o;
}
static uint64_t next_char(Doc *d, uint64_t off) {
    if (off >= d->len) return d->len;
    if (doc_byte(d, off) == '\r' && doc_byte(d, off + 1) == '\n') return off + 2;
    off++;
    while (off < d->len && (doc_byte(d, off) & 0xC0) == 0x80) off++;
    return off;
}
static uint64_t prev_char(Doc *d, uint64_t off) {
    if (!off) return 0;
    if (off >= 2 && doc_byte(d, off - 1) == '\n' && doc_byte(d, off - 2) == '\r') return off - 2;
    off--;
    while (off > 0 && (doc_byte(d, off) & 0xC0) == 0x80) off--;
    return off;
}
static int cclass(int c) {
    if (c < 0) return -1;
    if (c == ' ' || c == '\t' || c == '\r') return 0;
    if (c == '\n') return 3;
    if (isalnum(c) || c == '_' || c >= 0x80) return 1;
    return 2;
}
static uint64_t word_left(Doc *d, uint64_t off) {
    while (off > 0 && cclass(doc_byte(d, off - 1)) == 0) off--;
    if (!off) return 0;
    int k = cclass(doc_byte(d, off - 1));
    if (k == 3) return off - 1;
    while (off > 0 && cclass(doc_byte(d, off - 1)) == k) off--;
    return off;
}
static uint64_t word_right(Doc *d, uint64_t off) {
    while (off < d->len && cclass(doc_byte(d, off)) == 0) off++;
    if (off >= d->len) return d->len;
    int k = cclass(doc_byte(d, off));
    if (k == 3) return off + 1;
    while (off < d->len && cclass(doc_byte(d, off)) == k) off++;
    return off;
}
static void word_at(Doc *d, uint64_t off, uint64_t *a, uint64_t *b) {
    int k = cclass(doc_byte(d, off));
    if ((k < 0 || k == 3) && off > 0) { off--; k = cclass(doc_byte(d, off)); }
    if (k < 0 || k == 3) { *a = *b = off; return; }
    uint64_t x = off, y = off;
    while (x > 0 && cclass(doc_byte(d, x - 1)) == k) x--;
    while (y < d->len && cclass(doc_byte(d, y)) == k) y++;
    *a = x;
    *b = y;
}
static uint64_t first_nonspace(Doc *d, uint64_t L) {
    uint64_t p = doc_line_start(d, L), le = doc_line_end(d, L);
    while (p < le) {
        int c = doc_byte(d, p);
        if (c != ' ' && c != '\t') break;
        p++;
    }
    return p;
}
static void set_cur(Doc *d, uint64_t off, int extend) {
    if (off > d->len) off = d->len;
    G.autopair_pending = 0;
    d->cur = off;
    if (!extend) d->anchor = off;
    d->coalesce = CO_NONE;
    d->want_col = -1;
    ensure_visible(d);
}
static void move_vert(Doc *d, int64_t dl, int extend) {
    if (!extend && has_sel(d)) {
        uint64_t p = dl < 0 ? sel_a(d) : sel_b(d);
        d->cur = d->anchor = p;
    }
    int64_t row, vcol;
    off_rowcol(d, d->cur, &row, &vcol);
    int64_t want = d->want_col >= 0 ? d->want_col : vcol;
    uint64_t off = rowcol_off(d, row + dl, want);
    d->cur = off;
    if (!extend) d->anchor = off;
    d->coalesce = CO_NONE;
    ensure_visible(d);
    d->want_col = want;
}
static int page_lines(void) {
    app_layout();
    return PAP_MAX(1, (int)(G.r_text.h / G.lh) - 2);
}
static void edit_begin(Doc *d, int kind) {
    if (G.mc_batch) return;
    if (kind != CO_NONE && d->coalesce == kind && d->coalesce_at == d->cur && !has_sel(d)) return;
    doc_push_undo(d);
}
static void edit_end(Doc *d, int kind) {
    d->coalesce = kind;
    d->coalesce_at = d->cur;
    d->want_col = -1;
    ensure_visible(d);
    lsp_doc_changed(d);
}
static void raw_delete(Doc *d, uint64_t a, uint64_t b) {
    if (a >= b) return;
    int wr = d->wrap && d->wrap_cols, pk = parked_any(d);
    int64_t L1 = wr || pk ? (int64_t)doc_line_of(d, a) : 0, L2 = wr || pk ? (int64_t)doc_line_of(d, b) : 0;
    bp_adjust_delete(d, a, b);
    fold_adjust_delete(d, a, b);
    doc_delete(d, a, b - a);
    if (wr) wrap_edit(d, L1, L2, L1);
    if (pk) parked_edit(d, a, b - a, 0, L1, L2, L1);
    snip_adjust_delete(d, a, b);
    d->cur = d->anchor = a;
}
static void raw_insert(Doc *d, uint64_t at, const char *s, size_t n) {
    int wr = d->wrap && d->wrap_cols, pk = parked_any(d);
    int64_t L = wr || pk ? (int64_t)doc_line_of(d, at) : 0, k = wr || pk ? (int64_t)pap_count_nl(s, n) : 0;
    bp_adjust_insert(d, at, s, n);
    fold_adjust_insert(d, at, s, n);
    doc_insert(d, at, s, n);
    if (wr) wrap_edit(d, L, L, L + k);
    if (pk) parked_edit(d, at, 0, n, L, L, L + k);
    snip_adjust_insert(d, at, n);
}
void ed_replace_sel(Doc *d, const char *s, size_t n, int kind) {
    edit_begin(d, kind);
    if (has_sel(d)) raw_delete(d, sel_a(d), sel_b(d));
    raw_insert(d, d->cur, s, n);
    d->cur += n;
    d->anchor = d->cur;
    edit_end(d, kind);
}
const char *indent_unit(Doc *d, int *n) {
    *n = d->use_tabs ? 1 : TABW;
    return d->use_tabs ? "\t" : "    ";
}
static void ed_backspace(Doc *d, int word, int to_bol) {
    if (has_sel(d)) {
        edit_begin(d, CO_NONE);
        raw_delete(d, sel_a(d), sel_b(d));
        edit_end(d, CO_NONE);
        return;
    }
    if (!d->cur) return;
    if (!word && !to_bol && G.autopair_pending > 0) {
        int p0 = doc_byte(d, d->cur - 1), n0 = doc_byte(d, d->cur);
        if ((p0 == '(' && n0 == ')') || (p0 == '[' && n0 == ']') || (p0 == '"' && n0 == '"') || (p0 == '\'' && n0 == '\'')) {
            G.autopair_pending--;
            edit_begin(d, CO_NONE);
            raw_delete(d, d->cur - 1, d->cur + 1);
            edit_end(d, CO_NONE);
            return;
        }
    }
    uint64_t a;
    if (to_bol) {
        uint64_t ls = doc_line_start(d, doc_line_of(d, d->cur));
        a = ls < d->cur ? ls : prev_char(d, d->cur);
    } else if (word) {
        a = word_left(d, d->cur);
    } else {
        a = prev_char(d, d->cur);
        uint64_t ls = doc_line_start(d, doc_line_of(d, d->cur));
        if (!d->use_tabs && d->cur > ls) {
            int64_t col = col_of_off(d, d->cur);
            int want = (int)((col - 1) % TABW) + 1, k = 0;
            while (k < want && d->cur - (uint64_t)k > ls && doc_byte(d, d->cur - (uint64_t)k - 1) == ' ') k++;
            if (k == want && k > 1) a = d->cur - (uint64_t)k;
        }
    }
    int kind = (word || to_bol) ? CO_NONE : CO_BACK;
    edit_begin(d, kind);
    raw_delete(d, a, d->cur);
    edit_end(d, kind);
}
static void ed_delete_fwd(Doc *d, int word, int to_eol) {
    if (has_sel(d)) { ed_backspace(d, 0, 0); return; }
    if (d->cur >= d->len) return;
    uint64_t b;
    if (to_eol) {
        uint64_t L = doc_line_of(d, d->cur), le = doc_line_end(d, L);
        b = le > d->cur ? le : next_char(d, d->cur);
    } else if (word) b = word_right(d, d->cur);
    else b = next_char(d, d->cur);
    int kind = (word || to_eol) ? CO_NONE : CO_FWD;
    edit_begin(d, kind);
    uint64_t at = d->cur;
    raw_delete(d, at, b);
    edit_end(d, kind);
}
static void ed_newline(Doc *d) {
    uint64_t at = sel_a(d);
    uint64_t L = doc_line_of(d, at), ls = doc_line_start(d, L);
    char lead[512];
    uint64_t n = doc_read(d, ls, PAP_MIN((uint64_t)sizeof(lead), at - ls), lead);
    char buf[700];
    size_t k = 0;
    buf[k++] = '\n';
    for (uint64_t i = 0; i < n && (lead[i] == ' ' || lead[i] == '\t') && k < 600; i++) buf[k++] = lead[i];
    int prev = -1;
    for (int64_t i = (int64_t)n - 1; i >= 0; i--)
        if (lead[i] != ' ' && lead[i] != '\t' && lead[i] != '\r') { prev = (unsigned char)lead[i]; break; }
    const char *opens = lang_get(d->lang)->indent_after[0] ? lang_get(d->lang)->indent_after : "{[(";
    size_t lk = k;
    if (prev > 0 && prev < 128 && strchr(opens, prev)) {
        int un;
        const char *u = indent_unit(d, &un);
        memcpy(buf + k, u, (size_t)un);
        k += (size_t)un;
    }
    size_t body = k;
    uint64_t b = sel_b(d), le = doc_line_end(d, L);
    int rest = 0, nextc = doc_byte(d, b);
    for (uint64_t p = b; p < le && !rest; p++) rest = doc_byte(d, p) != ' ' && doc_byte(d, p) != '\t';
    if (prev == '{' && lang_get(d->lang)->mode == LMODE_CODE && d->lang != LANG_NONE) {
        int need = nextc == '}';
        if (!rest) {
            need = 2;
            for (uint64_t M = L + 1; M <= d->lf && M < L + 2000; M++) {
                uint64_t ms = doc_line_start(d, M), me = doc_line_end(d, M), q = ms;
                while (q < me && (doc_byte(d, q) == ' ' || doc_byte(d, q) == '\t')) q++;
                if (q == me) continue;
                need = q - ms > lk - 1 || (q - ms == lk - 1 && doc_byte(d, q) == '}') ? 0 : 2;
                break;
            }
        }
        if (need && k + lk + 4 < sizeof(buf)) {
            memcpy(buf + k, buf, lk);
            k += lk;
            if (need == 2) {
                buf[k++] = '}';
                const char *id = lang_get(d->lang)->id;
                char t[16] = "";
                uint64_t q = ls;
                while (q < at && (doc_byte(d, q) == ' ' || doc_byte(d, q) == '\t')) q++;
                doc_read(d, q, PAP_MIN((uint64_t)15, at - q), t);
                t[PAP_MIN((uint64_t)15, at - q)] = 0;
                for (uint64_t M = L; !strcmp(t, "{") && M > 0 && M + 8 > L; M--) {
                    uint64_t ps = doc_line_start(d, M - 1), pe = doc_line_end(d, M - 1);
                    while (ps < pe && (doc_byte(d, ps) == ' ' || doc_byte(d, ps) == '\t')) ps++;
                    if (ps == pe) continue;
                    doc_read(d, ps, PAP_MIN((uint64_t)15, pe - ps), t);
                    t[PAP_MIN((uint64_t)15, pe - ps)] = 0;
                    if (!strncmp(t, "typedef ", 8)) memmove(t, t + 8, strlen(t + 8) + 1);
                    if (!strcmp(t, "{")) t[0] = 0;
                }
                if (!strcmp(t, "struct") || !strcmp(t, "enum") || !strcmp(t, "union")) strcat(t, " ");
                int agg = !strncmp(t, "struct ", 7) || !strncmp(t, "enum ", 5) || !strncmp(t, "union ", 6) || !strncmp(t, "class ", 6);
                if (agg && (!strcmp(id, "c") || !strcmp(id, "cpp")) && !memchr(lead, ')', (size_t)n)) buf[k++] = ';';
            }
        }
    }
    ed_replace_sel(d, buf, k, CO_NONE);
    if (k > body) { d->cur -= k - body; d->anchor = d->cur; }
}
int semi_lang(Doc *d) {
    const char *id = lang_get(d->lang)->id;
    return !strcmp(id, "c") || !strcmp(id, "cpp");
}
int stmt_start(Doc *d, uint64_t a) {
    uint64_t ls = doc_line_start(d, doc_line_of(d, a)), p = a;
    while (p > ls && (doc_byte(d, p - 1) == ' ' || doc_byte(d, p - 1) == '\t')) p--;
    if (p == ls) return 1;
    int c = doc_byte(d, p - 1);
    if (c == ';' || c == '{' || c == '}') return 1;
    char w[8];
    if (p - ls >= 6) { doc_read(d, p - 6, 6, w); w[6] = 0; if (!strcmp(w, "return") && (p - ls == 6 || !is_idc(doc_byte(d, p - 7)))) return 1; }
    if (p - ls >= 4) { doc_read(d, p - 4, 4, w); w[4] = 0; if (!strcmp(w, "else") && (p - ls == 4 || !is_idc(doc_byte(d, p - 5)))) return 1; }
    return 0;
}
int rest_blank(Doc *d, uint64_t b) {
    uint64_t le = doc_line_end(d, doc_line_of(d, b));
    for (uint64_t p = b; p < le; p++) if (doc_byte(d, p) != ' ' && doc_byte(d, p) != '\t') return 0;
    return 1;
}
static void line_span(Doc *d, uint64_t *L1, uint64_t *L2) {
    uint64_t a = sel_a(d), b = sel_b(d);
    *L1 = doc_line_of(d, a);
    *L2 = doc_line_of(d, b);
    if (b > a && *L2 > *L1 && b == doc_line_start(d, *L2)) (*L2)--;
}
static void select_lines(Doc *d, uint64_t L1, uint64_t L2) {
    d->anchor = doc_line_start(d, L1);
    d->cur = L2 < d->lf ? doc_line_start(d, L2 + 1) : d->len;
}
static void indent_lines(Doc *d, int dir) {
    uint64_t L1, L2;
    line_span(d, &L1, &L2);
    int un;
    const char *u = indent_unit(d, &un);
    doc_push_undo(d);
    for (uint64_t L = L2;; L--) {
        uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
        if (dir > 0) {
            if (le > ls) raw_insert(d, ls, u, (size_t)un);
        } else {
            uint64_t k = 0;
            if (doc_byte(d, ls) == '\t') k = 1;
            else while (k < TABW && ls + k < le && doc_byte(d, ls + k) == ' ') k++;
            if (k) raw_delete(d, ls, ls + k);
        }
        if (L == L1) break;
    }
    select_lines(d, L1, L2);
    edit_end(d, CO_NONE);
}
static const char *comment_token(int lang) { return lang_get(lang)->line[0]; }
static void toggle_comment(Doc *d) {
    const char *tok = comment_token(d->lang);
    if (!tok) { msg("No line comment syntax for %s", lang_label(d->lang)); return; }
    size_t tl = strlen(tok);
    uint64_t L1, L2;
    line_span(d, &L1, &L2);
    int all = 1, any = 0;
    uint64_t minind = UINT64_MAX;
    char buf[512];
    for (uint64_t L = L1; L <= L2; L++) {
        uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
        uint64_t n = doc_read(d, ls, PAP_MIN((uint64_t)sizeof(buf), le - ls), buf);
        uint64_t i = 0;
        while (i < n && (buf[i] == ' ' || buf[i] == '\t')) i++;
        if (i == n) continue;
        any = 1;
        if (i < minind) minind = i;
        if (n - i < tl || memcmp(buf + i, tok, tl) != 0) all = 0;
    }
    if (!any) return;
    doc_push_undo(d);
    for (uint64_t L = L2;; L--) {
        uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
        uint64_t n = doc_read(d, ls, PAP_MIN((uint64_t)sizeof(buf), le - ls), buf);
        uint64_t i = 0;
        while (i < n && (buf[i] == ' ' || buf[i] == '\t')) i++;
        if (i < n) {
            if (all) {
                uint64_t e = i + tl;
                if (e < n && buf[e] == ' ') e++;
                raw_delete(d, ls + i, ls + e);
            } else {
                char ins[16];
                snprintf(ins, sizeof(ins), "%s ", tok);
                raw_insert(d, ls + minind, ins, tl + 1);
            }
        }
        if (L == L1) break;
    }
    select_lines(d, L1, L2);
    edit_end(d, CO_NONE);
}
static void ed_tab(Doc *d, int back) {
    if (back || (has_sel(d) && doc_line_of(d, sel_a(d)) != doc_line_of(d, sel_b(d)))) {
        indent_lines(d, back ? -1 : 1);
        return;
    }
    if (d->use_tabs) ed_replace_sel(d, "\t", 1, CO_TYPE);
    else {
        int64_t col = col_of_off(d, sel_a(d));
        int n = TABW - (int)(col % TABW);
        ed_replace_sel(d, "    ", (size_t)n, CO_TYPE);
    }
}
static void ed_copy(Doc *d, int cut) {
    uint64_t a, b;
    if (has_sel(d)) { a = sel_a(d); b = sel_b(d); }
    else {
        uint64_t L = doc_line_of(d, d->cur);
        a = doc_line_start(d, L);
        b = L < d->lf ? doc_line_start(d, L + 1) : d->len;
    }
    if (a >= b) return;
    char *t = doc_text(d, a, b);
    plat_clipboard_set(t, b - a);
    free(t);
    if (cut) {
        edit_begin(d, CO_NONE);
        raw_delete(d, a, b);
        edit_end(d, CO_NONE);
    }
}
static void ed_paste(Doc *d) {
    size_t n = 0;
    char *s = plat_clipboard_get(&n);
    if (!s) return;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n') continue;
        s[o++] = s[i];
    }
    if (o) ed_replace_sel(d, s, o, CO_NONE);
    free(s);
}
void mc_clear(Doc *d) { d->nx = 0; }
void mc_add(Doc *d, uint64_t c, uint64_t a) {
    if ((c == d->cur && a == d->anchor)) return;
    for (int i = 0; i < d->nx; i++) if (d->xc[i] == c && d->xa[i] == a) return;
    if (d->nx + 1 > d->capx) {
        d->capx = d->capx ? d->capx * 2 : 16;
        d->xc = xrealloc(d->xc, (size_t)d->capx * sizeof(uint64_t));
        d->xa = xrealloc(d->xa, (size_t)d->capx * sizeof(uint64_t));
    }
    d->xc[d->nx] = c;
    d->xa[d->nx] = a;
    d->nx++;
}
SNT SN;
int app_snippet_stops(Doc *d, uint64_t *a, uint64_t *b, int *active, int cap) {
    if (SN.d != d) return 0;
    int k = 0;
    for (int i = 0; i < SN.n && k < cap; i++) {
        if (!SN.st[i].num) continue;
        a[k] = SN.st[i].a;
        b[k] = SN.st[i].b;
        active[k] = SN.st[i].num == SN.cur;
        k++;
    }
    return k;
}
typedef void (*SelOp)(Doc *d, const void *arg);
typedef struct { uint64_t c, a; int primary; } MSel;
static int msel_desc(const void *x, const void *y) {
    const MSel *p = x, *q = y;
    uint64_t pa = PAP_MIN(p->c, p->a), qa = PAP_MIN(q->c, q->a);
    return pa < qa ? 1 : pa > qa ? -1 : 0;
}
static void mc_apply(Doc *d, SelOp op, const void *arg, int edits) {
    int n = d->nx + 1;
    MSel *v = xmalloc(sizeof(MSel) * (size_t)n);
    v[0] = (MSel){ d->cur, d->anchor, 1 };
    for (int i = 0; i < d->nx; i++) v[i + 1] = (MSel){ d->xc[i], d->xa[i], 0 };
    qsort(v, (size_t)n, sizeof(MSel), msel_desc);
    if (edits) { doc_push_undo(d); G.mc_batch = 1; }
    for (int k = 0; k < n; k++) {
        uint64_t len0 = d->len;
        d->cur = v[k].c;
        d->anchor = v[k].a;
        d->want_col = -1;
        op(d, arg);
        v[k].c = d->cur;
        v[k].a = d->anchor;
        int64_t delta = (int64_t)d->len - (int64_t)len0;
        if (delta) for (int j = 0; j < k; j++) { v[j].c = (uint64_t)((int64_t)v[j].c + delta); v[j].a = (uint64_t)((int64_t)v[j].a + delta); }
    }
    G.mc_batch = 0;
    d->nx = 0;
    for (int k = 0; k < n; k++) if (v[k].primary) { d->cur = v[k].c; d->anchor = v[k].a; }
    for (int k = 0; k < n; k++) if (!v[k].primary) mc_add(d, v[k].c, v[k].a);
    free(v);
    d->coalesce = CO_NONE;
    ensure_visible(d);
}
static void op_insert(Doc *d, const void *arg) { const char *s = arg; ed_replace_sel(d, s, strlen(s), CO_NONE); }
static void op_backspace(Doc *d, const void *arg) { (void)arg; ed_backspace(d, 0, 0); }
static void op_delete(Doc *d, const void *arg) { (void)arg; ed_delete_fwd(d, 0, 0); }
static void op_newline(Doc *d, const void *arg) { (void)arg; ed_newline(d); }
static void op_move(Doc *d, const void *arg) {
    int id = (int)(intptr_t)arg, ext = (id & 0x100) != 0, base = id & 0xFF;
    switch (base) {
    case 1: set_cur(d, has_sel(d) && !ext ? sel_a(d) : prev_char(d, d->cur), ext); break;
    case 2: set_cur(d, has_sel(d) && !ext ? sel_b(d) : next_char(d, d->cur), ext); break;
    case 3: move_vert(d, -1, ext); break;
    case 4: move_vert(d, 1, ext); break;
    case 5: set_cur(d, word_left(d, d->cur), ext); break;
    case 6: set_cur(d, word_right(d, d->cur), ext); break;
    case 7: { uint64_t L = doc_line_of(d, d->cur), fn = first_nonspace(d, L); set_cur(d, d->cur == fn ? doc_line_start(d, L) : fn, ext); break; }
    case 8: set_cur(d, vis_line_end(d, doc_line_of(d, d->cur)), ext); break;
    }
}
static void mc_add_next(Doc *d) {
    if (!has_sel(d)) {
        uint64_t a, b;
        word_at(d, d->cur, &a, &b);
        if (b > a) { d->anchor = a; d->cur = b; }
        return;
    }
    uint64_t a = sel_a(d), b = sel_b(d);
    if (b - a > 4096) return;
    char *t = doc_text(d, a, b);
    uint64_t from = b;
    for (int i = 0; i < d->nx; i++) from = PAP_MAX(from, PAP_MAX(d->xc[i], d->xa[i]));
    int64_t r = doc_find(d, from, t, b - a, 1);
    for (int guard = 0; r >= 0 && guard < 4; guard++) {
        int dup = (uint64_t)r == a;
        for (int i = 0; i < d->nx; i++) if (PAP_MIN(d->xc[i], d->xa[i]) == (uint64_t)r) dup = 1;
        if (!dup) break;
        r = doc_find(d, (uint64_t)r + 1, t, b - a, 1);
    }
    if (r >= 0 && (uint64_t)r != a) {
        mc_add(d, d->cur, d->anchor);
        d->anchor = (uint64_t)r;
        d->cur = (uint64_t)r + (b - a);
        ensure_visible(d);
        msg("%d cursors", d->nx + 1);
    }
    free(t);
}
static void mc_select_all(Doc *d) {
    if (!has_sel(d)) mc_add_next(d);
    if (!has_sel(d)) return;
    uint64_t a = sel_a(d), b = sel_b(d);
    char *t = doc_text(d, a, b);
    d->nx = 0;
    uint64_t pos = 0;
    int count = 0;
    for (;;) {
        int64_t r = doc_find(d, pos, t, b - a, 0);
        if (r < 0 || count > 10000) break;
        if ((uint64_t)r != a) mc_add(d, (uint64_t)r + (b - a), (uint64_t)r);
        pos = (uint64_t)r + (b - a);
        count++;
    }
    free(t);
    msg("%d cursors", d->nx + 1);
}
void update_title(void) {
    Doc *d = app_doc();
    char t[1024];
    if (d) snprintf(t, sizeof(t), "%s%s — %s", d->name, doc_modified(d) ? " •" : "", G.proj ? G.proj->name : APP_NAME);
    else snprintf(t, sizeof(t), "%s", G.proj ? G.proj->name : APP_NAME);
    plat_set_title(t);
}
void switch_doc(int i) {
    G.hover_visible = G.hover_sticky = 0;
    if (i < 0 || i >= G.ndocs) return;
    G.cur = i;
    pane_set_doc(G.fpane, G.docs[i]);
    G.focus = FOCUS_EDITOR;
    G.max_sx = 0;
    update_title();
    sync_side_sel();
    page_note_doc();
}
int find_doc(const char *path) {
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->path && !strcmp(G.docs[i]->path, path)) return i;
    return -1;
}
static char ASSOC[64][2][32];
static int NASSOC;
static const char *name_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? dot + 1 : name;
}
static int assoc_lang(const char *name) {
    const char *e = name_ext(name);
    for (int i = 0; i < NASSOC; i++)
        if (!strcasecmp(ASSOC[i][0], e)) return lang_by_id(ASSOC[i][1]);
    return -1;
}
static int auto_wrap(int l) {
    const Lang *L = lang_get(l);
    return L->mode == LMODE_MARKDOWN || L->mode == LMODE_LATEX || !strcmp(L->id, "text");
}
static void doc_set_lang(Doc *d, int l) {
    if (l == d->lang) return;
    int w0 = auto_wrap(d->lang), w1 = auto_wrap(l);
    lsp_doc_closed(d);
    d->lang = l;
    if (w0 != w1 && d->len < PAP_READ_LIMIT) set_wrap(d, w1);
    if (d->path) lsp_doc_opened(d);
}
static int ext_mismatch(Doc *d, char *nn, size_t cap) {
    const Lang *L = lang_get(d->lang);
    if (!d->lang_set || d->lang == LANG_NONE || L->nexts < 1) return 0;
    const char *e = name_ext(d->name);
    for (int i = 0; i < L->nexts; i++) if (e != d->name && !strcasecmp(e, L->exts[i])) return 0;
    if (lang_from_name(d->name) == d->lang) return 0;
    int stem = e != d->name ? (int)(e - d->name - 1) : (int)strlen(d->name);
    snprintf(nn, cap, "%.*s.%s", stem, d->name, L->exts[0]);
    return 1;
}
static void offer_ext(Doc *d) {
    char nn[300], m[800], info[800], np[PATH_MAX];
    if (!d->path || !ext_mismatch(d, nn, sizeof(nn))) return;
    const Lang *L = lang_get(d->lang);
    snprintf(m, sizeof(m), "Rename “%s” to “%s”?", d->name, nn);
    snprintf(info, sizeof(info), "You set the language of this file to %s. With the .%s extension it opens as %s next time, in Rosetta Stoned and in other apps.", L->name, L->exts[0], L->name);
    int r = plat_alert(m, info, "Rename", "Keep the Name", NULL);
    d->lang_set = 0;
    if (r != 0) return;
    snprintf(np, sizeof(np), "%s", d->path);
    char *sl = strrchr(np, '/');
    if (!sl) return;
    snprintf(sl + 1, sizeof(np) - (size_t)(sl + 1 - np), "%s", nn);
    if (access(np, F_OK) == 0) { msg("“%s” already exists — the name was kept", nn); return; }
    if (rename(d->path, np) != 0) { msg("Rename failed: %s", strerror(errno)); return; }
    unwatch(d);
    lsp_doc_closed(d);
    free(d->path);
    free(d->name);
    d->path = xstrdup(np);
    d->name = xstrdup(nn);
    lsp_doc_opened(d);
    watch_doc(d);
    update_title();
    msg("Renamed to %s", nn);
}
static void assoc_set(const char *name, int l) {
    const char *e = name_ext(name);
    int i = 0;
    while (i < NASSOC && strcasecmp(ASSOC[i][0], e)) i++;
    if (i == NASSOC && NASSOC < 64) NASSOC++;
    if (i >= NASSOC) return;
    snprintf(ASSOC[i][0], sizeof(ASSOC[i][0]), "%s", e);
    snprintf(ASSOC[i][1], sizeof(ASSOC[i][1]), "%s", lang_get(l)->id);
    for (int k = 0; k < G.ndocs; k++)
        if (!strcasecmp(name_ext(G.docs[k]->name), e)) doc_set_lang(G.docs[k], l);
}
Doc *open_doc(const char *path, int activate) {
    char real[PATH_MAX];
    if (!realpath(path, real)) { msg("Cannot open %s", path); return NULL; }
    int idx = find_doc(real);
    if (idx >= 0) { if (activate) switch_doc(idx); return G.docs[idx]; }
    char err[1024];
    Doc *d = doc_open(real, err, sizeof(err));
    if (!d) { msg("%s", err); return NULL; }
    d->want_col = -1;
    int al = assoc_lang(d->name);
    if (al > 0) d->lang = al;
    const Lang *dl = lang_get(d->lang);
    if ((dl->mode == LMODE_MARKDOWN || dl->mode == LMODE_LATEX || !strcmp(dl->id, "text")) && d->len < PAP_READ_LIMIT) d->wrap = 1;
    PAP_GROW(G.docs, G.capdocs, G.ndocs + 1);
    G.docs[G.ndocs++] = d;
    if (activate) switch_doc(G.ndocs - 1);
    lsp_doc_opened(d);
    watch_doc(d);
    git_refresh(d->path);
    char ln[32], sz[32];
    fmt_num(ln, sizeof(ln), doc_line_count(d));
    fmt_size(sz, sizeof(sz), d->len);
    msg("%s · %s lines · %s · opened in %.1f ms", d->name, ln, sz, d->load_ms);
    return d;
}
static void new_doc(void) {
    Doc *d = doc_new_mem("untitled", NULL, 0);
    d->want_col = -1;
    PAP_GROW(G.docs, G.capdocs, G.ndocs + 1);
    G.docs[G.ndocs++] = d;
    switch_doc(G.ndocs - 1);
}
int save_doc(Doc *d) {
    char err[1024];
    int r;
    if (d->path) offer_ext(d);
    watch_ignore_save(d);
    if (!d->path) {
        char sug[300];
        const Lang *SL = lang_get(d->lang);
        if (d->lang != LANG_NONE && SL->nexts && !strchr(d->name, '.')) snprintf(sug, sizeof(sug), "%s.%s", d->name, SL->exts[0]);
        else snprintf(sug, sizeof(sug), "%s", d->name);
        char *p = plat_save_panel(sug);
        if (!p) return -1;
        r = doc_save(d, p, err, sizeof(err));
        free(p);
    } else {
        r = doc_save(d, NULL, err, sizeof(err));
    }
    if (!r && d->lang == LANG_NONE) {
        char head[512];
        uint64_t hn = doc_read(d, 0, sizeof(head), head);
        d->lang = lang_detect(d->name, head, (size_t)hn);
    }
    if (r) msg("Save failed: %s", err);
    else { msg("Saved %s", d->name); lsp_doc_opened(d); lsp_doc_saved(d); git_refresh(d->path); git_reload(); analyze_on_save(d); cmap_saved(d->path); }
    update_title();
    return r;
}
static int confirm_close(Doc *d) {
    if (!doc_modified(d)) { offer_ext(d); return 1; }
    char m[600];
    snprintf(m, sizeof(m), "Save changes to “%s”?", d->name);
    int r = plat_alert(m, "Your changes will be lost if you don't save them.", "Save", "Cancel", "Don't Save");
    if (r == 0) return save_doc(d) == 0;
    return r == 2;
}
static struct { char path[PATH_MAX]; uint64_t cur; } CLOSED[16];
static int NCLOSED;
static void close_tab(int i) {
    if (i < 0 || i >= G.ndocs) return;
    if (!confirm_close(G.docs[i])) return;
    if (G.docs[i]->path && !G.docs[i]->ro) {
        if (NCLOSED == (int)PAP_COUNTOF(CLOSED)) { memmove(CLOSED, CLOSED + 1, sizeof(CLOSED[0]) * (PAP_COUNTOF(CLOSED) - 1)); NCLOSED--; }
        snprintf(CLOSED[NCLOSED].path, sizeof(CLOSED[0].path), "%s", G.docs[i]->path);
        CLOSED[NCLOSED++].cur = G.docs[i]->cur;
    }
    if (G.dbg_doc == G.docs[i]) { G.dbg_doc = NULL; G.dbg_line = -1; }
    if (G.comp_doc == G.docs[i]) { comp_close(); G.comp_doc = NULL; }
    lsp_doc_closed(G.docs[i]);
    unwatch(G.docs[i]);
    Doc *dead = G.docs[i];
    asm_forget(dead);
    int orphan = -1;
    for (int q = 0; q < G.npane; q++) {
        if (G.pane[q].vdoc == dead) pane_unpark(q);
        if (G.pane[q].doc == dead) { G.pane[q].doc = NULL; if (q != G.fpane) orphan = q; }
    }
    page_forget(dead);
    doc_free(dead);
    memmove(G.docs + i, G.docs + i + 1, (size_t)(G.ndocs - i - 1) * sizeof(Doc *));
    G.ndocs--;
    if (G.cur >= G.ndocs) G.cur = G.ndocs - 1;
    else if (G.cur > i) G.cur--;
    if (!G.ndocs) {
        if (G.npane > 1) split_toggle();
        G.pane[0].doc = NULL;
    }
    switch_doc(G.cur);
    if (orphan >= 0 && G.ndocs) pane_set_doc(orphan, G.docs[PAP_MIN(i, G.ndocs - 1)]);
    if (G.cur < 0) update_title();
}
void hot_close_tab_for_test(int i) { close_tab(i); }
static int edit_cmp(const void *x, const void *y) {
    const LspEdit *a = x, *b = y;
    int c = strcmp(a->path, b->path);
    if (c) return c;
    if (a->line != b->line) return b->line - a->line;
    return b->character - a->character;
}
void apply_edits(Doc *d, const uint64_t *ea, const uint64_t *eb, const char *const *txt, int n) {
    if (!n) return;
    mc_clear(d);
    if (SN.d == d) snip_end();
    doc_push_undo(d);
    uint64_t cur = d->cur, anc = d->anchor;
    for (int i = 0; i < n; i++) {
        uint64_t a = ea[i], b = PAP_MAX(eb[i], ea[i]);
        uint64_t tl = strlen(txt[i]);
        uint64_t *keep[2] = { &cur, &anc };
        for (int k = 0; k < 2; k++) {
            uint64_t x = *keep[k];
            if (x >= b) x = x - (b - a) + tl;
            else if (x > a) x = a + PAP_MIN(x - a, tl);
            *keep[k] = x;
        }
        raw_delete(d, a, b);
        raw_insert(d, a, txt[i], (size_t)tl);
    }
    d->cur = PAP_MIN(cur, d->len);
    d->anchor = PAP_MIN(anc, d->len);
    d->coalesce = CO_NONE;
    d->want_col = -1;
    lsp_doc_changed(d);
}
static uint64_t lsp_off(Doc *d, int line, int units, int utf8) {
    if (line < 0) return 0;
    if ((uint64_t)line > d->lf) return d->len;
    uint64_t ls = doc_line_start(d, (uint64_t)line), le = doc_line_end(d, (uint64_t)line);
    return PAP_MIN(ls + (uint64_t)lsp_col_to_bytes(d, line, units, utf8), le);
}
void apply_lsp_edits(LspEdit *e, int n, int utf8, int *files, int *places, int *opened) {
    qsort(e, (size_t)n, sizeof(LspEdit), edit_cmp);
    for (int i = 0; i < n;) {
        int j = i;
        while (j < n && !strcmp(e[j].path, e[i].path)) j++;
        int idx = find_doc(e[i].path);
        Doc *d = idx >= 0 ? G.docs[idx] : NULL;
        if (!d) { d = open_doc(e[i].path, 0); if (d) (*opened)++; }
        if (d) {
            int k = j - i;
            uint64_t *ea = xmalloc(sizeof(uint64_t) * (size_t)k), *eb = xmalloc(sizeof(uint64_t) * (size_t)k);
            const char **tx = xmalloc(sizeof(char *) * (size_t)k);
            for (int q = 0; q < k; q++) {
                LspEdit *x = &e[i + q];
                ea[q] = lsp_off(d, x->line, x->character, utf8);
                eb[q] = lsp_off(d, x->eline, x->echaracter, utf8);
                tx[q] = x->text;
            }
            apply_edits(d, ea, eb, tx, k);
            free(ea);
            free(eb);
            free((void *)tx);
            (*files)++;
            *places += k;
        }
        i = j;
    }
}
static void on_rename_edits(void *ctx, LspEdit *e, int n, int utf8, const char *err) {
    (void)ctx;
    G.rename_busy = 0;
    if (err) { msg("Rename failed: %s", err); plat_redraw(); return; }
    if (!n) { msg("Rename: the language server found nothing to change"); plat_redraw(); return; }
    if (G.rename_doc && (!doc_alive(G.rename_doc) || G.rename_doc->gen != G.rename_gen)) {
        msg("The file changed while renaming — try again");
        plat_redraw();
        return;
    }
    int files = 0, opened = 0, places = 0;
    apply_lsp_edits(e, n, utf8, &files, &places, &opened);
    Doc *cd = app_doc();
    if (cd) ensure_visible(cd);
    update_title();
    msg("Renamed “%s” → “%s”: %d place%s in %d file%s%s", G.rename_old, G.rename_new, places, places == 1 ? "" : "s", files,
        files == 1 ? "" : "s", opened ? " (opened in tabs, unsaved — ⌥⌘S saves all)" : files > 1 ? " — ⌥⌘S saves all" : "");
    plat_redraw();
}
void app_apply_edits_for_test(void *edits, int n) {
    G.rename_doc = NULL;
    on_rename_edits(NULL, edits, n, 1, NULL);
}
static void rename_start(Doc *d) {
    uint64_t a, b;
    word_at(d, d->cur, &a, &b);
    if (a >= b || !is_idc(doc_byte(d, a)) || b - a >= sizeof(G.rename_old)) { msg("Put the cursor on a name to rename it"); return; }
    char w[256];
    doc_read(d, a, b - a, w);
    if (lang_kw_class(lang_get(d->lang), w, (int)(b - a)) >= 0) { msg("“%.*s” is a %s keyword, not a name", (int)(b - a), w, lang_label(d->lang)); return; }
    if (G.rename_busy) { msg("A rename is still running"); return; }
    G.rename_doc = d;
    G.rename_off = a;
    doc_read(d, a, b - a, G.rename_old);
    G.rename_old[b - a] = 0;
    ov_open(OV_RENAME);
    snprintf(G.ov_text, sizeof(G.ov_text), "%s", G.rename_old);
    G.ov_len = (int)strlen(G.ov_text);
    ov_changed();
}
static void rename_commit(const char *nn) {
    Doc *d = G.rename_doc;
    if (!d || !doc_alive(d) || !*nn || !strcmp(nn, G.rename_old)) return;
    for (const char *p = nn; *p; p++) if (isspace((unsigned char)*p)) { msg("A name cannot contain spaces"); return; }
    snprintf(G.rename_new, sizeof(G.rename_new), "%s", nn);
    if (lsp_can_rename(d)) {
        G.rename_busy = 1;
        G.rename_gen = d->gen;
        lsp_rename(d, G.rename_off, nn, on_rename_edits, NULL);
        msg("Renaming “%s” → “%s”…", G.rename_old, nn);
        return;
    }
    if (lsp_starting(d)) { msg("The language server is still starting — rename again in a moment"); return; }
    if (d->len > PAP_READ_LIMIT) { msg("Too large for a whole-word rename without a language server"); return; }
    char *t = doc_text(d, 0, d->len);
    size_t on = strlen(G.rename_old);
    uint64_t *ea = NULL, *eb = NULL;
    int n = 0, cap = 0;
    for (const char *p = t; (p = pap_memmem(p, (size_t)(t + d->len - p), G.rename_old, on)) != NULL; p += on) {
        size_t at = (size_t)(p - t);
        if ((at && is_idc((unsigned char)t[at - 1])) || (at + on < d->len && is_idc((unsigned char)t[at + on]))) continue;
        if (n + 1 > cap) { cap = cap ? cap * 2 : 64; ea = xrealloc(ea, sizeof(uint64_t) * (size_t)cap); eb = xrealloc(eb, sizeof(uint64_t) * (size_t)cap); }
        ea[n] = at;
        eb[n] = at + on;
        n++;
    }
    free(t);
    for (int i = 0; i < n / 2; i++) {
        uint64_t x = ea[i]; ea[i] = ea[n - 1 - i]; ea[n - 1 - i] = x;
        x = eb[i]; eb[i] = eb[n - 1 - i]; eb[n - 1 - i] = x;
    }
    const char **tx = xmalloc(sizeof(char *) * (size_t)(n ? n : 1));
    for (int i = 0; i < n; i++) tx[i] = nn;
    apply_edits(d, ea, eb, tx, n);
    free(ea);
    free(eb);
    free((void *)tx);
    ensure_visible(d);
    update_title();
    msg("Renamed “%s” → “%s”: %d place%s in this file (whole word — no language server for %s)", G.rename_old, nn, n, n == 1 ? "" : "s",
        lang_label(d->lang));
}
static void save_all(void) {
    int n = 0, fail = 0;
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->path && doc_modified(G.docs[i])) { if (save_doc(G.docs[i]) == 0) n++; else fail++; }
    if (fail) msg("Saved %d file%s, %d failed", n, n == 1 ? "" : "s", fail);
    else msg(n ? "Saved %d file%s" : "Nothing to save", n, n == 1 ? "" : "s");
}
static void sync_side_sel(void) {
    Doc *d = app_doc();
    Project *p = G.proj;
    if (!d || !d->path || !p || !proj_ready(p)) return;
    size_t rl = strlen(p->root);
    if (strncmp(d->path, p->root, rl) || d->path[rl] != '/') return;
    int64_t idx = proj_find_rel(p, d->path + rl + 1);
    if (idx < 0) return;
    G.side_sel = idx;
    proj_reveal(p, (uint32_t)idx);
    app_layout();
    if (G.r_side.h <= SIDE_HDR) return;
    for (uint32_t r = 0; r < p->nrows; r++)
        if (p->rows[r] == (uint32_t)idx) {
            double y = r * SIDE_ROW, vh = G.r_side.h - SIDE_HDR;
            if (y < G.side_sy || y + SIDE_ROW > G.side_sy + vh) G.side_sy = PAP_MAX(0.0, y - vh / 3);
            break;
        }
}
void app_open_path(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) { msg("Cannot open %s", path); plat_redraw(); return; }
    if (S_ISDIR(st.st_mode)) {
        Project *p = proj_open(path);
        if (!p) { msg("Cannot open folder %s", path); return; }
        if (G.proj) proj_free(G.proj);
        G.proj = p;
        G.proj_announced = 0;
        if (!G.headless) plat_watch(p->root);
        G.side_sel = -1;
        G.side_sy = 0;
        G.show_side = 1;
        msg("Scanning %s…", p->name);
        update_title();
    } else {
        open_doc(path, 1);
    }
    plat_redraw();
}
void word_under_cursor(Doc *d, char *out, size_t cap) {
    uint64_t a, b;
    if (has_sel(d)) { a = sel_a(d); b = sel_b(d); }
    else word_at(d, d->cur, &a, &b);
    if (b - a >= cap) b = a + cap - 1;
    doc_read(d, a, b - a, out);
    out[b - a] = 0;
}
const char *build_dir(const char *path) {
    static char p[PATH_MAX + 16];
    const char *sl = path ? strrchr(path, '/') : NULL;
    snprintf(p, sizeof(p), "%.*s/rosetta-build", sl ? (int)(sl - path) : 1, sl ? path : ".");
    return p;
}
void build_mkdir(const char *path) {
    char f[PATH_MAX + 32];
    const char *p = build_dir(path);
    mkdir(p, 0755);
    snprintf(f, sizeof(f), "%s/.gitignore", p);
    FILE *g = fopen(f, "wx");
    if (g) { fputs("*\n", g); fclose(g); }
}
static int read_config(char *build, char *run, char *debug, size_t cap) {
    if (!G.proj) return 0;
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/.rosetta", G.proj->root);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[2048];
    int any = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '#' || !*p) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = p, *v = eq + 1;
        size_t kl = strlen(k);
        while (kl && isspace((unsigned char)k[kl - 1])) k[--kl] = 0;
        while (isspace((unsigned char)*v)) v++;
        size_t vl = strlen(v);
        while (vl && isspace((unsigned char)v[vl - 1])) v[--vl] = 0;
        char *dst = !strcmp(k, "build") ? build : !strcmp(k, "run") ? run : !strcmp(k, "debug") ? debug : NULL;
        if (dst) { snprintf(dst, cap, "%s", v); any = 1; }
    }
    fclose(f);
    return any;
}
enum { A_COPY_NAME = 20000, A_COPY_VALUE, A_SET_VALUE, A_EVAL_VAR, A_WATCH_VAR, A_ARRAY, A_ARRAY_BLOCK, A_MEMORY, A_JUMP_FRAME, A_COPY_STACK, A_CLEAR, A_RERUN, A_STOP,
       A_WATCH_SEL, A_RUN, A_DEBUG, A_BP_ALL, A_CLOSE, A_CLOSE_OTHERS, A_CLOSE_ALL, A_CLOSE_RIGHT, A_COPY_PATH, A_REVEAL, A_SPLIT, A_OPEN,
       A_SHELL_HERE, A_WATCH_DEL_ALL, A_BP_EN, A_NEWFILE, A_NEWDIR, A_FRENAME, A_TRASH, A_BUILD, A_COMPARE };
static char SIDE_PATH[PATH_MAX];
static Project *PEND;
static int PEND_AGAIN;
static void proj_swap(Project *p, const char *select) {
    Project *o = G.proj;
    int same = p->n == o->n && p->pool_len == o->pool_len && (!p->pool_len || !memcmp(p->pool, o->pool, p->pool_len));
    for (uint32_t i = 0; same && i < p->n; i++) same = p->e[i].is_dir == o->e[i].is_dir;
    char sel[PATH_MAX] = "";
    if (G.side_sel >= 0 && G.side_sel < (int64_t)o->n) snprintf(sel, sizeof(sel), "%s", proj_rel(o, (uint32_t)G.side_sel));
    if (same) { proj_free(p); p = o; }
    else {
        for (uint32_t i = 0; i < o->n; i++) {
            if (!o->e[i].is_dir || !o->e[i].expanded) continue;
            int64_t k = proj_find_rel(p, proj_rel(o, i));
            if (k >= 0 && p->e[k].is_dir) p->e[k].expanded = 1;
        }
        proj_rebuild_rows(p);
        proj_free(o);
        G.proj = p;
        G.side_sel = sel[0] ? proj_find_rel(p, sel) : -1;
        if (G.ov == OV_FILE) ov_changed();
    }
    size_t rl = strlen(p->root);
    int64_t k = select && !strncmp(select, p->root, rl) && select[rl] == '/' ? proj_find_rel(p, select + rl + 1) : -1;
    if (k >= 0) { G.side_sel = k; proj_reveal(p, (uint32_t)k); }
    plat_redraw();
}
static void proj_refresh(const char *select) {
    Project *p = G.proj ? proj_open(G.proj->root) : NULL;
    if (!p) return;
    proj_wait(p);
    proj_wait(G.proj);
    proj_swap(p, select);
}
void app_files_changed(void) {
    if (!G.proj || !proj_ready(G.proj)) return;
    if (PEND) PEND_AGAIN = 1;
    else PEND = proj_open(G.proj->root);
}
static void proj_pend_take(void) {
    if (!PEND || !proj_ready(PEND)) return;
    Project *p = PEND;
    PEND = NULL;
    proj_wait(p);
    if (G.proj && proj_ready(G.proj) && !strcmp(G.proj->root, p->root)) proj_swap(p, NULL);
    else proj_free(p);
    if (PEND_AGAIN) { PEND_AGAIN = 0; app_files_changed(); }
}
static int name_ok(const char *n) { return n[0] && !strchr(n, '/') && strcmp(n, ".") && strcmp(n, ".."); }
static void side_file_op(int mode, const char *name) {
    char dir[PATH_MAX], np[PATH_MAX * 2];
    struct stat st;
    if (!name_ok(name)) { msg("Type a name without /"); return; }
    snprintf(dir, sizeof(dir), "%s", SIDE_PATH);
    int isdir = !stat(SIDE_PATH, &st) && S_ISDIR(st.st_mode);
    if (mode == OV_FRENAME || !isdir) { char *sl = strrchr(dir, '/'); if (sl) *sl = 0; }
    snprintf(np, sizeof(np), "%s/%s", dir, name);
    if (!access(np, F_OK)) { msg("%s already exists", name); return; }
    if (mode == OV_NEWDIR) {
        if (mkdir(np, 0755)) { msg("Could not create %s: %s", name, strerror(errno)); return; }
        msg("Created folder %s", name);
    } else if (mode == OV_NEWFILE) {
        int fd = open(np, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0) { msg("Could not create %s: %s", name, strerror(errno)); return; }
        close(fd);
        open_doc(np, 1);
        msg("Created %s", name);
    } else {
        if (rename(SIDE_PATH, np)) { msg("Could not rename: %s", strerror(errno)); return; }
        size_t ol = strlen(SIDE_PATH);
        for (int i = 0; i < G.ndocs; i++) {
            Doc *d = G.docs[i];
            if (!d->path || strncmp(d->path, SIDE_PATH, ol) || (d->path[ol] && d->path[ol] != '/')) continue;
            char nd[PATH_MAX * 2];
            snprintf(nd, sizeof(nd), "%s%s", np, d->path + ol);
            lsp_doc_closed(d);
            free(d->path);
            d->path = xstrdup(nd);
            free(d->name);
            const char *bn = strrchr(nd, '/');
            d->name = xstrdup(bn ? bn + 1 : nd);
            lsp_doc_opened(d);
        }
        update_title();
        msg("Renamed to %s", name);
    }
    proj_refresh(np);
}
static void side_trash(const char *path) {
    size_t ol = strlen(path);
    for (int i = 0; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        if (d->path && !strncmp(d->path, path, ol) && (!d->path[ol] || d->path[ol] == '/') && doc_modified(d)) { msg("%s has unsaved changes — save or close it first", d->name); return; }
    }
    for (int i = G.ndocs - 1; i >= 0; i--) {
        Doc *d = G.docs[i];
        if (d->path && !strncmp(d->path, path, ol) && (!d->path[ol] || d->path[ol] == '/')) close_tab(i);
    }
    const char *bn = strrchr(path, '/');
    if (plat_trash(path)) { msg("Could not move %s to the Trash", bn ? bn + 1 : path); return; }
    msg("Moved %s to the Trash — it can be put back from there", bn ? bn + 1 : path);
    proj_refresh(NULL);
}
int pop_menu(const MItem *m, int n, double x, double y) {
    n = PAP_CLAMP(n, 0, 4096);
    char (*buf)[160] = xcalloc((size_t)n + 1, 160);
    const char **items = xcalloc((size_t)n + 1, sizeof(char *));
    for (int i = 0; i < n; i++) {
        int raw = m[i].on || !strcmp(m[i].label, "-") || m[i].label[0] == '>' || !strcmp(m[i].label, "<");
        snprintf(buf[i], 160, "%s%s", raw ? "" : "!", m[i].label);
        items[i] = buf[i];
    }
    int pick = plat_menu(items, n, x, y);
    free(buf);
    free(items);
    return pick >= 0 && pick < n && m[pick].on ? m[pick].tag : 0;
}
CfgSet *CSS;
int NCS, CAPCS;
CfgSet *cs_find(const char *key, int create) {
    for (int i = 0; i < NCS; i++) if (!strcmp(CSS[i].key, key)) return &CSS[i];
    if (!create || !*key) return NULL;
    PAP_GROW(CSS, CAPCS, NCS + 1);
    CfgSet *s = &CSS[NCS++];
    memset(s, 0, sizeof(*s));
    s->sel = -1;
    snprintf(s->key, sizeof(s->key), "%s", key);
    return s;
}
CfgSet *cs_cur(int create) {
    char k[PATH_MAX];
    rc_key(k, sizeof(k));
    return cs_find(k, create);
}
void app_cfg_label(char *out, size_t cap) {
    RunCfg *r = rc_cur();
    Doc *d = app_doc();
    if (r) snprintf(out, cap, "%s", r->name[0] ? r->name : "Unnamed");
    else snprintf(out, cap, "%s", G.proj ? G.proj->name : d ? d->name : "No configuration");
}
int flag_has(const char *s, const char *f, size_t *at, size_t *len) {
    size_t fl = strlen(f);
    for (const char *p = s; *p;) {
        while (*p == ' ') p++;
        size_t tl = strcspn(p, " ");
        if (tl == fl && !strncmp(p, f, fl)) { *at = (size_t)(p - s); *len = tl; return 1; }
        p += tl;
    }
    return 0;
}
void flag_drop(char *s, size_t at, size_t len) {
    size_t e = at + len;
    while (s[e] == ' ') e++;
    memmove(s + at, s + e, strlen(s + e) + 1);
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') s[--n] = 0;
}
static int lang_debugs_with(int lang, const char *kind) {
    const Lang *L = lang_get(lang);
    return L->debug && !strcmp(L->debug, kind);
}
static void lldb_cmd(Str *c) {
    str_cat(c, "lldb --no-use-colors -o 'settings set auto-confirm true' -o 'script lldb.debugger.SetAsync(True)'");
    for (int i = 0; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        if (!d->path || !lang_debugs_with(d->lang, "lldb")) continue;
        for (int k = 0; k < d->nbp; k++) {
            if (d->bpoff[k] || G.bp_mute) continue;
            char b[1200];
            snprintf(b, sizeof(b), "breakpoint set --file \"%s\" --line %lld", d->name, (long long)d->bp[k] + 1);
            str_cat(c, " -o ");
            str_q(c, b);
        }
    }
    str_cat(c, " -o run");
}
static int has_makefile(void) {
    if (!G.proj) return 0;
    char p[PATH_MAX];
    snprintf(p, sizeof(p), "%s/Makefile", G.proj->root);
    if (access(p, R_OK) == 0) return 1;
    snprintf(p, sizeof(p), "%s/makefile", G.proj->root);
    return access(p, R_OK) == 0;
}
static void expand_in(Str *out, const char *tpl, Doc *d, const char *bdir) {
    char stem[512], dir[PATH_MAX], bin[PATH_MAX];
    snprintf(stem, sizeof(stem), "%s", d->name);
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = 0;
    snprintf(dir, sizeof(dir), "%s", d->path ? d->path : ".");
    char *sl = strrchr(dir, '/');
    if (sl && sl != dir) *sl = 0;
    snprintf(bin, sizeof(bin), "%s/%s", bdir, stem);
    for (const char *p = tpl; *p;) {
        if (*p == '{') {
            const char *e = strchr(p, '}');
            if (e) {
                size_t k = (size_t)(e - p - 1);
                const char *v = NULL;
                if (k == 4 && !strncmp(p + 1, "file", 4)) v = d->path;
                else if (k == 3 && !strncmp(p + 1, "dir", 3)) v = dir;
                else if (k == 4 && !strncmp(p + 1, "stem", 4)) v = stem;
                else if (k == 3 && !strncmp(p + 1, "bin", 3)) v = bin;
                else if (k == 5 && !strncmp(p + 1, "build", 5)) v = bdir;
                else if (k == 7 && !strncmp(p + 1, "project", 7)) v = G.proj ? G.proj->root : dir;
                else if (k == 4 && !strncmp(p + 1, "args", 4)) { p = e + 1; continue; }
                if (v) { str_q(out, v); p = e + 1; continue; }
            }
        }
        str_catn(out, p, 1);
        p++;
    }
}
static void expand_tpl(Str *out, const char *tpl, Doc *d) { expand_in(out, tpl, d, build_dir(d->path)); }
static void build_opts(Str *c, const RunCfg *r) {
    if (!r || !c->s) return;
    if (r->std[0]) {
        char *p = NULL;
        for (char *q = strstr(c->s, "-std="); q; q = strstr(q + 5, "-std=")) p = q;
        if (p) {
            Str o = { 0 };
            str_catn(&o, c->s, (size_t)(p - c->s));
            str_cat(&o, "-std=");
            str_cat(&o, r->std);
            str_cat(&o, p + strcspn(p, " "));
            free(c->s);
            *c = o;
        } else { str_cat(c, " -std="); str_cat(c, r->std); }
    }
    if (r->f[RC_FLAGS][0]) { str_cat(c, " "); str_cat(c, r->f[RC_FLAGS]); }
}
static int add_opts(Str *c, Doc *d, const RunCfg *r) {
    if (!lang_debugs_with(d->lang, "lldb") || !asm_lang_ok(d)) return 0;
    build_opts(c, r);
    int san = r ? r->san : G.sanitize;
    if (r && r->release) str_cat(c, " -O2 -DNDEBUG");
    if (san) str_cat(c, san == 1 ? " -fsanitize=address,undefined -fno-omit-frame-pointer" : " -fsanitize=thread");
    return 1;
}
void app_cfg_preview(char *out, size_t cap) {
    out[0] = 0;
    Doc *d = app_doc();
    RunCfg *r = G.cfg_sel >= 0 && G.cfg_sel < G.cfg_n ? &G.cfg_list[G.cfg_sel] : NULL;
    if (!d || !d->path || !r) return;
    const Lang *L = lang_get(d->lang);
    Str c = { 0 };
    const char *bt = r->f[RC_BUILD][0] ? r->f[RC_BUILD] : L->build;
    if (!bt) return;
    expand_tpl(&c, bt, d);
    if (r->f[RC_BUILD][0]) build_opts(&c, r);
    else add_opts(&c, d, r);
    Str o = { 0 };
    const char *bd = build_dir(d->path);
    size_t bl = strlen(bd), pl = strlen(d->path);
    for (const char *p = c.s ? c.s : ""; *p;) {
        if (bl && !strncmp(p, bd, bl)) { str_cat(&o, "…/rosetta-build"); p += bl; }
        else if (pl && !strncmp(p, d->path, pl)) { str_cat(&o, d->name); p += pl; }
        else str_catn(&o, p++, 1);
    }
    snprintf(out, cap, "%s", o.s ? o.s : "");
    free(o.s);
    free(c.s);
}
static void add_sanitizer(Str *c, Doc *d) {
    if (!add_opts(c, d, rc_cur())) return;
    if (G.cov_run) str_cat(c, " -fprofile-instr-generate -fcoverage-mapping");
    str_cat(c, " -fdiagnostics-parseable-fixits");
}
#define CMAKE_BUILD "cmake -S . -B build && cmake --build build"
static int project_cmd(Doc *d, Str *c) {
    if (!G.proj) return 0;
    char p[PATH_MAX];
    static const char *const SCRIPT[] = { "build", "build.sh" };
    size_t rl = strlen(G.proj->root);
    for (size_t i = 0; i < PAP_COUNTOF(SCRIPT) && (!d || !d->path || !strncmp(d->path, G.proj->root, rl)); i++) {
        struct stat sb;
        snprintf(p, sizeof(p), "%s/%s", G.proj->root, SCRIPT[i]);
        if (stat(p, &sb) || !S_ISREG(sb.st_mode) || access(p, X_OK)) continue;
        str_cat(c, "./");
        str_cat(c, SCRIPT[i]);
        return 1;
    }
    const char *id = d ? lang_get(d->lang)->id : "";
    static const struct { const char *marker, *lang, *cmd; } SYS[] = {
        { "go.mod", "go", "go run ." },
        { "CMakeLists.txt", "", CMAKE_BUILD },
    };
    for (size_t i = 0; i < PAP_COUNTOF(SYS); i++) {
        snprintf(p, sizeof(p), "%s/%s", G.proj->root, SYS[i].marker);
        if (access(p, R_OK) != 0) continue;
        if (SYS[i].lang[0] && d && strcmp(SYS[i].lang, id)) continue;
        if (!SYS[i].lang[0] && d && lang_get(d->lang)->run) continue;
        str_cat(c, SYS[i].cmd);
        return 1;
    }
    return 0;
}
static int has_main(const char *path);
static int fts_name(const FTSENT **a, const FTSENT **b);
static int build_skips(const char *n);
static int c_family(const Lang *L) { return !strcmp(L->id, "c") || !strcmp(L->id, "cpp"); }
static int link_srcs(const char *path, const char *want, Str *args) {
    enum { CAP = 512 };
    static const char *const EXT[] = { ".c", ".cpp", ".cc" };
    char (*q)[PATH_MAX] = xcalloc(CAP, PATH_MAX);
    int n = realpath(path, q[0]) != NULL, hit = n && want && !strcmp(q[0], want);
    for (int i = 0; i < n; i++) {
        FILE *f = fopen(q[i], "r");
        if (!f) continue;
        char line[1024], dir[PATH_MAX];
        snprintf(dir, sizeof(dir), "%s", q[i]);
        char *sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        while (fgets(line, sizeof(line), f) && n < CAP) {
            char *p = line + strspn(line, " \t"), *e;
            if (*p++ != '#') continue;
            p += strspn(p, " \t");
            if (strncmp(p, "include", 7)) continue;
            p += 7 + strspn(p + 7, " \t");
            if (*p != '"' || !(e = strchr(p + 1, '"'))) continue;
            char h[PATH_MAX], r[PATH_MAX];
            snprintf(h, sizeof(h), "%s/%.*s", dir, (int)(e - p - 1), p + 1);
            char *dot = strrchr(h, '.');
            if (!dot || strchr(dot, '/') || dot[1] != 'h') continue;
            for (int k = -1; k < (int)PAP_COUNTOF(EXT) && n < CAP; k++) {
                if (k >= 0) snprintf(dot, sizeof(h) - (size_t)(dot - h), "%s", EXT[k]);
                if (!realpath(h, r)) continue;
                int seen = 0;
                for (int j = 0; j < n && !seen; j++) seen = !strcmp(q[j], r);
                if (seen || (k >= 0 && has_main(r))) { if (k >= 0) break; continue; }
                snprintf(q[n++], PATH_MAX, "%s", r);
                hit |= want && !strcmp(r, want);
                if (k < 0) continue;
                if (args) { str_cat(args, " "); str_q(args, r); }
                break;
            }
        }
        fclose(f);
    }
    free(q);
    return hit;
}
static int find_main(const char *want, char *out, size_t cap) {
    if (!G.proj) return 0;
    char *root = xstrdup(G.proj->root), *argv[] = { root, NULL };
    FTS *t = fts_open(argv, FTS_PHYSICAL | FTS_NOCHDIR, fts_name);
    int mains = 0, seen = 0, read = 0;
    out[0] = 0;
    for (FTSENT *e; t && seen++ < 200000 && read < 4000 && (e = fts_read(t)) != NULL;) {
        if (e->fts_info == FTS_D && e->fts_level > 0 && build_skips(e->fts_name)) fts_set(t, e, FTS_SKIP);
        if (e->fts_info != FTS_F) continue;
        const Lang *L = lang_get(lang_detect(e->fts_name, NULL, 0));
        if (!c_family(L) || lang_is_header(L, e->fts_name)) continue;
        read++;
        if (!has_main(e->fts_path)) continue;
        mains++;
        if (want && link_srcs(e->fts_path, want, NULL)) { snprintf(out, cap, "%s", e->fts_path); break; }
        if (!want && mains == 1) snprintf(out, cap, "%s", e->fts_path);
    }
    if (t) fts_close(t);
    free(root);
    return out[0] && (want || mains == 1);
}
static int has_makefile(void);
static Doc *run_doc(Doc *d, Doc *m, char *path, size_t cap) {
    char want[PATH_MAX];
    if (d && d->path) {
        if (!c_family(lang_get(d->lang)) || has_main(d->path) || !realpath(d->path, want) || !find_main(want, path, cap)) return d;
    } else if (d || has_makefile() || !find_main(NULL, path, cap)) return d;
    m->path = path;
    m->name = strrchr(path, '/') + 1;
    m->lang = lang_detect(m->name, NULL, 0);
    return m;
}
static int build_file_cmd(Doc *d, int debug, Str *c, int *dbg) {
    const Lang *L = lang_get(d->lang);
    if (lang_is_header(L, d->name)) return 0;
    if (!L->run) {
        char head[512], sb[512];
        uint64_t n = doc_read(d, 0, sizeof(head), head);
        if (!lang_shebang_cmd(head, n, sb, sizeof(sb))) return 0;
        str_cat(c, sb);
        str_cat(c, " ");
        str_q(c, d->path);
        return 1;
    }
    const char *build = (debug && L->debug_build) ? L->debug_build : L->build;
    int need_bin = (build && strstr(build, "{bin}")) || strstr(L->run, "{bin}");
    if (need_bin) build_mkdir(d->path);
    if (debug && L->debug && !strcmp(L->debug, "lldb") && build) {
        expand_tpl(c, build, d);
        add_sanitizer(c, d);
        if (c_family(L)) link_srcs(d->path, NULL, c);
        str_cat(c, " && exec ");
        lldb_cmd(c);
        str_cat(c, " -- ");
        expand_tpl(c, "{bin}", d);
        *dbg = DBG_LLDB;
        return 1;
    }
    if (build && L->build && build == L->build) {
        expand_tpl(c, build, d);
        add_sanitizer(c, d);
        if (c_family(L)) link_srcs(d->path, NULL, c);
        str_cat(c, " && ");
    }
    expand_tpl(c, L->run, d);
    return 1;
}
static Doc *G_run_doc;
int doc_alive(Doc *d) {
    for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == d) return 1;
    return 0;
}
static void show_output(void) {
    if (!G.show_panel) { G.show_panel = 1; G.panel_tab = PT_CONSOLE; }
}
static int dap_ok(void) {
    static int ok = -1;
    if (ok < 0) ok = dap_available("lldb-dap");
    return ok;
}
static void bp_sync_debugger(Doc *d) {
    if (!dap_active() || !d || !d->path || !lang_debugs_with(d->lang, "lldb")) return;
    int64_t *lines;
    char **conds;
    int n = bp_live(d, &lines, &conds);
    if (G.temp_bp_doc == d) lines[n++] = G.temp_bp_line;
    DBpFile f = { d->path, lines, conds, n };
    dap_set_breakpoints(&f);
    free(lines);
    free(conds);
}
static void launch_dap(const char *prog, const char *cwd) {
    DBpFile *bps = xcalloc((size_t)(G.ndocs ? G.ndocs : 1), sizeof(DBpFile));
    int nb = 0;
    for (int i = 0; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        if (!d->path || !d->nbp || !lang_debugs_with(d->lang, "lldb")) continue;
        int64_t *ln;
        char **cd;
        int k = bp_live(d, &ln, &cd);
        if (k) bps[nb++] = (DBpFile){ d->path, ln, cd, k };
        else { free(ln); free(cd); }
    }
    static char lldb_dap[] = "lldb-dap";
    char *adapter[] = { lldb_dap, NULL };
    char err[512], cw[PATH_MAX], in[PATH_MAX] = "";
    snprintf(cw, sizeof(cw), "%s", cwd);
    RunCfg *rc = rc_cur();
    if (rc && rc->f[RC_CWD][0]) rc_path(rc->f[RC_CWD], cw, sizeof(cw), cwd);
    if (rc && rc->f[RC_INPUT][0]) rc_path(rc->f[RC_INPUT], in, sizeof(in), cw);
    dap_set_launch(rc ? rc->f[RC_ARGS] : "", rc ? rc->f[RC_ENV] : "", in);
    dap_set_msl(!(rc ? rc->san : G.sanitize));
    if (dap_start(adapter, prog, cw, bps, nb, err, sizeof(err)) != 0) {
        con_printf("[debugger] %s\n", err);
        msg("Could not start the debugger: %s", err);
    } else {
        con_printf("▶ lldb-dap · %s\n", prog);
        msg("Debugging %s", prog);
    }
    for (int i = 0; i < nb; i++) { free(bps[i].lines); free(bps[i].conds); }
    free(bps);
}
static int start_dap_debug(Doc *d) {
    const Lang *L = lang_get(d->lang);
    const char *build = L->debug_build ? L->debug_build : L->build;
    if (!build || !strstr(build, "{bin}")) return 0;
    Str cmd = { 0 };
    build_mkdir(d->path);
    expand_tpl(&cmd, build, d);
    add_sanitizer(&cmd, d);
    if (c_family(L)) link_srcs(d->path, NULL, &cmd);
    char stem[512];
    snprintf(stem, sizeof(stem), "%s", d->name);
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = 0;
    snprintf(G.pend_prog, sizeof(G.pend_prog), "%s/%s", build_dir(d->path), stem);
    snprintf(G.pend_cwd, sizeof(G.pend_cwd), "%s", d->path);
    char *sl = strrchr(G.pend_cwd, '/');
    if (sl && sl != G.pend_cwd) *sl = 0;
    show_output();
    G.term_sy[0] = 0;
    snprintf(G.run_cwd, sizeof(G.run_cwd), "%s", G.pend_cwd);
    G.run_con_start = con_end();
    if (run_start(cmd.s, G.pend_cwd, DBG_NONE, d->name) == 0) {
        watchdog_arm();
        G.pending_dap = 1;
        msg("Building %s for debugging…", d->name);
    } else {
        msg("Could not start the build");
    }
    free(cmd.s);
    return 1;
}
static void stop_all(void) {
    G.rerun = 0;
    G.pending_dap = 0;
    int n = run_stop();
    if (n) msg("Stopped — %d process%s killed", n, n == 1 ? "" : "es");
    else msg("Stopped");
    plat_redraw();
}
static void open_file_line(const char *file, int line) {
    if (!file || !file[0]) return;
    char p[PATH_MAX * 2];
    if (file[0] == '/' && access(file, R_OK) == 0) { goto_path_line(file, line - 1, 0); return; }
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->path && !strcmp(G.docs[i]->name, file)) { goto_path_line(G.docs[i]->path, line - 1, 0); return; }
    if (G.proj) {
        int64_t k = proj_find_basename(G.proj, file);
        if (k >= 0) { snprintf(p, sizeof(p), "%s/%s", G.proj->root, proj_rel(G.proj, (uint32_t)k)); goto_path_line(p, line - 1, 0); return; }
    }
    snprintf(p, sizeof(p), "%s/%s", G.run_cwd, file);
    if (access(p, R_OK) == 0) { goto_path_line(p, line - 1, 0); return; }
    msg("%s is not in the open folder", file);
}
static int prof_pid(void) {
    const Perf *pf = perf_get();
    return pf->alive && run_state() != RS_IDLE ? pf->pid : 0;
}
static void prof_run(int kind) {
    static const char *const what[] = { "Profiling", "The leak check", "The memory map" };
    G.show_panel = 1;
    G.panel_tab = PT_PERF;
    G.perf_view = kind + 1;
    int pid = prof_pid();
    if (!pid) { msg("%s works on a running program — Run (⌘R) or Debug (⌘Y) it first", what[kind]); return; }
    if (!G.prof_secs) G.prof_secs = 5;
    if (!prof_start(kind, pid, G.prof_secs)) { msg("%s is already running", what[kind]); return; }
    if (kind == PJ_SAMPLE) msg("Sampling process %d for %d s…", pid, G.prof_secs);
    else msg("%s of process %d…", kind == PJ_LEAKS ? "Looking for leaks" : "Reading the memory map", pid);
}
static void do_run(int debug);
static void leak_run(void) {
    if (run_state() != RS_IDLE) { msg("Stop the program first (⌘.), then Run with Leak Check"); return; }
    G.leak_run = 1;
    do_run(0);
    if (run_state() == RS_IDLE) G.leak_run = 0;
}
static void leak_wrap(Str *cmd) {
    if (!cmd->s) return;
    char *last = NULL;
    for (char *p = strstr(cmd->s, " && "); p; p = strstr(p + 4, " && ")) last = p;
    size_t pre = last ? (size_t)(last - cmd->s) + 4 : 0;
    Str o = { 0 };
    str_catn(&o, cmd->s, pre);
    const char *run = cmd->s + pre;
    while (*run == ' ') run++;
    if (!strncmp(run, "exec ", 5)) run += 5;
    str_cat(&o, "MallocStackLogging=lite /usr/bin/leaks --atExit -- ");
    str_cat(&o, run);
    free(cmd->s);
    *cmd = o;
}
static int tool_ready(const char *cmd) {
    char tn[64], tp[1024], pad[80];
    snprintf(tn, sizeof(tn), "%.*s", cmd ? (int)strcspn(cmd, " ") : 0, cmd ? cmd : "");
    if (!tn[0] || tn[0] == '{' || tool_resolve(tn, tp, sizeof(tp))) return 1;
    snprintf(pad, sizeof(pad), " %s ", tn);
    if (strstr(" cc c++ clang clang++ gcc g++ make swift swiftc python3 git ", pad))
        msg("%s is not installed — run “xcode-select --install” in Terminal, then try again", tn);
    else msg("%s is not installed — install it, then try again (⇧⌘, lists the tools)", tn);
    return 0;
}
static void start_cmd(Str *cmd, const char *cwd, int dbg, const char *title, const char *verb) {
    run_set_proc_limit(proc_limit());
    snprintf(G.run_cwd, sizeof(G.run_cwd), "%s", cwd);
    G.run_con_start = con_end();
    snprintf(G.run_cmd, sizeof(G.run_cmd), "%s", cmd->s);
    if (run_start(cmd->s, cwd, dbg, title) != 0) msg("Could not start the process");
    else { watchdog_arm(); msg("%s %s", verb, title); }
    free(cmd->s);
}
static void do_run(int debug) {
    int st = run_state();
    if (st == RS_PAUSED && !debug) { run_resume(); return; }
    if (st != RS_IDLE) { G.rerun = 1; G.rerun_debug = debug; run_stop(); msg("Restarting…"); return; }
    G.rerun_debug = debug;
    G.crash[0] = 0;
    G.dbg_line = -1;
    Doc *d = app_doc(), md = { 0 }, *rd;
    char mp[PATH_MAX];
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->path && doc_modified(G.docs[i])) save_doc(G.docs[i]);
    update_title();
    char cb[1024] = "", cr[1024] = "", cd[1024] = "";
    int has_cfg = read_config(cb, cr, cd, sizeof(cb));
    RunCfg *rc = rc_cur();
    for (int k = RC_BUILD; rc && k <= RC_RUN; k++) {
        if (!rc->f[k][0]) continue;
        Str t = { 0 };
        if (d && d->path && strstr(rc->f[k], "{bin}")) build_mkdir(d->path);
        if (d && d->path) expand_tpl(&t, rc->f[k], d);
        else str_cat(&t, rc->f[k]);
        if (k == RC_BUILD) build_opts(&t, rc);
        snprintf(k == RC_BUILD ? cb : cr, sizeof(cb), "%s", t.s ? t.s : "");
        free(t.s);
        has_cfg = 1;
    }
    if (rc && rc->f[RC_BUILD][0] && !cr[0] && d && d->path && lang_get(d->lang)->run) {
        Str t = { 0 };
        expand_tpl(&t, lang_get(d->lang)->run, d);
        snprintf(cr, sizeof(cr), "%s", t.s ? t.s : "");
        free(t.s);
    }
    if (debug && dap_ok()) {
        if (has_cfg && cd[0]) {
            snprintf(G.pend_prog, sizeof(G.pend_prog), "%s", cd);
            snprintf(G.pend_cwd, sizeof(G.pend_cwd), "%s", G.proj ? G.proj->root : ".");
            if (cb[0]) {
                show_output();
                if (run_start(cb, G.pend_cwd, DBG_NONE, "build") == 0) { G.pending_dap = 1; watchdog_arm(); }
            } else {
                launch_dap(G.pend_prog, G.pend_cwd);
            }
            return;
        }
        rd = run_doc(d, &md, mp, sizeof(mp));
        if (rd && rd->path && lang_debugs_with(rd->lang, "lldb") && start_dap_debug(rd)) return;
    }
    Str cmd = { 0 };
    int dbg = DBG_NONE;
    char cwd[PATH_MAX];
    const char *home = getenv("HOME");
    snprintf(cwd, sizeof(cwd), "%s", G.proj ? G.proj->root : home ? home : "/");
    char title[512];
    snprintf(title, sizeof(title), "%s", G.proj ? G.proj->name : APP_NAME);
    if (has_cfg && (debug ? cd[0] : cr[0])) {
        if (cb[0]) { str_cat(&cmd, cb); str_cat(&cmd, " && "); }
        if (debug) { str_cat(&cmd, "exec "); lldb_cmd(&cmd); str_cat(&cmd, " -- "); str_cat(&cmd, cd); dbg = DBG_LLDB; }
        else str_cat(&cmd, cr);
    } else if (!debug && project_cmd(d, &cmd)) {
        snprintf(title, sizeof(title), "%s", G.proj->name);
    } else if ((rd = run_doc(d, &md, mp, sizeof(mp))) && rd->path && build_file_cmd(rd, debug, &cmd, &dbg)) {
        const Lang *RL = lang_get(rd->lang);
        if (!tool_ready(RL->build ? RL->build : RL->run)) { free(cmd.s); return; }
        snprintf(cwd, sizeof(cwd), "%s", rd->path);
        char *sl = strrchr(cwd, '/');
        if (sl && sl != cwd) *sl = 0;
        snprintf(title, sizeof(title), "%s", rd->name);
    } else if (has_makefile()) {
        str_cat(&cmd, "make");
    } else if (d && !d->path) {
        msg("Save the file first (⌘S), then Run");
        return;
    } else if (d) {
        msg("No run command for %s — add run = … to its .lang file or a .rosetta file", lang_label(d->lang));
        return;
    } else if (G.proj) {
        msg("Nothing to run in this folder — open a file, or add a ./build script, a Makefile or a .rosetta file");
        return;
    } else {
        msg("Open a file or folder to run");
        return;
    }
    if (has_cfg && !G.proj && d && d->path) { snprintf(cwd, sizeof(cwd), "%s", d->path); char *sl = strrchr(cwd, '/'); if (sl && sl != cwd) *sl = 0; }
    rc_apply(rc, &cmd, cwd, sizeof(cwd), dbg);
    show_output();
    G.term_sy[0] = 0;
    if (debug && dbg == DBG_NONE) {
        const Lang *L = d ? lang_get(d->lang) : NULL;
        if (L && L->install_debug)
            con_printf("\nNo debugger is set up for %s yet (install: %s) — running without it.\n", L->name, L->install_debug);
        else
            con_printf("\nNo debugger for %s — running without it. Pause still works.\n", L ? L->name : "this file");
    }
    if (G.leak_run && !debug && dbg == DBG_NONE) leak_wrap(&cmd);
    else G.leak_run = 0;
    if (G.cov_run && !debug && dbg == DBG_NONE) coverage_wrap(&cmd);
    else G.cov_run = 0;
    start_cmd(&cmd, cwd, dbg, title, dbg ? "Debugging" : "Running");
}
static void do_pause(void) {
    int st = run_state();
    if (st == RS_RUNNING) run_pause();
    else if (st == RS_PAUSED) run_resume();
}
static void jump_to_location(const char *f, int line, int col) {
    Doc *d = NULL;
    if (!f[0]) {
        if (G_run_doc && doc_alive(G_run_doc)) {
            for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == G_run_doc) switch_doc(i);
            d = G_run_doc;
        }
    } else if (f[0] == '/') {
        d = open_doc(f, 1);
    } else {
        for (int i = 0; i < G.ndocs; i++)
            if (!strcmp(G.docs[i]->name, f)) { switch_doc(i); d = G.docs[i]; break; }
        if (!d && G.proj) {
            int64_t e = proj_find_basename(G.proj, f);
            if (e >= 0) {
                char p[PATH_MAX];
                snprintf(p, sizeof(p), "%s/%s", G.proj->root, proj_rel(G.proj, (uint32_t)e));
                d = open_doc(p, 1);
            }
        }
    }
    if (!d || line < 1) return;
    G.dbg_doc = d;
    G.dbg_line = line - 1;
    G.dbg_col = col;
    uint64_t L = PAP_MIN((uint64_t)(line - 1), d->lf);
    uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
    d->cur = d->anchor = (col >= 0 && ls + (uint64_t)col <= le) ? ls + (uint64_t)col : first_nonspace(d, L);
    d->want_col = -1;
    app_layout();
    double y = (double)app_line_to_row(d, (int64_t)L) * G.lh;
    if (y < d->sy || y + G.lh > d->sy + G.r_text.h) center_line(d, L);
}
int app_debug_line_for(Doc *d) {
    if (!d || d != G.dbg_doc || G.dbg_line < 0) return -1;
    if (run_state() != RS_PAUSED || run_dbg() == DBG_NONE) return -1;
    return (int)G.dbg_line;
}
static Sym *SYMS;
static int NSYMS;
int app_symbols(const Sym **out) { *out = SYMS; return NSYMS; }
int app_bracket_pair(Doc *d, uint64_t *a, uint64_t *b) {
    static Doc *cd;
    static uint64_t cgen, ccur, ca, cb;
    static int cok;
    if (!d) return 0;
    if (d != cd || d->gen != cgen || d->cur != ccur) {
        cd = d; cgen = d->gen; ccur = d->cur;
        cok = struct_bracket_pair(d, d->cur, &ca, &cb);
    }
    *a = ca;
    *b = cb;
    return cok;
}
static void bplist_build(void) {
    G.ov_nres = 0;
    for (int i = 0; i < G.ndocs && G.ov_nres < (int)PAP_COUNTOF(G.ov_res); i++)
        for (int k = 0; k < G.docs[i]->nbp && G.ov_nres < (int)PAP_COUNTOF(G.ov_res); k++) {
            if (G.ov_len && !strcasestr(G.docs[i]->name, G.ov_text)) continue;
            G.ov_res[G.ov_nres++] = (uint32_t)i << 16 | (uint32_t)k;
        }
    if (G.ov_sel >= G.ov_nres) G.ov_sel = PAP_MAX(0, G.ov_nres - 1);
}
int app_bplist_row(int i, char *where, size_t wcap, char *code, size_t ccap, const char **cond, int *off) {
    if (i < 0 || i >= G.ov_nres) return 0;
    int di = (int)(G.ov_res[i] >> 16), k = (int)(G.ov_res[i] & 0xffff);
    if (di >= G.ndocs || k >= G.docs[di]->nbp) return 0;
    Doc *d = G.docs[di];
    int64_t L = d->bp[k];
    snprintf(where, wcap, "%s:%lld", d->name, (long long)L + 1);
    uint64_t a = doc_line_start(d, (uint64_t)L), b = doc_line_end(d, (uint64_t)L);
    while (a < b && (doc_byte(d, a) == ' ' || doc_byte(d, a) == '\t')) a++;
    uint64_t n = doc_read(d, a, PAP_MIN(b - a, (uint64_t)ccap - 1), code);
    code[n] = 0;
    *cond = d->bpcond[k];
    *off = d->bpoff[k] || G.bp_mute;
    return 1;
}
static void settings_filter(void) {
    G.ov_nres = 0;
    for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < keys_count() && G.ov_nres < (int)PAP_COUNTOF(G.ov_res); i++) {
        MenuCmd *m = keys_at(i);
        const char *sy;
        if (!m->tag || (keys_conflict(i, &sy) >= 0 || sy) != !pass) continue;
        char lb[64];
        keys_label(m->key, m->mods, lb, sizeof(lb));
        if (G.ov_len && !strcasestr(m->title, G.ov_text) && !strcasestr(m->menu, G.ov_text) && !strstr(lb, G.ov_text)) continue;
        G.ov_res[G.ov_nres++] = (uint32_t)i;
    }
    if (G.ov_sel >= G.ov_nres) G.ov_sel = PAP_MAX(0, G.ov_nres - 1);
}
int app_key_recording(void) { return G.ov == OV_SETTINGS && G.key_rec >= 0; }
void app_key_record(const char *key, int mods) {
    if (!app_key_recording()) return;
    int fk = key[0] == 'F' && key[1] >= '1' && key[1] <= '9';
    if (!mods && !strcmp(key, "Esc")) { G.key_rec = -1; plat_redraw(); return; }
    if (!mods && (!strcmp(key, "Backspace") || !strcmp(key, "Delete"))) { keys_set(G.key_rec, "", 0); G.key_rec = -1; settings_filter(); plat_redraw(); return; }
    if (!key[0] || (!(mods & (MOD_CMD | MOD_CTRL | MOD_ALT)) && !fk)) { msg("Use Command, Control or Option together with a key — or a function key F1–F12"); plat_redraw(); return; }
    keys_set(G.key_rec, !strcmp(key, "Backspace") ? "Delete" : key, mods);
    settings_filter();
    int j = keys_conflict(G.key_rec, NULL);
    char lb[64];
    keys_label(key, mods, lb, sizeof(lb));
    if (j >= 0) msg("%s is also used by “%s” — change one of them", lb, keys_at(j)->title);
    else msg("%s → %s", keys_at(G.key_rec)->title, lb);
    G.key_rec = -1;
    plat_redraw();
}
void ov_open(int mode) {
    Doc *d = app_doc();
    G.ov = mode;
    G.ov_text[0] = 0;
    G.ov_len = 0;
    G.ov_all = 0;
    G.ov_sel = 0;
    G.ov_sy = 0;
    G.ov_origin = d ? sel_a(d) : 0;
    if (mode == OV_GITCOMMIT) {
        snprintf(G.ov_text, sizeof(G.ov_text), "%s", G.git_msg);
        G.ov_len = (int)strlen(G.ov_text);
    }
    if (mode == OV_FIND && d && d->tool) {
        G.ov_len = (int)doc_read(d, 0, PAP_MIN(d->len, (uint64_t)sizeof(G.ov_text) - 1), G.ov_text);
        G.ov_text[G.ov_len] = 0;
    } else if (mode == OV_FIND) {
        if (d && has_sel(d) && sel_b(d) - sel_a(d) < sizeof(G.ov_text) && doc_line_of(d, sel_a(d)) == doc_line_of(d, sel_b(d))) {
            doc_read(d, sel_a(d), sel_b(d) - sel_a(d), G.ov_text);
            G.ov_text[sel_b(d) - sel_a(d)] = 0;
        } else {
            snprintf(G.ov_text, sizeof(G.ov_text), "%s", G.find);
        }
        G.ov_len = (int)strlen(G.ov_text);
    }
    if (mode == OV_FILE && !G.proj) msg("Open a folder (⌘O) to use Go to File");
    if (mode == OV_SYMBOL && d) {
        free(SYMS);
        NSYMS = struct_symbols(d, &SYMS);
    }
    if (mode == OV_BPLIST) { bplist_build(); return; }
    if (mode == OV_SETTINGS) { G.key_rec = -1; settings_filter(); return; }
    if (mode == OV_RUNCFG) {
        char k[PATH_MAX];
        rc_key(k, sizeof(k));
        if (!*k) { G.ov = OV_NONE; msg("Save the file or open a folder first"); return; }
        cfg_open();
        return;
    }
    if ((mode == OV_WATCH || mode == OV_MEMORY || mode == OV_EVAL) && d) {
        word_under_cursor(d, G.ov_text, sizeof(G.ov_text));
        if (strchr(G.ov_text, '\n')) G.ov_text[0] = 0;
        G.ov_len = (int)strlen(G.ov_text);
    }
    if (mode == OV_BPCOND && G.bp_edit_doc) {
        const char *c = app_bp_cond(G.bp_edit_doc, G.bp_edit_line);
        snprintf(G.ov_text, sizeof(G.ov_text), "%s", c ? c : "");
        G.ov_len = (int)strlen(G.ov_text);
    }
    G.ov_all = G.ov_len > 0;
    ov_changed();
}
static struct { Doc *d; uint64_t a, b; } FH;
int app_find_hl(Doc *d, uint64_t *ca, uint64_t *cb) {
    if (!d || !G.find[0] || d != FH.d || !doc_alive(d)) return 0;
    int live = G.ov == OV_FIND || G.ov == OV_REPLACE || (sel_a(d) == FH.a && sel_b(d) == FH.b);
    if (!live) return 0;
    *ca = FH.a;
    *cb = FH.b;
    return is_regex_query(G.find) ? 1 : 2;
}
static void find_count(Doc *d) {
    G.find_tot = G.find_idx = G.find_more = 0;
    if (!d || !G.find[0]) return;
    double t0 = now_ms();
    if (is_regex_query(G.find)) {
        char pat[256];
        snprintf(pat, sizeof(pat), "%.*s", (int)strlen(G.find) - 2, G.find + 1);
        char *t = doc_text(d, 0, d->len);
        size_t p = 0, ms, me;
        while (p <= d->len && search_regex_find(t, d->len, pat, p, &ms, &me)) {
            G.find_tot++;
            if (d == FH.d && ms <= FH.a) G.find_idx = G.find_tot;
            p = me > ms ? me : ms + 1;
            if ((G.find_tot & 255) == 0 && now_ms() - t0 > 60) { G.find_more = 1; break; }
        }
        free(t);
        return;
    }
    size_t n = strlen(G.find);
    uint64_t pos = 0;
    for (int64_t r = doc_find(d, 0, G.find, n, 0); r >= 0 && G.find_tot < 10000000; r = doc_find(d, pos, G.find, n, 0)) {
        G.find_tot++;
        if (d == FH.d && (uint64_t)r <= FH.a) G.find_idx = G.find_tot;
        pos = (uint64_t)r + n;
        if ((G.find_tot & 1023) == 0 && now_ms() - t0 > 60) { G.find_more = 1; break; }
    }
}
void app_find_status(char *out, size_t cap) {
    Doc *d = app_doc();
    if (d && d->tool) { ref_status(d, out, cap); return; }
    if (!G.find[0]) { out[0] = 0; return; }
    if (!G.find_tot) snprintf(out, cap, "No matches");
    else if (G.find_more) snprintf(out, cap, "%d of %d+ matches", G.find_idx, G.find_tot);
    else snprintf(out, cap, "%d of %d match%s", G.find_idx, G.find_tot, G.find_tot == 1 ? "" : "es");
}
static void select_match(Doc *d, int64_t r, size_t n) {
    FH.d = d;
    FH.a = (uint64_t)r;
    FH.b = (uint64_t)r + n;
    d->anchor = (uint64_t)r;
    d->cur = (uint64_t)r + n;
    d->want_col = -1;
    d->coalesce = CO_NONE;
    uint64_t L = doc_line_of(d, d->cur);
    app_layout();
    double y = (double)app_line_to_row(d, (int64_t)L) * G.lh;
    if (y < d->sy || y + G.lh > d->sy + G.r_text.h) center_line(d, L);
    ensure_visible(d);
}
void ov_changed(void) {
    Doc *d = app_doc();
    switch (G.ov) {
    case OV_BPLIST: bplist_build(); break;
    case OV_SETTINGS: settings_filter(); break;
    case OV_PSEARCH:
        G.ov_sel = 0;
        G.ov_sy = 0;
        if (G.proj && G.ov_len >= 2) search_start(G.proj, G.ov_text);
        break;
    case OV_RUNCFG: cfg_field_store(); break;
    case OV_PFILTER: snprintf(G.prob_filter, sizeof(G.prob_filter), "%s", G.ov_text); break;
    case OV_GITCOMMIT: snprintf(G.git_msg, sizeof(G.git_msg), "%s", G.ov_text); break;
    case OV_GITASK: if (G.git_ask == GQ_FILTER) { snprintf(G.git_q, sizeof(G.git_q), "%s", G.ov_text); G.git_sy = 0; } break;
    case OV_MEMFIND: mx_find_go(0); break;
    case OV_FILE:
        G.ov_nres = G.proj ? proj_fuzzy(G.proj, G.ov_text, G.ov_res, 256) : 0;
        G.ov_sel = 0;
        G.ov_sy = 0;
        break;
    case OV_REFS: refs_filter(); G.ov_sy = 0; break;
    case OV_SYMBOL: {
        typedef struct { int i, sc; } SR;
        static SR *sr;
        static int capsr;
        if (NSYMS > capsr) { capsr = NSYMS; sr = xrealloc(sr, (size_t)capsr * sizeof(SR)); }
        int k = 0;
        for (int i = 0; i < NSYMS; i++) {
            int sc = comp_score(SYMS[i].name, G.ov_text, G.ov_len);
            if (sc >= 0) sr[k++] = (SR){ i, G.ov_len ? sc : -i };
        }
        for (int a = 1; a < k; a++) { SR t = sr[a]; int b = a; while (b > 0 && sr[b - 1].sc < t.sc) { sr[b] = sr[b - 1]; b--; } sr[b] = t; }
        G.ov_nres = PAP_MIN(k, (int)PAP_COUNTOF(G.ov_res));
        for (int i = 0; i < G.ov_nres; i++) G.ov_res[i] = (uint32_t)sr[i].i;
        G.ov_sel = 0;
        G.ov_sy = 0;
        break;
    }
    case OV_LANG: {
        typedef struct { int i, sc; } LR;
        static LR lr[1024];
        int k = 0, n = PAP_MIN(lang_count(), 1024);
        for (int i = 0; i < n; i++) {
            int sc = comp_score(lang_label(i), G.ov_text, G.ov_len), si = comp_score(lang_get(i)->id, G.ov_text, G.ov_len);
            if (si > sc) sc = si;
            if (sc >= 0) lr[k++] = (LR){ i, G.ov_len ? sc : 0 };
        }
        for (int a = 1; a < k; a++) {
            LR t = lr[a];
            int b = a;
            while (b > 0 && (lr[b - 1].sc < t.sc || (lr[b - 1].sc == t.sc && strcasecmp(lang_label(lr[b - 1].i), lang_label(t.i)) > 0))) { lr[b] = lr[b - 1]; b--; }
            lr[b] = t;
        }
        G.ov_nres = PAP_MIN(k, (int)PAP_COUNTOF(G.ov_res));
        for (int i = 0; i < G.ov_nres; i++) G.ov_res[i] = (uint32_t)lr[i].i;
        G.ov_sel = 0;
        G.ov_sy = 0;
        break;
    }
    case OV_TOOLS: {
        const ToolRow *tr;
        int n = tools_rows(&tr);
        G.ov_nres = 0;
        for (int i = 0; i < n && G.ov_nres < (int)PAP_COUNTOF(G.ov_res); i++) {
            const char *nm = lang_label(tr[i].lang);
            if (G.ov_len && !strcasestr(nm, G.ov_text) && !strcasestr(tr[i].lsp, G.ov_text) && !strcasestr(tr[i].run, G.ov_text)) continue;
            G.ov_res[G.ov_nres++] = (uint32_t)i;
        }
        if (G.ov_sel >= G.ov_nres) G.ov_sel = 0;
        break;
    }
    case OV_FIND:
        if (d && d->tool) { ref_query_set(d, G.ov_text); break; }
        snprintf(G.find, sizeof(G.find), "%s", G.ov_text);
        if (d && G.ov_len && is_regex_query(G.ov_text)) {
            uint64_t ml = 0;
            int64_t r = regex_find(d, G.ov_origin, 1, &ml);
            if (r >= 0) select_match(d, r, (size_t)ml);
        } else if (d && G.ov_len) {
            int64_t r = doc_find(d, G.ov_origin, G.ov_text, (size_t)G.ov_len, 1);
            if (r >= 0) select_match(d, r, (size_t)G.ov_len);
        }
        find_count(d);
        break;
    default: break;
    }
}
static int is_regex_query(const char *q) { size_t n = strlen(q); return n >= 3 && q[0] == '/' && q[n - 1] == '/'; }
static int64_t regex_find(Doc *d, uint64_t from, int dir, uint64_t *mlen) {
    if (d->len > (64u << 20)) { msg("Regex search is limited to files under 64 MB"); return -1; }
    char pat[512];
    snprintf(pat, sizeof(pat), "%.*s", (int)strlen(G.find) - 2, G.find + 1);
    char *t = doc_text(d, 0, d->len);
    size_t ms, me;
    int64_t r = -1;
    if (dir > 0) {
        if (search_regex_find(t, d->len, pat, from, &ms, &me) || (from && search_regex_find(t, d->len, pat, 0, &ms, &me))) {
            r = (int64_t)ms; *mlen = me - ms;
        }
    } else {
        size_t p = 0;
        while (search_regex_find(t, d->len, pat, p, &ms, &me) && ms < from) {
            r = (int64_t)ms; *mlen = me - ms;
            p = me > ms ? me : ms + 1;
            if (p >= d->len) break;
        }
    }
    free(t);
    return r;
}
static void replace_all(Doc *d, const char *find, const char *repl) {
    size_t fn = strlen(find), rn = strlen(repl);
    if (!fn || is_regex_query(find)) { msg("Replace All works with plain text"); return; }
    doc_push_undo(d);
    uint64_t pos = 0;
    int count = 0;
    for (;;) {
        int64_t r = doc_find(d, pos, find, fn, 0);
        if (r < 0) break;
        raw_delete(d, (uint64_t)r, (uint64_t)r + fn);
        raw_insert(d, (uint64_t)r, repl, rn);
        pos = (uint64_t)r + rn;
        count++;
        if (count > 1000000) break;
    }
    d->cur = d->anchor = PAP_MIN(d->cur, d->len);
    edit_end(d, CO_NONE);
    msg("Replaced %d occurrence%s of “%s”", count, count == 1 ? "" : "s", find);
}
static void find_next(int dir) {
    Doc *d = app_doc();
    if (!d || !G.find[0]) return;
    if (is_regex_query(G.find)) {
        uint64_t ml = 0;
        int64_t r = regex_find(d, dir > 0 ? sel_b(d) : sel_a(d), dir, &ml);
        if (r < 0) { msg("%s: no match", G.find); return; }
        select_match(d, r, (size_t)ml);
        find_count(d);
        return;
    }
    size_t n = strlen(G.find);
    int64_t r = dir > 0 ? doc_find(d, sel_b(d), G.find, n, 1) : doc_find_back(d, sel_a(d), G.find, n, 1);
    if (r < 0) { msg("“%s” not found", G.find); return; }
    select_match(d, r, n);
    find_count(d);
    char st[64];
    app_find_status(st, sizeof(st));
    msg("%s · “%s”", st, G.find);
}
static void nav_push(void);
static void goto_line(Doc *d, const char *s) {
    nav_push();
    long L = atol(s), C = 0;
    const char *colon = strchr(s, ':');
    if (colon) C = atol(colon + 1);
    if (L < 1) L = 1;
    uint64_t line = PAP_MIN((uint64_t)(L - 1), d->lf);
    uint64_t off = C > 1 ? off_of_col(d, line, C - 1) : doc_line_start(d, line);
    d->cur = d->anchor = off;
    d->want_col = -1;
    center_line(d, line);
}
static void on_setval(void *ctx, int ok, JVal *body, const char *m) {
    (void)ctx;
    if (ok) { dap_select_frame(dap_selected_frame()); msg("Value set: %s", jstr(body, "result", "")); }
    else msg("Could not set the value: %s", m ? m : "error");
    plat_redraw();
}
static void open_hit(int i) {
    const SearchHit *h;
    int n = search_results(&h);
    if (i < 0 || i >= n) return;
    goto_path_line(search_path(h[i].file), h[i].line, h[i].col);
    Doc *sd = app_doc();
    if (sd) { sd->anchor = sd->cur; sd->cur = PAP_MIN(sd->len, sd->cur + (uint64_t)h[i].len); }
}
void ov_commit(int shift) {
    Doc *d = app_doc();
    switch (G.ov) {
    case OV_FILE:
        if (G.ov_nres && G.proj) {
            char p[PATH_MAX];
            snprintf(p, sizeof(p), "%s/%s", G.proj->root, proj_rel(G.proj, G.ov_res[G.ov_sel]));
            G.ov = OV_NONE;
            open_doc(p, 1);
        }
        break;
    case OV_LINE:
        G.ov = OV_NONE;
        if (d) goto_line(d, G.ov_text);
        break;
    case OV_FIND:
        if (d && d->tool) G.ov = OV_NONE;
        else find_next(shift ? -1 : 1);
        break;
    case OV_ARRAY: {
        G.ov = OV_NONE;
        int n = atoi(G.ov_text);
        if (n < 1) { msg("View as Array: type how many elements"); break; }
        G.va_count = n;
        if (!dap_view_as_array(G.va_var, n)) msg("View as Array works on pointers and arrays while the program is paused");
        break;
    }
    case OV_WATCH:
        G.ov = OV_NONE;
        if (G.ov_len && G.watch_edit >= 0) dap_watch_set_expr(G.watch_edit, G.ov_text);
        else if (G.ov_len) { dap_watch_add(G.ov_text); G.show_panel = 1; G.panel_tab = PT_WATCH; }
        G.watch_edit = -1;
        break;
    case OV_MEMORY:
        G.ov = OV_NONE;
        if (G.ov_len) mem_open(G.ov_text);
        break;
    case OV_PSEARCH: {
        if (!G.proj) { G.ov = OV_NONE; msg("Open a folder first (Command+O) to search a project"); break; }
        const SearchHit *h;
        int n = search_results(&h);
        if (!search_busy() && n && !strcmp(search_query(), G.ov_text) && G.ov_sel < n) {
            G.ov = OV_NONE;
            open_hit(G.ov_sel);
        } else if (G.ov_len && strcmp(search_query(), G.ov_text)) search_start(G.proj, G.ov_text);
        break;
    }
    case OV_REPLACE:
        G.ov = OV_NONE;
        if (d && G.find[0]) replace_all(d, G.find, G.ov_text);
        break;
    case OV_NEWFILE: case OV_NEWDIR: case OV_FRENAME: {
        int mode = G.ov;
        char nm2[256];
        snprintf(nm2, sizeof(nm2), "%s", G.ov_text);
        G.ov = OV_NONE;
        side_file_op(mode, nm2);
        break;
    }
    case OV_REFS:
        if (G.ov_nres) {
            G.ov = OV_NONE;
            nav_push();
            refs_go((int)G.ov_res[G.ov_sel]);
        }
        break;
    case OV_SYMBOL:
        if (G.ov_nres && d) {
            Sym *sy = &SYMS[G.ov_res[G.ov_sel]];
            G.ov = OV_NONE;
            nav_push();
            uint64_t L = PAP_MIN((uint64_t)sy->line, d->lf);
            d->cur = d->anchor = first_nonspace(d, L);
            d->want_col = -1;
            center_line(d, L);
        }
        break;
    case OV_TOOLS: {
        const ToolRow *tr;
        int n = tools_rows(&tr);
        if (G.ov_nres && n > 0) {
            const ToolRow *r = &tr[G.ov_res[G.ov_sel]];
            int missing = (r->run[0] && !r->run_path[0]) || (r->dbg[0] && !r->dbg_path[0]) || (r->lsp[0] && !r->lsp_path[0]);
            if (missing && r->install[0]) {
                plat_clipboard_set(r->install, strlen(r->install));
                msg("Copied: %s", r->install);
            } else if (missing) {
                msg("%s: install %s%s%s yourself, then reopen Language Tools", lang_label(r->lang),
                    !r->run_path[0] ? r->run : "", !r->dbg_path[0] && r->dbg[0] ? " " : "", !r->dbg_path[0] ? r->dbg : "");
            } else {
                msg("%s: everything it needs is installed", lang_label(r->lang));
            }
        }
        break;
    }
    case OV_RENAME:
        G.ov = OV_NONE;
        rename_commit(G.ov_text);
        break;
    case OV_LANG:
        G.ov = OV_NONE;
        if (d && G.ov_nres) {
            int l = (int)G.ov_res[G.ov_sel];
            comp_close();
            G.sig_open = 0;
            if (shift && strchr(d->name, '.')) { assoc_set(d->name, l); msg("Language: %s for all .%s files", lang_label(l), name_ext(d->name)); }
            else { doc_set_lang(d, l); d->lang_set = 1; msg("Language: %s", lang_label(l)); }
        }
        break;
    case OV_RUNCFG: {
        G.ov = OV_NONE;
        cfg_field_store();
        CfgSet *cs = cs_cur(1);
        if (!cs) break;
        free(cs->c);
        cs->c = G.cfg_list;
        cs->n = cs->cap = G.cfg_n;
        cs->sel = PAP_MIN(G.cfg_sel, G.cfg_n - 1);
        G.cfg_list = NULL;
        G.cfg_n = 0;
        char l[128];
        app_cfg_label(l, sizeof(l));
        msg("Run configuration: %s — Run (⌘R) and Debug (⌘Y) use it", l);
        app_save_session();
        break;
    }
    case OV_SETTINGS:
        if (G.ov_sel < G.ov_nres) G.key_rec = (int)G.ov_res[G.ov_sel];
        break;
    case OV_BPLIST:
        if (G.ov_sel < G.ov_nres) {
            int di = (int)(G.ov_res[G.ov_sel] >> 16), k = (int)(G.ov_res[G.ov_sel] & 0xffff);
            if (di < G.ndocs && k < G.docs[di]->nbp) {
                Doc *bd = G.docs[di];
                if (shift) { bp_enable(bd, bd->bp[k], bd->bpoff[k]); break; }
                G.ov = OV_NONE;
                switch_doc(di);
                bd->cur = bd->anchor = doc_line_start(bd, (uint64_t)bd->bp[k]);
                ensure_visible(bd);
            }
        }
        break;
    case OV_EVAL:
        G.ov = OV_NONE;
        if (G.ov_len) { panel_show(PT_LLDB, 0); lldb_printf("%s\n", G.ov_text); dap_repl(G.ov_text); }
        break;
    case OV_SETVAL: {
        G.ov = OV_NONE;
        DVar *v = G.setval_var;
        if (!v || !dap_var_live(v) || !G.ov_len) break;
        char e[1400];
        snprintf(e, sizeof(e), "%s = %s", v->eval && *v->eval ? v->eval : v->name, G.ov_text);
        dap_evaluate(e, "repl", on_setval, NULL);
        break;
    }
    case OV_PFILTER: G.ov = OV_NONE; break;
    case OV_MEMSET: G.ov = OV_NONE; if (G.ov_len) mem_write_cmd(G.ov_text); break;
    case OV_MEMFIND: mx_find_go(shift ? -1 : 1); break;
    case OV_MEMMARK: G.ov = OV_NONE; mx_mark_add(G.ov_text); break;
    case OV_GITCOMMIT: git_commit_go(shift); break;
    case OV_GITASK: git_ask_done(); break;
    case OV_GITBRANCH:
        G.ov = OV_NONE;
        if (!G.ov_len) break;
        for (char *p = G.ov_text; *p; p++) if (*p == ' ') *p = '-';
        git_show(0);
        git_do(GA_NEW_BRANCH, G.ov_text, G.git_at[0] ? G.git_at : NULL);
        G.git_at[0] = 0;
        break;
    case OV_BPCOND:
        G.ov = OV_NONE;
        if (G.bp_edit_doc && doc_alive(G.bp_edit_doc)) {
            bp_set_cond(G.bp_edit_doc, G.bp_edit_line, G.ov_text);
            msg(G.ov_len ? "Breakpoint condition set" : "Breakpoint condition cleared");
        }
        break;
    }
}
static int utf8_count(const char *s) {
    int n = 0;
    for (; *s; s++) if ((*s & 0xC0) != 0x80) n++;
    return n;
}
void app_set_marked(const char *s) {
    snprintf(G.marked, sizeof(G.marked), "%s", s ? s : "");
    plat_redraw();
}
static void xsel_copy(void) {
    char *s = xsel_text();
    if (s && *s) { plat_clipboard_set(s, strlen(s)); msg("Copied"); }
    free(s);
}
void app_insert_text(const char *s) {
    if (xsel_active()) { xsel_clear(); plat_redraw(); }
    if (G.hover_sticky) { G.hover_sticky = 0; G.hover_visible = 0; }
    if (G.qf_open) qf_close();
    size_t n = strlen(s);
    G.marked[0] = 0;
    if (!n) { plat_redraw(); return; }
    if (G.ov == OV_SETTINGS && G.key_rec >= 0) { plat_redraw(); return; }
    if (G.ov == OV_ARRAY) G.va_auto = 0;
    Doc *rd = app_doc();
    if (!G.ov && rd && rd->tool && G.focus == FOCUS_EDITOR && !app_term_focused() && (unsigned char)s[0] >= 0x20) {
        if (rd->tool == 5) return;
        ov_open(OV_FIND);
    }
    if (G.ov) {
        if (G.ov_all) { G.ov_len = 0; G.ov_text[0] = 0; G.ov_all = 0; }
        for (size_t i = 0; i < n && G.ov_len < (int)sizeof(G.ov_text) - 1; i++) {
            if ((unsigned char)s[i] < 0x20 && !(s[i] == '\n' && G.ov == OV_GITCOMMIT)) continue;
            if (G.ov == OV_LINE && !isdigit((unsigned char)s[i]) && s[i] != ':') continue;
            G.ov_text[G.ov_len++] = s[i];
        }
        G.ov_text[G.ov_len] = 0;
        ov_changed();
        plat_redraw();
        return;
    }
    if (app_term_focused()) {
        term_send(s, n);
        plat_redraw();
        return;
    }
    if ((unsigned char)s[0] < 0x20 && s[0] != '\t') return;
    Doc *d = app_doc();
    if (!d) { new_doc(); d = app_doc(); }
    if (d->ro) { msg("%s is read-only", d->name); plat_redraw(); return; }
    if (d->nx) {
        if (G.comp_open) comp_close();
        mc_apply(d, op_insert, s, 1);
        update_title();
        plat_redraw();
        return;
    }
    int kind = utf8_count(s) == 1 ? CO_TYPE : CO_NONE;
    const Lang *PL = lang_get(d->lang);
    if (n == 1 && PL->mode == LMODE_CODE && d->lang != LANG_NONE) {
        char ch = s[0];
        int next = doc_byte(d, d->cur), prev = d->cur ? doc_byte(d, d->cur - 1) : -1;
        if (ch == ';' && !has_sel(d) && semi_lang(d)) {
            if (next == ';') { set_cur(d, d->cur + 1, 0); plat_redraw(); return; }
            uint64_t L0 = doc_line_of(d, d->cur), ls0 = doc_line_start(d, L0), le0 = doc_line_end(d, L0), p = d->cur, q = ls0;
            while (p < le0 && (doc_byte(d, p) == ')' || doc_byte(d, p) == ']')) p++;
            while (q < d->cur && (doc_byte(d, q) == ' ' || doc_byte(d, q) == '\t')) q++;
            char hd[5] = "";
            doc_read(d, q, PAP_MIN((uint64_t)4, le0 - q), hd);
            int isfor = !strncmp(hd, "for", 3) && (hd[3] == ' ' || hd[3] == '(');
            if (p > d->cur && rest_blank(d, p) && !isfor) { d->cur = d->anchor = p; G.autopair_pending = 0; }
        }
        int is_close = ch == ')' || ch == ']' || ch == '}' || ch == '"' || ch == '\'';
        if (is_close && !has_sel(d) && next == ch && G.autopair_pending > 0) {
            G.autopair_pending--;
            set_cur(d, d->cur + 1, 0);
            plat_redraw();
            return;
        }
        char close = ch == '(' ? ')' : ch == '[' ? ']' : ch == '{' ? '}' : 0;
        if ((ch == '"' || ch == '\'') && PL->quotes[0] && strchr(PL->quotes, ch) && !is_idc(prev) && (next < 0 || !is_idc(next)) && next != ch)
            close = ch;
        if (close && ch != '{' && (next < 0 || !is_idc(next))) {
            if (has_sel(d)) {
                uint64_t a = sel_a(d), b = sel_b(d);
                char *t = doc_text(d, a, b);
                size_t tl = b - a;
                char *w = xmalloc(tl + 3);
                w[0] = ch;
                memcpy(w + 1, t, tl);
                w[tl + 1] = close;
                ed_replace_sel(d, w, tl + 2, CO_NONE);
                d->anchor = a + 1;
                d->cur = a + 1 + tl;
                free(t);
                free(w);
            } else {
                char pair[2] = { ch, close };
                ed_replace_sel(d, pair, 2, CO_NONE);
                d->cur--;
                d->anchor = d->cur;
                G.autopair_pending++;
                comp_after_insert(d, s);
            }
            update_title();
            plat_redraw();
            return;
        }
    }
    if (!strcmp(s, "}") && !has_sel(d)) {
        uint64_t ls = doc_line_start(d, doc_line_of(d, d->cur));
        int ws = 1;
        for (uint64_t p = ls; p < d->cur; p++) { int c = doc_byte(d, p); if (c != ' ' && c != '\t') { ws = 0; break; } }
        int un;
        indent_unit(d, &un);
        if (ws && d->cur - ls >= (uint64_t)un && d->cur > ls) {
            doc_push_undo(d);
            uint64_t k = doc_byte(d, d->cur - 1) == '\t' ? 1 : (uint64_t)un;
            raw_delete(d, d->cur - k, d->cur);
            raw_insert(d, d->cur, "}", 1);
            d->cur++;
            d->anchor = d->cur;
            edit_end(d, CO_NONE);
            plat_redraw();
            return;
        }
    }
    ed_replace_sel(d, s, n, kind);
    comp_after_insert(d, s);
    if (s[0] == ' ' || s[0] == '\t') d->coalesce = CO_NONE;
    update_title();
    redraw_edit();
}
typedef struct { const char *name; int id; } Cmd;
#define EXT 0x100
uint64_t ident_start(Doc *d, uint64_t off) {
    while (off > 0 && is_idc(doc_byte(d, off - 1))) off--;
    return off;
}
static int clist_has(CList *l, const char *w) {
    for (int i = 0; i < l->nseen; i++) if (!strcmp(l->seen[i], w)) return 1;
    return 0;
}
CItem *clist_add(CList *l, const char *label, const char *insert, const char *detail, int kind, int score, int lsp) {
    if (l->n >= 300 || clist_has(l, insert)) return NULL;
    PAP_GROW(l->v, l->cap, l->n + 1);
    PAP_GROW(l->seen, l->capseen, l->nseen + 1);
    CItem *it = &l->v[l->n++];
    it->label = xstrdup(label);
    it->insert = xstrdup(insert);
    it->filter = xstrdup(insert);
    it->detail = detail ? xstrdup(detail) : NULL;
    it->kind = kind;
    it->score = score;
    it->lsp = lsp;
    it->snippet = 0;
    it->doc = NULL;
    l->seen[l->nseen++] = it->insert;
    return it;
}
int citem_cmp(const void *a, const void *b) {
    const CItem *x = a, *y = b;
    if (x->score != y->score) return y->score - x->score;
    return strcasecmp(x->insert, y->insert);
}
void sig_request(Doc *d) {
    G.sig_doc = d;
    G.sig_line = (int64_t)doc_line_of(d, d->cur);
    G.sig_token++;
    if (lsp_signature(d, d->cur, on_sig, (void *)(uintptr_t)G.sig_token)) return;
    int argi = 0, pa[16], pb[16];
    const ApiEnt *e = lsp_active(d) ? NULL : api_call(d, d->cur, &argi);
    int np = e ? api_params(e, pa, pb, 16) : -1;
    if (np < 0) { G.sig_open = 0; return; }
    int i = argi < np ? argi : np && !strncmp(e->sig + pa[np - 1], "...", 3) ? np - 1 : -1;
    on_sig((void *)(uintptr_t)G.sig_token, e->sig, i >= 0 ? pa[i] : 0, i >= 0 ? pb[i] : 0);
}
static int sys_path(const char *p) {
    return !p[0] || !strncmp(p, "/usr/", 5) || !strncmp(p, "/System/", 8) || !strncmp(p, "/Library/Developer/", 19) || !strncmp(p, "/Applications/Xcode", 18) || strstr(p, "compiler-rt");
}
static int split_loc(const char *loc, Problem *p) {
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", loc);
    char *c2 = strrchr(tmp, ':');
    if (!c2 || !isdigit((unsigned char)c2[1])) return 0;
    int last = atoi(c2 + 1);
    *c2 = 0;
    char *c1 = strrchr(tmp, ':');
    if (c1 && isdigit((unsigned char)c1[1])) { p->line = atoi(c1 + 1) - 1; p->col = last - 1; *c1 = 0; }
    else { p->line = last - 1; p->col = 0; }
    snprintf(p->path, sizeof(p->path), "%s", tmp);
    return p->path[0] != 0;
}
int frame_parse(const char *line, Problem *p) {
    const char *h = line;
    while (*h == ' ' || *h == '\t') h++;
    if (*h != '#' || !isdigit((unsigned char)h[1])) return 0;
    const char *q = h + 1;
    while (isdigit((unsigned char)*q)) q++;
    if (*q != ' ') return 0;
    int num = atoi(h + 1);
    while (*q == ' ') q++;
    if (!strncmp(q, "0x", 2)) {
        const char *in = strstr(q, " in ");
        if (!in) return 0;
        q = in + 4;
    }
    const char *fe = q;
    while (*fe && *fe != ' ') fe++;
    char func[200];
    snprintf(func, sizeof(func), "%.*s", (int)PAP_MIN(fe - q, 199), q);
    char *plus = strstr(func, "+0x");
    if (plus) *plus = 0;
    prob_init(p);
    p->depth = 1;
    p->severity = 4;
    p->src = PS_SAN;
    p->sys = 1;
    snprintf(p->msg, sizeof(p->msg), "#%d %s", num, func);
    while (*fe == ' ') fe++;
    if (*fe && *fe != '(') {
        const char *ce = fe;
        while (*ce && *ce != ' ') ce++;
        char loc[1024];
        snprintf(loc, sizeof(loc), "%.*s", (int)PAP_MIN(ce - fe, 1023), fe);
        if (split_loc(loc, p)) p->sys = sys_path(p->path);
    }
    return 1;
}
int parse_compile(const char *line, Problem *p) {
    const char *c1 = strchr(line, ':');
    if (!c1 || c1 == line || line[0] == ' ' || !isdigit((unsigned char)c1[1])) return 0;
    char *e;
    long ln = strtol(c1 + 1, &e, 10), cl = 0;
    if (*e == ':' && isdigit((unsigned char)e[1])) cl = strtol(e + 1, &e, 10);
    if (*e != ':' || ln <= 0) return 0;
    const char *m = e + 1;
    while (*m == ' ') m++;
    int run = !strncmp(m, "runtime error", 13);
    int sev = !strncmp(m, "error", 5) || !strncmp(m, "fatal error", 11) || run ? 1 : !strncmp(m, "warning", 7) ? 2 : !strncmp(m, "note", 4) || !strncmp(m, "remark", 6) ? 3 : 0;
    if (!sev) return 0;
    prob_init(p);
    snprintf(p->path, sizeof(p->path), "%.*s", (int)(c1 - line), line);
    p->line = (int)ln - 1;
    p->col = cl > 0 ? (int)cl - 1 : 0;
    p->severity = sev;
    const char *body = strchr(m, ':');
    snprintf(p->msg, sizeof(p->msg), "%s", body && !run ? body + 1 + (body[1] == ' ') : m);
    if (run) p->src = PS_SAN;
    prob_code(p);
    return 1;
}
static void parse_problems(void) {
    size_t n;
    char *s = con_copy_from(G.run_con_start, &n);
    G.ncprob = 0;
    PROB_GEN++;
    int cap = G.capcprob;
    prob_parse(s, PS_BUILD, G.run_cwd, &G.cprob, &G.ncprob, &cap);
    G.capcprob = cap;
    free(s);
    prob_fixits();
    int top = 0;
    for (int i = 0; i < G.ncprob; i++) top += !G.cprob[i].depth;
    if (top) msg("%d problem%s in the output — ⌘' jumps to the next one", top, top > 1 ? "s" : "");
}
Problem *PALL, *PTMP;
int NPALL, CAPPALL, NPTMP, CAPPTMP;
static PRow *PROWS;
static int NPROWS, CAPPROWS;
static uint64_t PSET[1024];
static int NPSET;
uint64_t pkey(const char *a, const char *b, int line) {
    uint64_t h = 1469598103934665603ull;
    for (const char *s = a; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ull; }
    h ^= (uint64_t)(line + 7) * 0x9E3779B97F4A7C15ull;
    for (const char *s = b; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ull; }
    return h ? h : 1;
}
int pset_has(uint64_t k) {
    for (int i = 0; i < NPSET; i++) if (PSET[i] == k) return 1;
    return 0;
}
void pset_toggle(uint64_t k) {
    for (int i = 0; i < NPSET; i++) if (PSET[i] == k) { PSET[i] = PSET[--NPSET]; return; }
    if (NPSET < (int)PAP_COUNTOF(PSET)) PSET[NPSET++] = k;
}
int app_problems(const Problem **out) {
    prob_collect();
    *out = PALL;
    return NPALL;
}
void app_prob_counts(int *ne, int *nw, int *nn) {
    *ne = *nw = *nn = 0;
    prob_collect();
    for (int i = 0; i < NPALL; i++) {
        if (PALL[i].depth) continue;
        if (PALL[i].severity == 1) (*ne)++;
        else if (PALL[i].severity == 2) (*nw)++;
        else (*nn)++;
    }
}
static void row_push(int kind, int idx, int n) {
    PAP_GROW(PROWS, CAPPROWS, NPROWS + 1);
    PROWS[NPROWS++] = (PRow){ kind, idx, n };
}
int app_prob_rows(const PRow **rows) {
    prob_collect();
    NPROWS = 0;
    for (int i = 0; i < NPALL;) {
        int g1 = i, vis = 0;
        while (g1 < NPALL && (PALL[g1].depth || !strcmp(PALL[g1].path, PALL[i].path))) { if (!PALL[g1].depth && prob_pass(&PALL[g1])) vis++; g1++; }
        if (vis) {
            row_push(0, i, vis);
            if (!pset_has(pkey("group", PALL[i].path, 0))) {
                for (int t = i; t < g1; t++) {
                    if (PALL[t].depth || !prob_pass(&PALL[t])) continue;
                    int nk = 0;
                    while (t + 1 + nk < g1 && PALL[t + 1 + nk].depth) nk++;
                    row_push(1, t, nk);
                    if (nk && prob_open(&PALL[t])) for (int c = 1; c <= nk; c++) row_push(2, t + c, 0);
                }
            }
        }
        i = g1;
    }
    *rows = PROWS;
    return NPROWS;
}
static void nav_push(void);
void goto_path_line(const char *path, int line, int col) {
    nav_push();
    Doc *d = open_doc(path, 1);
    if (!d) return;
    uint64_t L = PAP_MIN((uint64_t)PAP_MAX(line, 0), d->lf);
    uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
    d->cur = d->anchor = PAP_MIN(ls + (uint64_t)PAP_MAX(col, 0), le);
    d->want_col = -1;
    center_line(d, L);
    G.focus = FOCUS_EDITOR;
}
static void goto_problem(int i) {
    prob_collect();
    static int *tops;
    static int captops;
    if (NPALL > captops) { captops = NPALL + 16; tops = xrealloc(tops, (size_t)captops * sizeof(int)); }
    int n = 0;
    for (int k = 0; k < NPALL; k++) if (!PALL[k].depth && prob_pass(&PALL[k]) && PALL[k].line >= 0) tops[n++] = k;
    if (!n) { msg("No problems"); return; }
    i = ((i % n) + n) % n;
    G.prob_cursor = i;
    G.prob_sel = tops[i];
    prob_goto(&PALL[tops[i]]);
}
int app_prob_fixable(const Problem *p) { return prob_diag(p) != NULL || prob_fresh(p); }
void app_prob_fix_title(const Problem *p, char *out, size_t cap) {
    const Diag *g = prob_diag(p);
    if (g) { snprintf(out, cap, "%s", g->fix && *g->fix ? g->fix : "Apply the suggested fix"); return; }
    if (!p->fx) { out[0] = 0; return; }
    if (p->fxl == p->fxel && p->fxc == p->fxec) snprintf(out, cap, "Insert ‘%s’", p->fxt);
    else if (!p->fxt[0]) snprintf(out, cap, "Delete the marked text");
    else snprintf(out, cap, "Replace with ‘%s’", p->fxt);
}
int app_fix_count(void) {
    prob_collect();
    int n = 0;
    for (int i = 0; i < NPALL; i++) n += !PALL[i].depth && app_prob_fixable(&PALL[i]);
    return n;
}
void app_ov_open(int mode) { ov_open(mode); }
int literal_at(Doc *d, uint64_t p, uint64_t *a, uint64_t *b) {
    uint64_t s = p, e = p;
    for (int g = 0; g < 80 && s > 0; g++) {
        int c = doc_byte(d, s - 1);
        if (!(isalnum(c) || c == '.' || c == '\'' || c == '_' || c == '\\' || ((c == '+' || c == '-') && s >= 2 && strchr("eEpP", doc_byte(d, s - 2))))) break;
        s--;
    }
    for (int g = 0; g < 80 && e < d->len; g++) {
        int c = doc_byte(d, e);
        if (!(isalnum(c) || c == '.' || c == '\'' || c == '_' || c == '\\' || ((c == '+' || c == '-') && e > s && strchr("eEpP", doc_byte(d, e - 1))))) break;
        e++;
    }
    if (e <= s || e - s > 80) return 0;
    char t[96];
    doc_read(d, s, e - s, t);
    t[e - s] = 0;
    if (!conv_literal(t, (size_t)(e - s))) return 0;
    *a = s;
    *b = e;
    return 1;
}
static int col_target(double x) {
    int t = 0;
    if (G.colm_tb < 0) {
        for (int k = 0; k < G.mem_ncol; k++) if (k != G.colm_i && G.mem_colx[k] + G.mem_colw[k] / 2 < x) t++;
        return t;
    }
    int tb = G.colm_tb;
    x += G.colm_off;
    for (int s = 0; s < G.coln[tb]; s++) if (G.colshow[tb][s] != G.colm_i && (G.colb[tb][s] + G.colb[tb][s + 1]) / 2 < x) t++;
    return t;
}
static void col_move(void) {
    int to = G.colm_to, i = G.colm_i, n = G.colm_tb < 0 ? G.mem_ncol : G.coln[G.colm_tb], ord[TB_MAXC + 2], m = 0;
    if (n < 2 || n > 8 || to < 0 || to >= n) return;
    for (int s = 0; s < n; s++) {
        int v = G.colm_tb < 0 ? s : G.colshow[G.colm_tb][s];
        if (v != i) ord[m++] = v;
    }
    memmove(ord + to + 1, ord + to, (size_t)(m - to) * sizeof(int));
    ord[to] = i;
    if (G.colm_tb < 0) {
        int sz[8], kd[8];
        for (int s = 0; s < n; s++) { sz[s] = G.mem_col_size[ord[s]]; kd[s] = G.mem_col_kind[ord[s]]; }
        memcpy(G.mem_col_size, sz, (size_t)n * sizeof(int));
        memcpy(G.mem_col_kind, kd, (size_t)n * sizeof(int));
    } else {
        memcpy(G.colord[G.colm_tb], ord, (size_t)n * sizeof(int));
        G.colordn[G.colm_tb] = n;
    }
    app_save_session();
    msg("Column moved · right-click a column title to put the columns back");
}
static void col_reset_menu(int tb, double x, double y) {
    MItem m[] = { { "Reset Columns (order and widths)", 1, 1 } };
    if (pop_menu(m, 1, x, y) != 1) return;
    G.colordn[tb] = 0;
    for (int k = 0; k < TB_MAXC; k++) G.colw[tb][k] = 0;
    app_save_session();
}
void app_tool_set(const char *text) {
    Doc *d = app_doc();
    if (!d || !d->tool) return;
    ref_query_set(d, text);
}
int app_prob_open(int idx) {
    if (idx < 0) { int g = -1 - idx; return g < NPALL && !pset_has(pkey("group", PALL[g].path, 0)); }
    return idx < NPALL && prob_open(&PALL[idx]);
}
int analyzable(const char *p) {
    const char *dot = p ? strrchr(p, '.') : NULL;
    return dot && (!strcmp(dot, ".c") || !strcmp(dot, ".cc") || !strcmp(dot, ".cpp") || !strcmp(dot, ".cxx") || !strcmp(dot, ".m") || !strcmp(dot, ".mm"));
}
static void on_definition(void *ctx, const char *path, int line, int col) {
    (void)ctx;
    if (!path) { msg("No definition found"); return; }
    goto_path_line(path, line, col);
    plat_redraw();
}
static int definition_fallback(Doc *d, const char *w) {
    static const char *pre[] = { "def ", "fn ", "func ", "function ", "class ", "struct ", "sub ", "proc ", "let ", "var ", "const ", "type ", "enum ", "interface ", "#define ", NULL };
    char nd[300];
    for (const char **p = pre; *p; p++) {
        snprintf(nd, sizeof(nd), "%s%s", *p, w);
        int64_t r = doc_find(d, 0, nd, strlen(nd), 0);
        if (r >= 0) {
            uint64_t L = doc_line_of(d, (uint64_t)r);
            d->cur = d->anchor = (uint64_t)r + strlen(*p);
            center_line(d, L);
            return 1;
        }
    }
    return 0;
}
static void goto_definition_at(Doc *d, uint64_t off) {
    uint64_t a, b;
    word_at(d, off, &a, &b);
    if (b <= a || b - a > 200) return;
    if (lsp_definition(d, off, on_definition, NULL)) return;
    char w[256];
    doc_read(d, a, b - a, w);
    w[b - a] = 0;
    if (!definition_fallback(d, w)) msg("No definition of “%s” found (no language server for %s)", w, lang_label(d->lang));
}
static const Cmd CMDS[] = {
    { "moveLeft:", C_LEFT }, { "moveBackward:", C_LEFT }, { "moveRight:", C_RIGHT }, { "moveForward:", C_RIGHT },
    { "moveUp:", C_UP }, { "moveDown:", C_DOWN },
    { "moveWordLeft:", C_WLEFT }, { "moveWordBackward:", C_WLEFT }, { "moveWordRight:", C_WRIGHT }, { "moveWordForward:", C_WRIGHT },
    { "moveToBeginningOfLine:", C_BOL }, { "moveToLeftEndOfLine:", C_BOL }, { "moveToBeginningOfParagraph:", C_BOL },
    { "moveToEndOfLine:", C_EOL }, { "moveToRightEndOfLine:", C_EOL }, { "moveToEndOfParagraph:", C_EOL },
    { "moveToBeginningOfDocument:", C_BOD }, { "moveToEndOfDocument:", C_EOD },
    { "pageUp:", C_PGUP }, { "pageDown:", C_PGDN }, { "scrollPageUp:", C_SPGUP }, { "scrollPageDown:", C_SPGDN },
    { "scrollToBeginningOfDocument:", C_STOP }, { "scrollToEndOfDocument:", C_SEND },
    { "moveLeftAndModifySelection:", C_LEFT | EXT }, { "moveBackwardAndModifySelection:", C_LEFT | EXT },
    { "moveRightAndModifySelection:", C_RIGHT | EXT }, { "moveForwardAndModifySelection:", C_RIGHT | EXT },
    { "moveUpAndModifySelection:", C_UP | EXT }, { "moveDownAndModifySelection:", C_DOWN | EXT },
    { "moveWordLeftAndModifySelection:", C_WLEFT | EXT }, { "moveWordBackwardAndModifySelection:", C_WLEFT | EXT },
    { "moveWordRightAndModifySelection:", C_WRIGHT | EXT }, { "moveWordForwardAndModifySelection:", C_WRIGHT | EXT },
    { "moveToBeginningOfLineAndModifySelection:", C_BOL | EXT }, { "moveToLeftEndOfLineAndModifySelection:", C_BOL | EXT },
    { "moveToBeginningOfParagraphAndModifySelection:", C_BOL | EXT },
    { "moveToEndOfLineAndModifySelection:", C_EOL | EXT }, { "moveToRightEndOfLineAndModifySelection:", C_EOL | EXT },
    { "moveToEndOfParagraphAndModifySelection:", C_EOL | EXT },
    { "moveToBeginningOfDocumentAndModifySelection:", C_BOD | EXT }, { "moveToEndOfDocumentAndModifySelection:", C_EOD | EXT },
    { "pageUpAndModifySelection:", C_PGUP | EXT }, { "pageDownAndModifySelection:", C_PGDN | EXT },
    { "moveParagraphBackwardAndModifySelection:", C_UP | EXT }, { "moveParagraphForwardAndModifySelection:", C_DOWN | EXT },
    { "deleteBackward:", C_BS }, { "deleteBackwardByDecomposingPreviousCharacter:", C_BS },
    { "deleteForward:", C_DEL }, { "deleteWordBackward:", C_WBS }, { "deleteWordForward:", C_WDEL },
    { "deleteToBeginningOfLine:", C_BOLBS }, { "deleteToEndOfLine:", C_EOLDEL }, { "deleteToEndOfParagraph:", C_EOLDEL },
    { "insertNewline:", C_NL }, { "insertNewlineShift:", C_NL | EXT }, { "insertLineBreak:", C_NL }, { "insertNewlineIgnoringFieldEditor:", C_NL },
    { "insertTab:", C_TAB }, { "insertTabIgnoringFieldEditor:", C_TAB }, { "insertBacktab:", C_BACKTAB },
    { "cancelOperation:", C_CANCEL }, { "complete:", C_COMPLETE }, { "centerSelectionInVisibleArea:", C_CENTER },
    { "rosettaInterrupt:", C_INTERRUPT }, { "selectAll:", C_SELALL },
};
Term *app_term_of(int tab) { return tab == PT_LLDB ? lldb_term() : tab == PT_TERM ? shell_term() : run_term(); }
static int term_tab(void) { return !G.show_panel ? -1 : G.panel_tab == PT_CONSOLE ? 0 : G.panel_tab == PT_LLDB ? 1 : G.panel_tab == PT_TERM ? 2 : -1; }
int app_term_focused(void) { return G.focus == FOCUS_CONSOLE && term_tab() >= 0 && !G.ov; }
int64_t app_term_first(Term *t, int tab, int *rows) {
    int k = tab == PT_LLDB ? 1 : tab == PT_TERM ? 2 : 0;
    int64_t total = term_lines(t);
    *rows = (int)PAP_MAX(1.0, (G.r_con.h - 12) / G.lh);
    int64_t maxs = PAP_MAX((int64_t)0, total - *rows);
    if (G.term_sy[k] > (double)maxs) G.term_sy[k] = (double)maxs;
    return PAP_MAX((int64_t)0, total - *rows - (int64_t)G.term_sy[k]);
}
static void term_send(const char *s, size_t n) {
    int t = term_tab();
    if (t < 0 || !n) return;
    G.term_sy[t] = 0;
    if (t == 0) { if (!run_input(s, n)) msg("No program is running — press Run (⌘R)"); }
    else if (t == 1) lldb_input(s, n);
    else shell_input(s, n);
}
int app_term_key(int key, int ch, int mods) {
    int tt = term_tab();
    if (!app_term_focused()) return 0;
    Term *t = app_term_of(G.panel_tab);
    term_lock(t);
    int app = term_mode(t, TM_APP_CURSOR), alt = term_mode(t, TM_ALT), rows = term_rows(t);
    term_unlock(t);
    char b[24];
    int n = 0, m = 1 + ((mods & MOD_SHIFT) ? 1 : 0) + ((mods & MOD_ALT) ? 2 : 0) + ((mods & MOD_CTRL) ? 4 : 0);
    static const char *const fk[12] = { "OP", "OQ", "OR", "OS", "[15~", "[17~", "[18~", "[19~", "[20~", "[21~", "[23~", "[24~" };
    if (mods == MOD_ALT && (key == K_LEFT || key == K_RIGHT)) n = snprintf(b, sizeof(b), "\x1b%c", key == K_LEFT ? 'b' : 'f');
    else if (key >= K_UP && key <= K_END && key != K_PGUP && key != K_PGDN) {
        char c = "ABDCHF"[key == K_HOME ? 4 : key == K_END ? 5 : key - K_UP];
        n = m > 1 ? snprintf(b, sizeof(b), "\x1b[1;%d%c", m, c) : snprintf(b, sizeof(b), "\x1b%c%c", app ? 'O' : '[', c);
    } else if (key == K_PGUP || key == K_PGDN) {
        if ((mods & MOD_SHIFT) && !alt) {
            G.term_sy[tt] = PAP_MAX(0.0, G.term_sy[tt] + (key == K_PGUP ? 1 : -1) * PAP_MAX(1, rows - 2));
            plat_redraw();
            return 1;
        }
        n = snprintf(b, sizeof(b), "\x1b[%c~", key == K_PGUP ? '5' : '6');
    } else if (key == K_DEL) n = snprintf(b, sizeof(b), "\x1b[3~");
    else if (key == K_BS) n = snprintf(b, sizeof(b), "%s\x7f", (mods & MOD_ALT) ? "\x1b" : "");
    else if (key == K_RET) n = snprintf(b, sizeof(b), "\r");
    else if (key == K_TAB) n = snprintf(b, sizeof(b), "\t");
    else if (key == K_BACKTAB) n = snprintf(b, sizeof(b), "\x1b[Z");
    else if (key == K_ESC) {
        if (tt != 2 && !alt) { G.focus = FOCUS_EDITOR; plat_redraw(); return 1; }
        n = snprintf(b, sizeof(b), "\x1b");
    } else if (key >= K_F1 && key < K_F1 + 12) n = snprintf(b, sizeof(b), "\x1b%s", fk[key - K_F1]);
    else if (!key && (mods & MOD_CTRL) && ch) {
        int c = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
        int v = c >= 'a' && c <= 'z' ? c - 'a' + 1 : c == '@' || c == ' ' || c == '2' ? 0 : c == '[' ? 27 : c == '\\' ? 28 :
                c == ']' ? 29 : c == '^' || c == '6' ? 30 : c == '_' || c == '-' ? 31 : c == '?' ? 127 : -1;
        if (v < 0) return 0;
        if (mods & MOD_ALT) b[n++] = 0x1b;
        b[n++] = (char)v;
    } else return 0;
    if (n > 0) term_send(b, (size_t)n);
    plat_redraw();
    return 1;
}
static void term_cell_at(double x, double y, int64_t *L, int *col) {
    Term *t = app_term_of(G.panel_tab);
    term_lock(t);
    int rows;
    int64_t first = app_term_first(t, G.panel_tab, &rows);
    int64_t k = (int64_t)floor((y - G.r_con.y - 6) / G.lh);
    k = PAP_CLAMP(k, (int64_t)0, (int64_t)rows - 1);
    *L = term_dropped(t) + first + k;
    *col = PAP_CLAMP((int)floor((x - G.r_con.x - 8) / G.cw + 0.5), 0, term_cols(t));
    term_unlock(t);
}
static void term_mouse_sel(double x, double y, int clicks, int drag) {
    int64_t L;
    int col;
    term_cell_at(x, y, &L, &col);
    if (drag) {
        if (G.tsel_tab != G.panel_tab) return;
        G.tsel_l1 = L;
        G.tsel_c1 = col;
        G.tsel_on = 1;
        return;
    }
    G.tsel_tab = G.panel_tab;
    G.tsel_l0 = G.tsel_l1 = L;
    G.tsel_c0 = G.tsel_c1 = col;
    G.tsel_on = 0;
    if (clicks < 2) return;
    Term *t = app_term_of(G.panel_tab);
    term_lock(t);
    int n = 0;
    const TCell *c = term_line(t, L - term_dropped(t), &n, NULL);
    int a = PAP_MIN(col, n), b = a;
    if (clicks >= 3 || !c) { a = 0; b = n; }
    else {
        while (a > 0 && TC_CP(c[a - 1].ch) > ' ' && !strchr("\"'()[]{}<>|;", (int)TC_CP(c[a - 1].ch))) a--;
        while (b < n && TC_CP(c[b].ch) > ' ' && !strchr("\"'()[]{}<>|;", (int)TC_CP(c[b].ch))) b++;
    }
    term_unlock(t);
    G.tsel_c0 = a;
    G.tsel_c1 = b;
    G.tsel_on = b > a;
}
static void term_wheel(double dy) {
    int tt = term_tab();
    Term *t = app_term_of(G.panel_tab);
    term_lock(t);
    int alt = term_mode(t, TM_ALT), mouse = term_mode(t, TM_MOUSE) && term_mode(t, TM_MOUSE_SGR), app = term_mode(t, TM_APP_CURSOR);
    term_unlock(t);
    if (!alt) { G.term_sy[tt] = PAP_MAX(0.0, G.term_sy[tt] + dy / G.lh); return; }
    static double acc;
    acc += dy / G.lh;
    for (int i = 0; i < 20 && fabs(acc) >= 1; i++) {
        char b[32];
        int n = mouse ? snprintf(b, sizeof(b), "\x1b[<%d;1;1M", acc > 0 ? 64 : 65) : snprintf(b, sizeof(b), "\x1b%c%c", app ? 'O' : '[', acc > 0 ? 'A' : 'B');
        term_send(b, (size_t)n);
        acc += acc > 0 ? -1 : 1;
    }
}
static char *term_sel_text(void) {
    if (!G.tsel_on || G.tsel_tab != G.panel_tab) return NULL;
    Term *t = app_term_of(G.panel_tab);
    term_lock(t);
    char *s = term_text(t, G.tsel_l0, G.tsel_c0, G.tsel_l1, G.tsel_c1);
    term_unlock(t);
    return s;
}
static void lldb_line(const char *line) {
    while (*line == ' ') line++;
    if (!*line) { lldb_prompt(); return; }
    if (!dap_active()) { lldb_printf("No debug session — start one with Debug (⌘Y)\n"); lldb_prompt(); return; }
    static const char *const cont[] = { "c", "continue" }, *const over[] = { "n", "next" }, *const in[] = { "s", "step" }, *const out[] = { "finish", "fin" };
    int act = -1;
    for (int i = 0; i < 2; i++) {
        if (!strcmp(line, cont[i])) act = 3;
        else if (!strcmp(line, over[i])) act = 0;
        else if (!strcmp(line, in[i])) act = 1;
        else if (!strcmp(line, out[i])) act = 2;
    }
    if (act == 3) { run_resume(); lldb_prompt(); }
    else if (act >= 0) { run_debug_step(act); lldb_prompt(); }
    else dap_repl(line);
}
static void panel_show(int tab, int focus) {
    G.show_panel = 1;
    G.panel_tab = tab;
    G.focus = focus ? FOCUS_CONSOLE : FOCUS_EDITOR;
    if (tab == PT_TERM && !shell_alive()) {
        Doc *d = app_doc();
        char cwd[PATH_MAX] = "";
        if (G.proj) snprintf(cwd, sizeof(cwd), "%s", G.proj->root);
        else if (d && d->path) { snprintf(cwd, sizeof(cwd), "%s", d->path); char *sl = strrchr(cwd, '/'); if (sl && sl != cwd) *sl = 0; }
        Term *t = shell_term();
        term_lock(t);
        int fresh = term_lines(t) == term_rows(t) && !term_dropped(t);
        term_unlock(t);
        if (fresh) shell_start(cwd);
    }
    if (tab == PT_LLDB) {
        static int once;
        if (!once) { once = 1; lldb_prompt(); }
    }
}
static void overlay_command(int id) {
    if (G.ov == OV_SETTINGS && G.key_rec >= 0) { if (id == C_CANCEL) G.key_rec = -1; return; }
    if (G.ov == OV_RUNCFG && (id == C_TAB || id == C_BACKTAB || id == C_UP || id == C_DOWN)) {
        static const int ord[9] = { 0, 7, 8, 1, 2, 3, 4, 5, 6 };
        int pos = 0;
        for (int i = 0; i < 9; i++) if (ord[i] == G.cfg_field) pos = i;
        cfg_act(100 + ord[(pos + (id == C_TAB || id == C_DOWN ? 1 : 8)) % 9]);
        return;
    }
    if (G.ov == OV_BPLIST && (id == C_DEL || (id == C_BS && !G.ov_len)) && G.ov_sel < G.ov_nres) {
        int di = (int)(G.ov_res[G.ov_sel] >> 16), k = (int)(G.ov_res[G.ov_sel] & 0xffff);
        if (di < G.ndocs && k < G.docs[di]->nbp) bp_toggle(G.docs[di], G.docs[di]->bp[k]);
        bplist_build();
        return;
    }
    if (G.ov == OV_BPLIST && id == C_TAB) { ov_commit(1); return; }
    if (id == C_SELALL) { G.ov_all = G.ov_len > 0; return; }
    if (G.ov == OV_GITCOMMIT && (id & ~EXT) == C_NL) { app_insert_text("\n"); return; }
    if ((id == C_BS || id == C_WBS || id == C_BOLBS || id == C_DEL) && G.ov_all) id = C_BOLBS;
    if (id != C_UP && id != C_DOWN && id != C_PGUP && id != C_PGDN && id != C_NL && id != (C_NL | EXT)) G.ov_all = 0;
    switch (id) {
    case C_BS:
        if (G.ov_len) {
            G.ov_len--;
            while (G.ov_len && (G.ov_text[G.ov_len] & 0xC0) == 0x80) G.ov_len--;
            G.ov_text[G.ov_len] = 0;
            ov_changed();
        }
        break;
    case C_WBS: case C_BOLBS:
        G.ov_len = 0;
        G.ov_text[0] = 0;
        ov_changed();
        break;
    case C_UP: if (G.ov_sel > 0) G.ov_sel--; break;
    case C_DOWN: if (G.ov_sel + 1 < G.ov_nres) G.ov_sel++; break;
    case C_PGUP: G.ov_sel = PAP_MAX(0, G.ov_sel - 10); break;
    case C_PGDN: G.ov_sel = PAP_MAX(0, PAP_MIN(G.ov_nres - 1, G.ov_sel + 10)); break;
    case C_NL: ov_commit(0); break;
    case C_NL | EXT: ov_commit(1); break;
    case C_CANCEL: G.ov = OV_NONE; break;
    default: break;
    }
    double vis = PAP_MIN(14, G.ov_nres) * OV_ROW;
    double y = G.ov_sel * OV_ROW;
    if (y < G.ov_sy) G.ov_sy = y;
    else if (y + OV_ROW > G.ov_sy + vis) G.ov_sy = y + OV_ROW - vis;
}
void app_command(const char *sel) {
    if (xsel_active()) { xsel_clear(); plat_redraw(); }
    if (G.hover_sticky) { G.hover_sticky = 0; G.hover_visible = 0; }
    G.tip_on = 0;
    if (G.qf_open) {
        int up = !strcmp(sel, "moveUp:"), dn = !strcmp(sel, "moveDown:");
        if (up || dn) {
            for (int k = 0, s0 = G.qf_sel; k < G.qf_n; k++) {
                s0 = (s0 + (dn ? 1 : G.qf_n - 1)) % G.qf_n;
                if (G.qf_row[s0].kind != 3) { G.qf_sel = s0; break; }
            }
            plat_redraw();
            return;
        }
        if (!strcmp(sel, "insertNewline:")) { qf_apply(G.qf_sel); return; }
        qf_close();
        if (!strcmp(sel, "cancelOperation:")) { plat_redraw(); return; }
    }
    Doc *wd = app_doc();
    if (!G.ov && wd && wd->tool && G.focus == FOCUS_EDITOR && !app_term_focused()) {
        static const char *const UP[] = { "moveUp:", "scrollLineUp:", "pageUp:", "scrollPageUp:", "moveToBeginningOfDocument:", "scrollToBeginningOfDocument:" };
        static const char *const DN[] = { "moveDown:", "scrollLineDown:", "pageDown:", "scrollPageDown:", "moveToEndOfDocument:", "scrollToEndOfDocument:" };
        double st[3] = { G.lh * 2, PAP_MAX(G.lh, G.r_edit.h - 60), 1e9 }, dy = 0;
        for (int i = 0; i < 6; i++) {
            if (!strcmp(sel, UP[i])) dy = -st[i / 2];
            if (!strcmp(sel, DN[i])) dy = st[i / 2];
        }
        if (!strcmp(sel, "cancelOperation:")) ref_query_set(wd, "");
        else if (!strcmp(sel, "deleteBackward:") && wd->len) {
            ov_open(OV_FIND);
            G.ov_all = 0;
            while (G.ov_len && ((unsigned char)G.ov_text[G.ov_len - 1] & 0xC0) == 0x80) G.ov_len--;
            if (G.ov_len) G.ov_len--;
            G.ov_text[G.ov_len] = 0;
            ov_changed();
        }
        G.tool_sy = PAP_CLAMP(G.tool_sy + dy, 0.0, PAP_MAX(0.0, G.tool_h - G.r_edit.h + 40));
        plat_redraw();
        return;
    }
    int id = 0;
    for (size_t i = 0; i < PAP_COUNTOF(CMDS); i++)
        if (!strcmp(CMDS[i].name, sel)) { id = CMDS[i].id; break; }
    if (!id) return;
    if (G.ov) { overlay_command(id); plat_redraw(); return; }
    if (id == C_COMPLETE) { comp_trigger(1); plat_redraw(); return; }
    if (G.comp_open && comp_command(id)) { plat_redraw(); return; }
    if (app_term_focused()) {
        int b = id & ~EXT, m = (id & EXT) ? MOD_SHIFT : 0;
        int k = b == C_NL ? K_RET : b == C_BS ? K_BS : b == C_DEL ? K_DEL : b == C_TAB ? K_TAB : b == C_BACKTAB ? K_BACKTAB :
                b == C_CANCEL ? K_ESC : b == C_UP ? K_UP : b == C_DOWN ? K_DOWN : b == C_LEFT ? K_LEFT : b == C_RIGHT ? K_RIGHT :
                b == C_BOL ? K_HOME : b == C_EOL ? K_END : b == C_PGUP ? K_PGUP : b == C_PGDN ? K_PGDN : 0;
        if (b == C_SPGUP || b == C_SPGDN) { k = b == C_SPGUP ? K_PGUP : K_PGDN; m = MOD_SHIFT; }
        if (b == C_INTERRUPT) app_term_key(0, 'c', MOD_CTRL);
        else if (k) app_term_key(k, 0, m);
        plat_redraw();
        return;
    }
    Doc *d = app_doc();
    if (d && d->ro) {
        int b = id & ~EXT;
        if (b == C_BS || b == C_DEL || b == C_WBS || b == C_WDEL || b == C_BOLBS || b == C_EOLDEL || b == C_NL || b == C_TAB || b == C_BACKTAB) {
            msg("%s is read-only", d->name);
            plat_redraw();
            return;
        }
    }
    if (d && d->nx) {
        int base = id & ~EXT, ext = (id & EXT) ? 0x100 : 0;
        int mv = base == C_LEFT ? 1 : base == C_RIGHT ? 2 : base == C_UP ? 3 : base == C_DOWN ? 4 : base == C_WLEFT ? 5 :
                 base == C_WRIGHT ? 6 : base == C_BOL ? 7 : base == C_EOL ? 8 : 0;
        if (mv) { mc_apply(d, op_move, (void *)(intptr_t)(mv | ext), 0); plat_redraw(); return; }
        if (base == C_BS) { mc_apply(d, op_backspace, NULL, 1); update_title(); plat_redraw(); return; }
        if (base == C_DEL) { mc_apply(d, op_delete, NULL, 1); update_title(); plat_redraw(); return; }
        if (base == C_NL) { mc_apply(d, op_newline, NULL, 1); update_title(); plat_redraw(); return; }
        if (base == C_TAB || base == C_BACKTAB) { if (snip_tab(d, base == C_BACKTAB)) { plat_redraw(); return; } }
        mc_clear(d);
        if (base == C_CANCEL) { snip_end(); plat_redraw(); return; }
    }
    if (id == C_CANCEL) {
        snip_end();
        G.sig_open = 0;
        if (d && has_sel(d)) d->anchor = d->cur;
        plat_redraw();
        return;
    }
    if (!d) return;
    int ext = (id & EXT) != 0;
    int base = id & ~EXT;
    switch (base) {
    case C_LEFT:
        if (has_sel(d) && !ext) set_cur(d, sel_a(d), 0);
        else set_cur(d, prev_char(d, d->cur), ext);
        break;
    case C_RIGHT:
        if (has_sel(d) && !ext) set_cur(d, sel_b(d), 0);
        else set_cur(d, next_char(d, d->cur), ext);
        break;
    case C_UP: move_vert(d, -1, ext); break;
    case C_DOWN: move_vert(d, 1, ext); break;
    case C_WLEFT: set_cur(d, word_left(d, d->cur), ext); break;
    case C_WRIGHT: set_cur(d, word_right(d, d->cur), ext); break;
    case C_BOL: {
        uint64_t L = doc_line_of(d, d->cur), fn = first_nonspace(d, L), ls = doc_line_start(d, L), ra, rb;
        if (row_bounds(d, d->cur, &ra, &rb) && ra > ls && d->cur != ra) { set_cur(d, ra, ext); break; }
        set_cur(d, (d->cur == fn) ? ls : fn, ext);
        break;
    }
    case C_EOL: {
        uint64_t ra, rb, le = vis_line_end(d, doc_line_of(d, d->cur));
        set_cur(d, row_bounds(d, d->cur, &ra, &rb) && rb < le && d->cur != rb ? rb : le, ext);
        break;
    }
    case C_BOD: set_cur(d, 0, ext); break;
    case C_EOD: set_cur(d, d->len, ext); break;
    case C_PGUP: move_vert(d, -page_lines(), ext); break;
    case C_PGDN: move_vert(d, page_lines(), ext); break;
    case C_SPGUP: d->sy -= page_lines() * G.lh; clamp_scroll(d); break;
    case C_SPGDN: d->sy += page_lines() * G.lh; clamp_scroll(d); break;
    case C_STOP: d->sy = 0; break;
    case C_SEND: d->sy = app_max_sy(d); break;
    case C_BS: ed_backspace(d, 0, 0); break;
    case C_DEL: ed_delete_fwd(d, 0, 0); break;
    case C_WBS: ed_backspace(d, 1, 0); break;
    case C_WDEL: ed_delete_fwd(d, 1, 0); break;
    case C_BOLBS: ed_backspace(d, 0, 1); break;
    case C_EOLDEL: ed_delete_fwd(d, 0, 1); break;
    case C_NL: ed_newline(d); break;
    case C_TAB: if (!snip_tab(d, 0)) ed_tab(d, 0); break;
    case C_BACKTAB: if (!snip_tab(d, 1)) ed_tab(d, 1); break;
    case C_CENTER: center_line(d, doc_line_of(d, d->cur)); break;
    case C_INTERRUPT: if (run_state() != RS_IDLE) run_send("\x03", 1); break;
    case C_SELALL: d->anchor = 0; d->cur = d->len; break;
    default: break;
    }
    update_title();
    redraw_edit();
}
static void enc_menu(double x, double y);
#define GIT_ROWS 20000
static int GROW_F[GIT_ROWS];
static char GROW_S[GIT_ROWS];
int app_git_rows(const int **fi, const char **st, int *nst) {
    const GitInfo *g = git_info();
    int n = 0, a = 0;
    for (int i = 0; i < g->nfiles && n < GIT_ROWS; i++)
        if (g->files[i].x != ' ' && g->files[i].x != '?' && !git_conflict(&g->files[i])) { GROW_F[n] = i; GROW_S[n++] = 1; a++; }
    for (int i = 0; i < g->nfiles && n < GIT_ROWS; i++)
        if (g->files[i].y != ' ' || g->files[i].x == '?' || git_conflict(&g->files[i])) { GROW_F[n] = i; GROW_S[n++] = 0; }
    *fi = GROW_F;
    *st = GROW_S;
    *nst = a;
    return n;
}
int app_menu_enabled(int tag) {
    Doc *d = app_doc();
    int st = run_state();
    switch (tag) {
    case M_SAVE: case M_SAVE_AS: case M_CLOSE_TAB: case M_GOTO_LINE: case M_TOGGLE_BP:
    case M_USE_SELECTION_FIND: case M_SOFT_WRAP: case M_DOCS:
        return d != NULL;
    case M_FIND: return d && d->tool != 5;
    case M_DIFF_CLIP: return d && !d->tool;
    case M_COPY: return d != NULL || app_term_focused() || G.ov || xsel_active();
    case M_SELECT_ALL: return d != NULL || app_term_focused() || G.ov;
    case M_PASTE: return app_term_focused() || (d && !d->ro);
    case M_CUT: return G.ov || (d && !d->ro);
    case M_TOGGLE_COMMENT: case M_INDENT: case M_OUTDENT: case M_REPLACE_ALL:
        return d && !d->ro;
    case M_FORMAT: case M_LINE_UP: case M_LINE_DOWN: case M_DUP_LINE: case M_DEL_LINE: return d && !d->ro && !d->tool;
    case M_REOPEN: return NCLOSED > 0;
    case M_FIND_REFS: case M_CALLERS: case M_STACK: case M_COVERAGE: return d && !d->tool && !d->ro;
    case M_SPLIT: return d != NULL || G.npane > 1;
    case M_RENAME: return d && !d->ro && !G.rename_busy;
    case M_LANG: return d != NULL;
    case M_ASM: return asm_lang_ok(d);
    case M_QUICKFIX: return d && !d->tool && !d->ro;
    case M_SAVE_ALL: for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->path && doc_modified(G.docs[i])) return 1; return 0;
    case M_SPLIT_ORIENT: case M_FOCUS_OTHER: return G.npane > 1;
    case M_UNDO: return d && !d->ro && d->nundo > 0;
    case M_REDO: return d && !d->ro && d->nredo > 0;
    case M_FIND_NEXT: case M_FIND_PREV: return d && G.find[0];
    case M_GOTO_FILE: return G.proj != NULL;
    case M_PAUSE: return st != RS_IDLE;
    case M_STOP: return st != RS_IDLE;
    case M_STEP_OVER: case M_STEP_INTO: case M_STEP_OUT: return run_dbg() != DBG_NONE && st == RS_PAUSED;
    case M_NEXT_TAB: case M_PREV_TAB: return G.ndocs > 1;
    default: return 1;
    }
}
void ui_zoom_set(double z) {
    G.ui_zoom = PAP_CLAMP(z, 0.5, 2.0);
    ui_fonts_init(G.font_size);
    settings_save();
    plat_redraw();
}
static void set_font_size(double s) {
    G.font_size = PAP_CLAMP(s, 8, 32);
    ui_fonts_init(G.font_size);
}
void app_menu(int tag) {
    Doc *d = app_doc();
    switch (tag) {
    case M_OPEN: { char *p = plat_open_panel(); if (p) { app_open_path(p); free(p); } break; }
    case M_NEW: new_doc(); break;
    case M_CODEMAP: {
        char w[128] = "";
        if (d && !d->tool) word_under_cursor(d, w, sizeof(w));
        cmap_open(strchr(w, '\n') ? "" : w);
        break;
    }
    case M_SAVE: if (d && d->tool == 5) save_all(); else if (d) save_doc(d); break;
    case M_DIFF_CLIP: compare_clip(d); break;
    case M_SAVE_AS:
        if (d) {
            char *p = plat_save_panel(d->name);
            if (p) { char err[1024]; if (doc_save(d, p, err, sizeof(err))) msg("Save failed: %s", err); else msg("Saved %s", d->name); free(p); }
            update_title();
        }
        break;
    case M_CLOSE_TAB: if (G.cur >= 0) close_tab(G.cur); break;
    case M_REOPEN:
        while (NCLOSED > 0) {
            NCLOSED--;
            if (access(CLOSED[NCLOSED].path, R_OK)) continue;
            Doc *rd = open_doc(CLOSED[NCLOSED].path, 1);
            if (rd) { rd->cur = rd->anchor = PAP_MIN(CLOSED[NCLOSED].cur, rd->len); rd->want_col = -1; center_line(rd, doc_line_of(rd, rd->cur)); }
            break;
        }
        break;
    case M_FORMAT: format_code(d); break;
    case M_LINE_UP: case M_LINE_DOWN: line_move(d, tag == M_LINE_DOWN); break;
    case M_DUP_LINE: line_duplicate(d); break;
    case M_DEL_LINE: line_delete(d); break;
    case M_FIND_REFS: case M_CALLERS: refs_find(d, tag == M_CALLERS); break;
    case M_STACK: stack_usage(d); break;
    case M_COVERAGE: coverage_run(d); break;
    case M_UNDO:
        if (G.ov || (G.focus == FOCUS_CONSOLE && G.show_panel)) break;
        snip_end();
        if (d && doc_undo(d)) { if (d->wrap_cols) wrap_build(d, d->wrap_cols); d->want_col = -1; ensure_visible(d); lsp_doc_changed(d); }
        break;
    case M_REDO: if (d && doc_redo(d)) { if (d->wrap_cols) wrap_build(d, d->wrap_cols); d->want_col = -1; ensure_visible(d); lsp_doc_changed(d); } break;
    case M_SOFT_WRAP: if (d) { set_wrap(d, !d->wrap); msg("Soft wrap %s", d->wrap ? "on" : "off"); } break;
    case M_SPLIT: split_toggle(); break;
    case M_RENAME: if (d) rename_start(d); break;
    case M_LANG: if (d) ov_open(OV_LANG); break;
    case M_SAVE_ALL: save_all(); break;
    case M_SPLIT_ORIENT: G.split_stack = !G.split_stack; app_layout(); break;
    case M_FOCUS_OTHER: if (G.npane > 1) pane_focus(1 - G.fpane); break;
    case M_COMPLETE: comp_trigger(1); break;
    case M_GOTO_DEFINITION: if (d) goto_definition_at(d, d->cur); break;
    case M_DOCS: if (d) show_docs(d, d->cur); break;
    case M_NEXT_PROBLEM: goto_problem(G.prob_cursor + 1); break;
    case M_SHOW_PROBLEMS: G.show_panel = 1; G.panel_tab = PT_PROBLEMS; break;
    case M_TOOLS: tools_detect(); ov_open(OV_TOOLS); break;
    case M_FOLD: if (d) fold_toggle(d); break;
    case M_UNFOLD_ALL: if (d) d->nfold = 0; break;
    case M_GOTO_SYMBOL: if (d) ov_open(OV_SYMBOL); break;
    case M_FIND_IN_PROJECT: ov_open(OV_PSEARCH); if (G.find[0] && !G.ov_len) { snprintf(G.ov_text, sizeof(G.ov_text), "%s", G.find); G.ov_len = (int)strlen(G.ov_text); } break;
    case M_ADD_NEXT: if (d) mc_add_next(d); break;
    case M_SAN_NONE: case M_SAN_ASAN: case M_SAN_TSAN: {
        RunCfg *r = rc_cur();
        if (r) r->san = tag - M_SAN_NONE;
        else G.sanitize = tag - M_SAN_NONE;
        msg(tag == M_SAN_NONE ? "Sanitizers off" : tag == M_SAN_ASAN ? "Run/Debug build C/C++ with AddressSanitizer + UndefinedBehaviorSanitizer" : "Run/Debug build C/C++ with ThreadSanitizer");
        break;
    }
    case M_SELECT_ALL_OCC: if (d) mc_select_all(d); break;
    case M_NAV_BACK: if (d && d->tool == 6 && cmap_can_back()) cmap_cmd(44); else nav_go(-1); break;
    case M_NAV_FORWARD: nav_go(1); break;
    case M_REPLACE_ALL:
        if (!d) break;
        if (!G.find[0]) { msg("Find something first (⌘F), then Replace All"); break; }
        ov_open(OV_REPLACE);
        break;
    case M_CUT:
        if (G.ov) { plat_clipboard_set(G.ov_text, (size_t)G.ov_len); G.ov_len = 0; G.ov_text[0] = 0; G.ov_all = 0; ov_changed(); }
        else if (d) ed_copy(d, 1);
        break;
    case M_COPY:
        if (xsel_active()) xsel_copy();
        else if (app_term_focused()) {
            char *s = term_sel_text();
            size_t n = 0;
            if (!s && G.panel_tab == PT_CONSOLE) { s = con_copy_from(0, &n); msg("Run output copied"); }
            else if (s) n = strlen(s);
            if (s) plat_clipboard_set(s, n);
            else msg("Select text in the terminal to copy it");
            free(s);
        } else if (G.ov) plat_clipboard_set(G.ov_text, (size_t)G.ov_len);
        else if (d) ed_copy(d, 0);
        break;
    case M_PASTE:
        if (app_term_focused()) {
            size_t n;
            char *s = plat_clipboard_get(&n);
            Term *t = app_term_of(G.panel_tab);
            term_lock(t);
            int br = term_mode(t, TM_BRACKETED);
            term_unlock(t);
            if (s) {
                for (size_t i = 0; i < n; i++) if (s[i] == '\n') s[i] = '\r';
                if (br) term_send("\x1b[200~", 6);
                term_send(s, n);
                if (br) term_send("\x1b[201~", 6);
                free(s);
            }
        } else if (G.ov) {
            size_t n;
            char *s = plat_clipboard_get(&n);
            if (s) {
                for (size_t i = 0; i < n; i++) if (s[i] == '\r' || (s[i] == '\n' && G.ov != OV_GITCOMMIT)) s[i] = ' ';
                app_insert_text(s);
                free(s);
            }
        } else if (d) ed_paste(d);
        break;
    case M_SELECT_ALL:
        if (app_term_focused()) {
            Term *t = app_term_of(G.panel_tab);
            term_lock(t);
            G.tsel_tab = G.panel_tab;
            G.tsel_l0 = term_dropped(t);
            G.tsel_c0 = 0;
            G.tsel_l1 = term_dropped(t) + term_lines(t) - 1;
            G.tsel_c1 = term_cols(t);
            G.tsel_on = 1;
            term_unlock(t);
        } else app_command("selectAll:");
        break;
    case M_SIDE_RIGHT: G.side_right = !G.side_right; app_layout(); break;
    case M_PANEL_RIGHT: G.panel_right = !G.panel_right; G.show_panel = 1; app_layout(); break;
    case M_RUNCFG: ov_open(OV_RUNCFG); break;
    case M_BPLIST: ov_open(OV_BPLIST); break;
    case M_SETTINGS: ov_open(OV_SETTINGS); break;
    case M_CONVERT: ref_open(1, d); break;
    case M_MANUAL: manual_open(); break;
    case M_NEW_WINDOW: plat_new_window(); break;
    case M_FLAGS: ref_open(3, d); break;
    case M_REF_C: ref_open(2, d); break;
    case M_REF_RULES: ref_open(4, d); break;
    case M_ASM: asm_show(d); break;
    case M_QUICKFIX: quick_fix(); break;
    case M_ANALYZE: analyze(0); break;
    case M_PROFILE: prof_run(PJ_SAMPLE); break;
    case M_LEAKS: prof_run(PJ_LEAKS); break;
    case M_LEAKRUN: leak_run(); break;
    case M_VMMAP: prof_run(PJ_VMMAP); break;
    case M_ANALYZE_ALL: analyze(1); break;
    case M_GIT_SHOW: git_show(1); break;
    case M_GIT_COMMIT: git_show(0); ov_open(OV_GITCOMMIT); break;
    case M_GIT_PUSH: git_push_dialog(); break;
    case M_GIT_UPDATE: git_update(); break;
    case M_GIT_TAG: G.git_ref[0] = 0; git_ask(GQ_TAG, NULL); break;
    case M_GIT_REV: git_ask(GQ_REV, NULL); break;
    case M_GIT_REMOTE: git_ask(GQ_REMOTE, NULL); break;
    case M_GIT_UNSTASH: { git_show(0); app_layout(); double x = G.r_con.x + 12, y = G.r_con.y + 30; git_btn_xy(4, &x, &y); git_unstash_menu(x, y); break; }
    case M_GIT_BLAME: git_blame_toggle(d); app_layout(); break;
    case M_GIT_ROLLBACK: if (!git_rollback_lines(d, d ? (int64_t)doc_line_of(d, d->cur) : -1)) msg("This line has no change since the last commit"); else update_title(); break;
    case M_GIT_DIFF: case M_GIT_HISTORY: {
        char rel[PATH_MAX];
        if (!git_rel(d, rel, sizeof(rel))) { msg("Open a saved file inside a Git repository first"); break; }
        if (tag == M_GIT_DIFF) compare_head(rel);
        else { git_show(0); git_filter(NULL, rel); }
        break;
    }
    case M_GIT_PULL: git_do(GA_PULL, NULL, NULL); break;
    case M_GIT_FETCH: git_do(GA_FETCH, NULL, NULL); break;
    case M_GIT_BRANCH: G.git_at[0] = 0; ov_open(OV_GITBRANCH); break;
    case M_GIT_SWITCH: { git_show(0); app_layout(); double x = G.r_con.x + 12, y = G.r_con.y + 30; git_btn_xy(0, &x, &y); git_branch_menu(x, y); break; }
    case M_GIT_STASH: git_ask(GQ_STASH, NULL); break;
    case M_GIT_POP: git_do(GA_POP, NULL, NULL); break;
    case M_BPMUTE:
        G.bp_mute = !G.bp_mute;
        for (int i = 0; i < G.ndocs; i++) bp_sync_debugger(G.docs[i]);
        msg(G.bp_mute ? "Breakpoints muted — the debugger ignores them" : "Breakpoints active");
        break;
    case M_EVAL: ov_open(OV_EVAL); break;
    case M_TERMINAL:
        if (app_term_focused() && G.panel_tab == PT_TERM) G.focus = FOCUS_EDITOR;
        else panel_show(PT_TERM, 1);
        break;
    case M_FIND:
        if (G.mem_focus && G.show_panel && G.panel_tab == PT_MEMORY && G.mem) ov_open(OV_MEMFIND);
        else ov_open(OV_FIND);
        break;
    case M_FIND_NEXT: find_next(1); break;
    case M_FIND_PREV: find_next(-1); break;
    case M_USE_SELECTION_FIND:
        if (d && has_sel(d) && sel_b(d) - sel_a(d) < sizeof(G.find)) {
            doc_read(d, sel_a(d), sel_b(d) - sel_a(d), G.find);
            G.find[sel_b(d) - sel_a(d)] = 0;
        }
        break;
    case M_GOTO_LINE: if (d) ov_open(OV_LINE); break;
    case M_GOTO_FILE: ov_open(OV_FILE); break;
    case M_RUN: do_run(0); break;
    case M_DEBUG: do_run(1); break;
    case M_PAUSE: do_pause(); break;
    case M_STOP: stop_all(); break;
    case M_STEP_OVER: run_debug_step(0); break;
    case M_STEP_INTO: run_debug_step(1); break;
    case M_STEP_OUT: run_debug_step(2); break;
    case M_TOGGLE_BP: if (d) bp_toggle(d, (int64_t)doc_line_of(d, d->cur)); break;
    case M_EDIT_BP:
        if (d) { G.bp_edit_doc = d; G.bp_edit_line = (int64_t)doc_line_of(d, d->cur); ov_open(OV_BPCOND); }
        break;
    case M_ADD_WATCH: ov_open(OV_WATCH); break;
    case M_VIEW_MEMORY: ov_open(OV_MEMORY); break;
    case M_RUN_TO_CURSOR:
        if (d && dap_active() && run_state() == RS_PAUSED) {
            G.temp_bp_doc = d;
            G.temp_bp_line = (int64_t)doc_line_of(d, d->cur);
            bp_sync_debugger(d);
            dap_continue();
        } else {
            msg("Run to Cursor works while the debugger is paused (C/C++/Obj-C/Rust/Swift)");
        }
        break;
    case M_TOGGLE_SIDEBAR: G.show_side = !G.show_side; break;
    case M_TOGGLE_CONSOLE: G.show_panel = !G.show_panel; if (!G.show_panel) G.focus = FOCUS_EDITOR; break;
    case M_NEXT_TAB: if (G.ndocs > 1) switch_doc((G.cur + 1) % G.ndocs); break;
    case M_PREV_TAB: if (G.ndocs > 1) switch_doc((G.cur + G.ndocs - 1) % G.ndocs); break;
    case M_CLEAR_CONSOLE: con_clear(); break;
    case M_FONT_BIGGER: if (d && d->tool == 6) cmap_zoom(1.25, -1, -1); else set_font_size(G.font_size + 1); break;
    case M_FONT_SMALLER: if (d && d->tool == 6) cmap_zoom(0.8, -1, -1); else set_font_size(G.font_size - 1); break;
    case M_FONT_RESET: if (d && d->tool == 6) cmap_zoom(0, -1, -1); else set_font_size(12); break;
    case M_TOGGLE_COMMENT: if (d) toggle_comment(d); break;
    case M_INDENT: if (d) indent_lines(d, 1); break;
    case M_OUTDENT: if (d) indent_lines(d, -1); break;
    }
    update_title();
    plat_redraw();
}
void app_close(void) {
    if (run_state() != RS_IDLE) run_stop();
    dap_stop();
    dap_pump();
    shell_stop();
    lsp_stop();
    plat_watch(NULL);
}
int app_should_quit(void) {
    int n = 0;
    for (int i = 0; i < G.ndocs; i++) if (doc_modified(G.docs[i])) n++;
    if (n) {
        char m[256];
        snprintf(m, sizeof(m), "You have %d document%s with unsaved changes.", n, n > 1 ? "s" : "");
        int r = plat_alert(m, "Do you want to save them before quitting?", "Save All", "Cancel", "Discard Changes");
        if (r == 1) return 0;
        if (r == 0)
            for (int i = 0; i < G.ndocs; i++)
                if (doc_modified(G.docs[i]) && save_doc(G.docs[i]) != 0) return 0;
    }
    if (run_state() != RS_IDLE) run_stop();
    app_save_session();
    return 1;
}
static uint64_t pos_at(Doc *d, double x, double y) {
    double ly = y - G.r_text.y + d->sy;
    int64_t row = (int64_t)floor(ly / G.lh);
    if (row < 0) return 0;
    int64_t col = (int64_t)floor((x - G.r_text.x + d->sx) / G.cw + 0.5);
    if (col < 0) col = 0;
    return rowcol_off(d, row, col);
}
Hot *hot_at(double x, double y) {
    for (int i = G.nhot - 1; i >= 0; i--)
        if (in_rect(G.hot[i].r, x, y)) return &G.hot[i];
    return NULL;
}
static void thread_menu(void) {
    const DThread *t;
    int n = PAP_MIN(dap_threads(&t), 64);
    MItem m[64];
    char lab[64][160];
    int64_t ids[64];
    double x = G.r_con.x, y = G.r_con.y + 28;
    for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_THREAD) { x = G.hot[i].r.x; y = G.hot[i].r.y + G.hot[i].r.h + 2; }
    for (int i = 0; i < n; i++) {
        ids[i] = t[i].id;
        snprintf(lab[i], sizeof(lab[i]), "%s%s", t[i].id == dap_thread() ? "✓ " : "", t[i].name);
        m[i] = (MItem){ lab[i], i + 1, 1 };
    }
    int a = pop_menu(m, n, x, y);
    if (a > 0 && a <= n) dap_select_thread(ids[a - 1]);
}
void hot_activate(int id, int arg) {
    switch (id) {
    case HOT_QF_ROW: qf_apply(arg); break;
    case HOT_REF_ROW: {
        Doc *rd = app_doc();
        if (rd && rd->tool == 2) ref_man(ref_c(arg));
        else if (rd && rd->tool == 4) ref_rule_page(arg);
        else if (rd && rd->tool == 3) ref_flag_page(arg);
        break;
    }
    case HOT_REF_CLEAR: {
        Doc *rd = app_doc();
        if (rd && rd->tool) ref_query_set(rd, "");
        break;
    }
    case HOT_QF_PILL:
        for (int i = 0; i < G.nhot; i++)
            if (G.hot[i].id == HOT_QF_PILL && G.hot[i].arg == arg) { qf_open_at(app_doc(), arg, G.hot[i].r.x, G.hot[i].r.y + G.hot[i].r.h + 2); break; }
        break;
    case HOT_PANE_CLOSE:
        if (G.npane > 1 && arg >= 0 && arg < 2) {
            if (arg == G.fpane) pane_focus(1 - arg);
            split_toggle();
        }
        break;
    case HOT_RUN: do_run(0); break;
    case HOT_MAP: app_menu(M_CODEMAP); break;
    case HOT_CMAP: cmap_cmd(arg); break;
    case HOT_DEBUG: do_run(1); break;
    case HOT_PAUSE: do_pause(); break;
    case HOT_STOP: stop_all(); break;
    case HOT_TAB: switch_doc(arg); break;
    case HOT_LANG: if (app_doc()) ov_open(OV_LANG); break;
    case HOT_ENC: {
        double x = 0, y = 0;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_ENC) { x = G.hot[i].r.x; y = G.hot[i].r.y; }
        enc_menu(x, y);
        break;
    }
    case HOT_TAB_CLOSE: close_tab(arg); break;
    case HOT_SEG_CONSOLE: G.panel_tab = PT_CONSOLE; break;
    case HOT_PANEL_TAB: panel_show(arg, arg == PT_CONSOLE || arg == PT_LLDB || arg == PT_TERM); break;
    case HOT_FRAME: dap_select_frame(arg); break;
    case HOT_THREAD: thread_menu(); break;
    case HOT_VAR_TOGGLE: if (arg < G.ndbg_rows) dap_toggle((DVar *)G.dbg_rows[arg]); break;
    case HOT_COMP_ROW: comp_accept(arg); break;
    case HOT_PROBLEM: goto_problem(arg); break;
    case HOT_FOLD: { Doc *fd = app_doc(); if (fd && arg < fd->nfold) fold_remove(fd, arg); break; }
    case HOT_CLEAR:
        if (G.panel_tab == PT_LLDB) { Term *t = lldb_term(); term_lock(t); term_reset(t); term_unlock(t); lldb_prompt(); }
        else if (G.panel_tab == PT_TERM) { Term *t = shell_term(); term_lock(t); term_reset(t); term_unlock(t); shell_input("\x0c", 1); }
        else con_clear();
        G.tsel_on = 0;
        break;
    case HOT_RERUN: do_run(G.rerun_debug); break;
    case HOT_CFG: cfg_act(arg); break;
    case HOT_WATCH_ADD: ov_open(OV_WATCH); break;
    case HOT_WATCH_DEL: dap_watch_remove(arg); break;
    case HOT_MEM_ADDCOL: mem_col_menu(-1, G.hover_x, G.hover_y); break;
    case HOT_MEM_COLHDR: mem_col_menu(arg, G.hover_x, G.hover_y); break;
    case HOT_MEM_COLS: { uint64_t top = G.mem_addr + (uint64_t)(G.mem_sy / G.lh) * (uint64_t)G.mem_cols; G.mem_cols = arg; G.mem_sy = (double)((top - G.mem_addr) / (uint64_t)arg) * G.lh; break; }
    case HOT_MEM_FOLLOW: G.mem_follow = !G.mem_follow; break;
    case HOT_MEM_NAV: mx_nav(arg ? 1 : -1); break;
    case HOT_MEM_FIND: ov_open(OV_MEMFIND); break;
    case HOT_MEM_SNAP: {
        if (!MI.snap) { mx_snap(1); break; }
        MItem m[] = { { "Take a New Snapshot", 1, G.mem != NULL }, { "Stop Comparing", 2, 1 } };
        int a = pop_menu(m, 2, G.hover_x, G.hover_y);
        if (a) mx_snap(a == 1);
        break;
    }
    case HOT_MEM_HEAP: MI.heap = !MI.heap; G.mem_heap_sy = 0; if (MI.heap) mx_heap_load(); break;
    case HOT_MEM_MORE: mx_more_menu(G.hover_x, G.hover_y); break;
    case HOT_MEM_BLOCK: {
        if (arg < 0 || arg >= MI.nblk) break;
        char e[32];
        snprintf(e, sizeof(e), "0x%llx", (unsigned long long)MI.blk[arg].lo);
        MI.heap = 0;
        MI.open_len = (int)PAP_MIN(MI.blk[arg].hi - MI.blk[arg].lo, (uint64_t)4096);
        mem_open(e);
        break;
    }
    case HOT_MEM_ARRX: MI.arr_kind = 0; MI.arr_type[0] = 0; break;
    case HOT_HOVER_MEM: hov_open(); break;
    case HOT_TOOL_ROW: case HOT_TOOL_BIT: {
        Doc *td = app_doc();
        if (!td || !td->tool) break;
        char *txt = doc_text(td, 0, td->len);
        TkInput ti;
        tk_parse(txt, &ti);
        free(txt);
        if (id == HOT_TOOL_BIT) {
            if (ti.kind != TKK_NUMBER || arg < 0 || arg >= ti.nbits) break;
            uint64_t nv = (ti.u ^ (1ull << arg)) & (ti.nbits >= 64 ? ~0ull : (1ull << ti.nbits) - 1);
            char nt[40];
            snprintf(nt, sizeof(nt), "0x%0*llX", ti.nbits / 4, (unsigned long long)nv);
            app_tool_set(nt);
            break;
        }
        TkRow *rows = xcalloc(400, sizeof(TkRow));
        int n = tk_rows(&ti, rows, 400);
        if (arg >= 0 && arg < n) {
            plat_clipboard_set(rows[arg].value, strlen(rows[arg].value));
            msg("Copied %s: %s", rows[arg].label, rows[arg].value);
        }
        free(rows);
        break;
    }
    case HOT_TOOL_ASCII: { char nt[16]; snprintf(nt, sizeof(nt), "%d", arg); app_tool_set(nt); break; }
    case HOT_MEM_OWNER: { uint64_t oa, os; const char *on = app_mem_owner_info(arg, &oa, &os); if (on) { char e[80]; snprintf(e, sizeof(e), "&%s", on); mem_open(e); } break; }
    case HOT_MEM_GOPTR: { if (G.mem && G.mem_sel >= (int64_t)G.mem_addr && G.mem_sel + 8 <= (int64_t)G.mem_addr + G.mem_len) { uint64_t pv; memcpy(&pv, G.mem + (G.mem_sel - (int64_t)G.mem_addr), 8); char e[32]; snprintf(e, sizeof(e), "0x%llx", (unsigned long long)pv); mem_open(e); } break; }
    case HOT_WATCH_WP: { int nw; DWatch *ws = dap_watches(&nw); if (arg >= 0 && arg < nw && !dap_watch_wp(arg, !ws[arg].wp)) msg("Pause the program in the debugger to set a watchpoint"); break; }
    case HOT_WATCH_TOGGLE: { const WRow *wr; int nr = app_watch_rows(&wr); if (arg >= 0 && arg < nr) dap_toggle(wr[arg].v); break; }
    case HOT_WATCH_ROW: G.watch_sel = arg; break;
    case HOT_MEM_ADDR: ov_open(OV_MEMORY); break;
    case HOT_KEYREC: G.key_rec = arg; break;
    case HOT_KEYRESET: keys_reset(arg); settings_filter(); break;
    case HOT_SETBTN: if (arg >= 100 && arg < 100 + UI_NZOOM) ui_zoom_set(UI_ZOOMS[arg - 100]); else if (arg == 0) { keys_reset_all(); settings_filter(); msg("All shortcuts are back to their defaults"); } else G.ov = OV_NONE; break;
    case HOT_CFGSEL: cfg_menu(G.r_cfgsel.x, G.r_cfgsel.y + G.r_cfgsel.h + 2); break;
    case HOT_TOGGLE_SIDE: G.show_side = !G.show_side; break;
    case HOT_TOGGLE_PANEL: G.show_panel = !G.show_panel; if (!G.show_panel) G.focus = FOCUS_EDITOR; break;
    case HOT_PANEL_CLOSE: G.show_panel = 0; G.focus = FOCUS_EDITOR; break;
    case HOT_PERF_VIEW: G.perf_view = arg; break;
    case HOT_PROF_SECS: G.prof_secs = arg; break;
    case HOT_PROF_START: prof_run(arg); break;
    case HOT_LEAK_RUN: leak_run(); break;
    case HOT_PROF_TOG: prof_toggle(arg); break;
    case HOT_PROF_NODE: { const Prof *pr = prof_get(); if (arg >= 0 && arg < pr->ntree) { if (pr->tree[arg].file[0]) open_file_line(pr->tree[arg].file, pr->tree[arg].line); else prof_toggle(arg); } break; }
    case HOT_PROF_HOT: {
        const Prof *pr = prof_get();
        if (arg < 0 || arg >= pr->nhot) break;
        int best = -1;
        for (int i = 0; i < pr->ntree && best < 0; i++) if (pr->tree[i].file[0] && !strcmp(pr->tree[i].func, pr->hot[arg].func)) best = i;
        if (best >= 0) open_file_line(pr->tree[best].file, pr->tree[best].line);
        else msg("%s is in %s (no source)", pr->hot[arg].func, pr->hot[arg].module);
        break;
    }
    case HOT_LEAK_ROW: { const Prof *pr = prof_get(); if (arg >= 0 && arg < pr->nleaks) pr->leaks[arg].open = !pr->leaks[arg].open; break; }
    case HOT_LEAK_FRAME: { const Prof *pr = prof_get(); if (arg >= 0 && arg < pr->nlframes) open_file_line(pr->lframes[arg].file, pr->lframes[arg].line); break; }
    case HOT_PROB_SEV:
        if (arg >= 1 && arg <= 3) {
            int only = !G.prob_hide[arg];
            for (int k = 1; k <= 3; k++) only &= k == arg || G.prob_hide[k];
            for (int k = 1; k <= 3; k++) G.prob_hide[k] = !only && k != arg;
            G.prob_sy = 0;
        }
        break;
    case HOT_PROB_SEARCH: ov_open(OV_PFILTER); snprintf(G.ov_text, sizeof(G.ov_text), "%s", G.prob_filter); G.ov_len = (int)strlen(G.ov_text); break;
    case HOT_PROB_ANALYZE: analyze(arg); break;
    case HOT_PROB_CLEAR: G.prob_filter[0] = 0; G.prob_sy = 0; break;
    case HOT_PROB_RULES: rules_menu(G.hover_x, G.hover_y); break;
    case HOT_PROB_ROW: prob_click(arg); break;
    case HOT_PROB_TOGGLE: prob_toggle(arg); break;
    case HOT_PROB_FIXALL: fix_all(); break;
    case HOT_PROB_FIX: { const PRow *w; if (prob_row(arg, &w) && w->kind == 1) prob_fix(w->idx); break; }
    case HOT_STATUS: {
        Doc *sd = app_doc();
        if (arg == ST_POS && sd) ov_open(OV_LINE);
        else if (arg == ST_WRAP && sd) app_menu(M_SOFT_WRAP);
        else if (arg == ST_LSP) panel_show(PT_PROBLEMS, 0);
        break;
    }
    case HOT_GIT_TOGGLE: git_show(1); break;
    case HOT_GIT_BTN: git_button(arg); break;
    case HOT_GIT_CHECK: G.gitf_sel = arg; git_toggle_stage(arg); break;
    case HOT_GIT_FILE: G.gitf_sel = arg; if (G.press_clicks >= 2) git_diff_row(arg); break;
    case HOT_GIT_COMMIT: G.git_sel = arg; commit_open(arg); break;
    case HOT_GIT_CFILE: if (arg < 0) commit_close(); else commit_file(arg); break;
    case HOT_GIT_BRANCH: git_branch_pick(arg); break;
    case HOT_DIFF: diff_hot(arg); break;
    case HOT_STEP_OVER: run_debug_step(0); break;
    case HOT_STEP_INTO: run_debug_step(1); break;
    case HOT_STEP_OUT: run_debug_step(2); break;
    case HOT_OV_ROW:
        G.ov_sel = arg;
        ov_commit(0);
        break;
    }
}
static void side_click(double y, int clicks) {
    Project *p = G.proj;
    if (!p || !proj_ready(p)) return;
    double ly = y - (G.r_side.y + SIDE_HDR), ry = ly + G.side_sy;
    if (ly < 0) return;
    uint32_t row = (uint32_t)(ry / SIDE_ROW);
    if (row >= p->nrows) return;
    uint32_t idx = p->rows[row];
    G.side_sel = idx;
    if (p->e[idx].is_dir) {
        proj_toggle(p, idx);
    } else {
        (void)clicks;
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", p->root, proj_rel(p, idx));
        open_doc(path, 1);
    }
}
static void vscroll_to(Doc *d, double y) {
    double track = G.r_vbar.h - 6, ty, th;
    if (!d || !app_vbar(d, &ty, &th)) return;
    double f = (y - G.drag_off - (G.r_vbar.y + 3)) / PAP_MAX(1.0, track - th);
    d->sy = PAP_CLAMP(f, 0.0, 1.0) * app_max_sy(d);
}
static void copy_text(const char *s, const char *what) {
    if (!s) return;
    plat_clipboard_set(s, strlen(s));
    msg("%s copied", what);
}
static void base_name(const char *path, char *out, size_t cap) {
    const char *sl = strrchr(path, '/');
    snprintf(out, cap, "%s", sl ? sl + 1 : path);
}
void app_va_open(void *v, int direct) { if (v && dap_var_live(v)) va_open(v, direct); }
static void var_menu(double x, double y) {
    int k = (int)floor((y - G.r_vars.y + G.dbg_sy) / 20.0);
    if (k < 0 || k >= G.ndbg_rows || !G.dbg_row_depth[k]) return;
    DVar *v = G.dbg_rows[k];
    if (!dap_var_live(v)) return;
    const char *ex = v->eval && *v->eval ? v->eval : v->name;
    int paused = run_state() == RS_PAUSED;
    MItem m[] = { { "Set Value…", A_SET_VALUE, paused && ex }, { "Copy Value", A_COPY_VALUE, v->value != NULL }, { "Copy Name", A_COPY_NAME, ex != NULL },
                  { "-", 0, 0 }, { "Evaluate Expression…", A_EVAL_VAR, paused && ex }, { "Add to Watches", A_WATCH_VAR, ex != NULL },
                  { "-", 0, 0 }, { "View as Array…", A_ARRAY, 1 }, { "Show the Whole malloc Block", A_ARRAY_BLOCK, paused && v->type && strchr(v->type, '*') }, { "Show in Memory View", A_MEMORY, ex != NULL } };
    switch (pop_menu(m, (int)PAP_COUNTOF(m), x, y)) {
    case A_SET_VALUE:
        G.setval_var = v;
        ov_open(OV_SETVAL);
        snprintf(G.ov_text, sizeof(G.ov_text), "%s", v->value ? v->value : "");
        G.ov_len = (int)strlen(G.ov_text);
        break;
    case A_COPY_VALUE: copy_text(v->value, "Value"); break;
    case A_COPY_NAME: copy_text(ex, "Name"); break;
    case A_EVAL_VAR: ov_open(OV_EVAL); snprintf(G.ov_text, sizeof(G.ov_text), "%s", ex); G.ov_len = (int)strlen(G.ov_text); break;
    case A_WATCH_VAR: dap_watch_add(ex); G.panel_tab = PT_WATCH; break;
    case A_ARRAY: va_open(v, 0); break;
    case A_ARRAY_BLOCK: va_open(v, 1); break;
    case A_MEMORY: mem_open(ex); break;
    default: break;
    }
}
static void frame_menu(int fi, double x, double y) {
    const DFrame *fs;
    int nf = dap_frames(&fs);
    if (fi < 0 || fi >= nf) return;
    MItem m[] = { { "Jump to Source", A_JUMP_FRAME, fs[fi].path != NULL }, { "Copy Stack", A_COPY_STACK, 1 } };
    int a = pop_menu(m, 2, x, y);
    if (a == A_JUMP_FRAME) { dap_select_frame(fi); goto_path_line(fs[fi].path, fs[fi].line, PAP_MAX(0, fs[fi].col - 1)); }
    if (a == A_COPY_STACK) {
        Str t = { 0 };
        for (int i = 0; i < nf; i++) {
            char l[1400];
            snprintf(l, sizeof(l), "#%d %s%s%s:%d\n", i, fs[i].name ? fs[i].name : "?", fs[i].path ? " at " : "", fs[i].path ? fs[i].path : "", fs[i].line);
            str_cat(&t, l);
        }
        copy_text(t.s, "Stack");
        free(t.s);
    }
}
static void term_menu(double x, double y) {
    G.focus = FOCUS_CONSOLE;
    int tab = G.panel_tab, st = run_state();
    char rr[300];
    snprintf(rr, sizeof(rr), "Rerun ‘%s’", run_title()[0] ? run_title() : "program");
    int sel = G.tsel_on && G.tsel_tab == tab;
    MItem m[12];
    int n = 0;
    m[n++] = (MItem){ "Copy", M_COPY, sel || tab == PT_CONSOLE };
    m[n++] = (MItem){ "Paste", M_PASTE, 1 };
    m[n++] = (MItem){ "Select All", M_SELECT_ALL, 1 };
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "Clear All", A_CLEAR, 1 };
    if (tab == PT_CONSOLE) {
        m[n++] = (MItem){ "-", 0, 0 };
        m[n++] = (MItem){ rr, A_RERUN, G.run_cmd[0] != 0 };
        m[n++] = (MItem){ "Stop", A_STOP, st != RS_IDLE };
        m[n++] = (MItem){ "-", 0, 0 };
        m[n++] = (MItem){ "Edit Configurations…", M_RUNCFG, 1 };
    } else if (tab == PT_LLDB) {
        m[n++] = (MItem){ "-", 0, 0 };
        m[n++] = (MItem){ "Evaluate Expression…", M_EVAL, dap_active() };
    }
    int a = pop_menu(m, n, x, y);
    if (a == A_CLEAR) hot_activate(HOT_CLEAR, 0);
    else if (a == A_RERUN) do_run(G.rerun_debug);
    else if (a == A_STOP) app_menu(M_STOP);
    else if (a) app_menu(a);
}
static WRow *WROWS;
static int NWROWS, CAPWROWS;
int app_watch_rows(const WRow **out) {
    int n;
    DWatch *w = dap_watches(&n);
    NWROWS = 0;
    for (int i = 0; i < n; i++) {
        struct { DVar *v; int d; } st[512];
        int sp = 0;
        st[sp].v = &w[i].root;
        st[sp++].d = 0;
        while (sp) {
            sp--;
            DVar *v = st[sp].v;
            int d = st[sp].d;
            PAP_GROW(WROWS, CAPWROWS, NWROWS + 1);
            WROWS[NWROWS++] = (WRow){ v, i, d };
            if (!v->expanded) continue;
            for (int k = v->nkids - 1; k >= 0 && sp < 512; k--) { st[sp].v = &v->kids[k]; st[sp++].d = d + 1; }
        }
    }
    *out = WROWS;
    return NWROWS;
}
static int type_bytes(const char *t) {
    if (!t) return 8;
    if (strchr(t, '*')) return 8;
    if (strstr(t, "char") || strstr(t, "int8") || strstr(t, "bool")) return 1;
    if (strstr(t, "short") || strstr(t, "int16")) return 2;
    if (strstr(t, "long") || strstr(t, "int64") || strstr(t, "size_t") || strstr(t, "ptrdiff") || strstr(t, "intptr")) return 8;
    if (strstr(t, "int") || strstr(t, "unsigned")) return 4;
    return 8;
}
void app_watch_fmt(const char *v, const char *type, int fmt, char *out, size_t cap) {
    snprintf(out, cap, "%s", v ? v : "");
    if (!fmt || !v || !cap) return;
    const char *s = v;
    while (*s == ' ') s++;
    unsigned long long u = 0;
    int ok = 0;
    if (s[0] == '\'') {
        if (s[1] == '\\') {
            char c = s[2];
            u = c == 'n' ? 10 : c == 't' ? 9 : c == 'r' ? 13 : c == '0' ? 0 : c == 'x' ? strtoull(s + 3, NULL, 16) : (unsigned char)c;
        } else u = (unsigned char)s[1];
        ok = s[1] != 0;
    } else if (s[0] == '-' || isdigit((unsigned char)s[0])) {
        char *e;
        if (s[0] == '-') u = (unsigned long long)strtoll(s, &e, 0);
        else u = strtoull(s, &e, 0);
        ok = e != s && (*e == 0 || *e == ' ');
    }
    if (!ok) return;
    int nb = type_bytes(type);
    if (nb < 8) u &= (1ull << (nb * 8)) - 1;
    if (fmt == 1) snprintf(out, cap, "0x%0*llx", nb * 2, u);
    else if (fmt == 2) {
        size_t k = 0;
        if (cap > 3) { out[k++] = '0'; out[k++] = 'b'; }
        for (int b = nb * 8 - 1; b >= 0 && k + 2 < cap; b--) {
            out[k++] = (u >> b) & 1 ? '1' : '0';
            if (b && b % 4 == 0 && k + 2 < cap) out[k++] = '_';
        }
        out[k] = 0;
    } else if (fmt == 3) {
        long long sv = nb < 8 && (u >> (nb * 8 - 1)) & 1 ? (long long)(u | ~((1ull << (nb * 8)) - 1)) : (long long)u;
        snprintf(out, cap, "%lld", sv);
    } else if (fmt == 4) {
        if (u >= 32 && u < 127) snprintf(out, cap, "'%c' (%llu)", (char)u, u);
        else snprintf(out, cap, "'\\x%02llx' (%llu)", u & 0xff, u);
    }
}
typedef struct { char key[PATH_MAX]; char *data; } WStore;
static WStore WST[64];
static int NWST;
static char WKEY[PATH_MAX];
static int wst_find(const char *key, int make) {
    for (int i = 0; i < NWST; i++) if (!strcmp(WST[i].key, key)) return i;
    if (!make || NWST >= (int)PAP_COUNTOF(WST)) return -1;
    snprintf(WST[NWST].key, sizeof(WST[0].key), "%s", key);
    WST[NWST].data = NULL;
    return NWST++;
}
static void watch_store_current(void) {
    int k = wst_find(WKEY, 1);
    if (k < 0) return;
    int n;
    DWatch *w = dap_watches(&n);
    size_t len = 1;
    for (int i = 0; i < n; i++) len += strlen(w[i].expr) + 8;
    char *d = xmalloc(len);
    size_t o = 0;
    d[0] = 0;
    for (int i = 0; i < n; i++) o += (size_t)snprintf(d + o, len - o, "%d\t%s\n", w[i].fmt, w[i].expr);
    free(WST[k].data);
    WST[k].data = d;
}
static void watch_load_key(const char *key) {
    int n;
    dap_watches(&n);
    for (int i = n - 1; i >= 0; i--) dap_watch_remove(i);
    int k = wst_find(key, 0);
    if (k < 0 || !WST[k].data) return;
    char *buf = xstrdup(WST[k].data);
    for (char *line = buf; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *tab = strchr(line, '\t');
        if (tab && tab[1]) {
            dap_watch_add(tab + 1);
            DWatch *w = dap_watches(&n);
            if (n) w[n - 1].fmt = atoi(line);
        }
        line = nl ? nl + 1 : NULL;
    }
    free(buf);
}
static void watch_sync_project(void) {
    if (G.headless && !G.wsync) return;
    const char *key = G.proj ? G.proj->root : "";
    if (!strcmp(key, WKEY)) return;
    watch_store_current();
    snprintf(WKEY, sizeof(WKEY), "%s", key);
    watch_load_key(key);
}
static void watches_save(JBuf *b) {
    watch_store_current();
    jb_raw(b, ",\"watches\":{");
    int first = 1;
    for (int i = 0; i < NWST; i++) {
        if (!WST[i].data || !WST[i].data[0]) continue;
        if (!first) jb_raw(b, ",");
        first = 0;
        jb_str(b, WST[i].key);
        jb_raw(b, ":");
        jb_str(b, WST[i].data);
    }
    jb_raw(b, "}");
}
static void watches_load(const JVal *o) {
    for (size_t i = 0; o && o->t == J_OBJ && i < o->len; i++) {
        if (!o->items[i] || o->items[i]->t != J_STR) continue;
        int k = wst_find(o->keys[i], 1);
        if (k < 0) continue;
        free(WST[k].data);
        WST[k].data = xstrdup(o->items[i]->str);
    }
    WKEY[0] = 1;
    WKEY[1] = 0;
}
static void watch_row_menu(int r, double x, double y) {
    const WRow *rows;
    int nr = app_watch_rows(&rows);
    int nw;
    DWatch *ws = dap_watches(&nw);
    if (r < 0 || r >= nr) {
        MItem m[] = { { "Add Watch…", M_ADD_WATCH, 1 }, { "Remove All Watches", A_WATCH_DEL_ALL, nw > 0 } };
        int a = pop_menu(m, 2, x, y);
        if (a == M_ADD_WATCH) app_menu(a);
        if (a == A_WATCH_DEL_ALL) { for (int i = nw - 1; i >= 0; i--) dap_watch_remove(i); }
        return;
    }
    DVar *v = rows[r].v;
    int wi = rows[r].watch, root = rows[r].depth == 0, paused = dap_active() && run_state() == RS_PAUSED;
    DWatch *w = &ws[wi];
    static const char *const fl[5] = { "Natural", "Hexadecimal", "Binary", "Signed Decimal", "Character" };
    char lab[5][40], wpl[80];
    for (int i = 0; i < 5; i++) snprintf(lab[i], sizeof(lab[i]), "%s%s", w->fmt == i ? "✓ " : "", fl[i]);
    snprintf(wpl, sizeof(wpl), "%sStop When Changed (watchpoint)", w->wp ? "✓ " : "");
    const char *ex = v->eval && *v->eval ? v->eval : v->name;
    int ptr = v->type && (strchr(v->type, '*') || strchr(v->type, '['));
    MItem m[] = { { "Set Value…", 1, paused && ex }, { "Edit Expression…", 2, root }, { "-", 0, 0 },
                  { lab[0], 10, 1 }, { lab[1], 11, 1 }, { lab[2], 12, 1 }, { lab[3], 13, 1 }, { lab[4], 14, 1 }, { "-", 0, 0 },
                  { wpl, 3, root && paused }, { "View as Array…", 4, ptr && paused }, { "Show the Whole malloc Block", 9, v->type && strchr(v->type, '*') && paused }, { "Show in Memory View", 5, ex != NULL }, { "Add to Watches", 8, !root && ex },
                  { "-", 0, 0 }, { "Copy Value", 6, v->value != NULL }, { "Remove Watch", 7, 1 } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    if (a == 1) {
        G.setval_var = v;
        ov_open(OV_SETVAL);
        snprintf(G.ov_text, sizeof(G.ov_text), "%s", v->value ? v->value : "");
        G.ov_len = (int)strlen(G.ov_text);
    } else if (a == 2) {
        G.watch_edit = wi;
        ov_open(OV_WATCH);
        snprintf(G.ov_text, sizeof(G.ov_text), "%s", w->expr);
        G.ov_len = (int)strlen(G.ov_text);
    } else if (a >= 10 && a <= 14) w->fmt = a - 10;
    else if (a == 3) dap_watch_wp(wi, !w->wp);
    else if (a == 4 || a == 9) {
        va_open(v, a == 9);
    } else if (a == 5) mem_open(ex);
    else if (a == 8) dap_watch_add(ex);
    else if (a == 6) { plat_clipboard_set(v->value, strlen(v->value)); msg("Value copied"); }
    else if (a == 7) dap_watch_remove(wi);
}
static void watch_menu(double x, double y) {
    Hot *h = hot_at(x, y);
    watch_row_menu(h && (h->id == HOT_WATCH_ROW || h->id == HOT_WATCH_TOGGLE || h->id == HOT_WATCH_WP || h->id == HOT_WATCH_DEL) ? (h->id == HOT_WATCH_WP || h->id == HOT_WATCH_DEL ? -2 : h->arg) : -1, x, y);
}
static void panel_menu(double x, double y) {
    if (term_tab() >= 0) { term_menu(x, y); return; }
    if (G.panel_tab == PT_DEBUG) {
        Hot *h = hot_at(x, y);
        if (h && h->id == HOT_FRAME) frame_menu(h->arg, x, y);
        else if (in_rect(G.r_vars, x, y)) var_menu(x, y);
    } else if (G.panel_tab == PT_WATCH) watch_menu(x, y);
    else if (G.panel_tab == PT_PROBLEMS) prob_menu(x, y);
    else if (G.panel_tab == PT_MEMORY) mem_menu(x, y);
    else if (G.panel_tab == PT_GIT) git_panel_menu(x, y);
}
static int conv_alts(const char *lit, char alt[5][80]) {
    ConvVal v;
    if (!conv_parse(lit, &v) || v.is_float) return 0;
    int n = 0;
    char t[5][80];
    uint64_t m = v.bits >= 64 ? v.u : v.u & ((1ull << v.bits) - 1);
    snprintf(t[0], 80, "0x%llX", (unsigned long long)m);
    if (v.neg) snprintf(t[1], 80, "%lld", (long long)(int64_t)v.u);
    else snprintf(t[1], 80, "%llu", (unsigned long long)v.u);
    size_t k = 0;
    t[2][k++] = '0';
    t[2][k++] = 'b';
    int hi = v.bits - 1;
    while (hi > 0 && !((m >> hi) & 1)) hi--;
    for (int b2 = hi; b2 >= 0 && k + 1 < 80; b2--) t[2][k++] = (m >> b2) & 1 ? '1' : '0';
    t[2][k] = 0;
    snprintf(t[3], 80, "0%llo", (unsigned long long)m);
    t[4][0] = 0;
    if (!v.neg && v.u < 128) {
        char cc[64];
        conv_char((uint32_t)v.u, cc, sizeof(cc));
        if (cc[0] == '\'') { const char *q = strchr(cc + 2, '\''); snprintf(t[4], 80, "%.*s", q ? (int)(q - cc + 1) : 3, cc); }
    }
    for (int i = 0; i < 5; i++) if (t[i][0] && strcmp(t[i], lit)) snprintf(alt[n++], 80, "%s", t[i]);
    return n;
}
static void edit_menu(Doc *d, double x, double y) {
    uint64_t p = pos_at(d, x, y);
    if (!has_sel(d) || p < sel_a(d) || p > sel_b(d)) d->cur = d->anchor = p;
    if (asm_menu(d, x, y)) return;
    uint64_t la, lb;
    if (!d->ro && literal_at(d, p, &la, &lb)) {
        char lit[96], alt[5][80], lab[6][120];
        doc_read(d, la, lb - la, lit);
        lit[lb - la] = 0;
        int na = conv_alts(lit, alt);
        if (na) {
            MItem m[8];
            int n = 0;
            for (int i = 0; i < na; i++) { snprintf(lab[i], sizeof(lab[i]), "Convert to %s", alt[i]); m[n++] = (MItem){ lab[i], 1 + i, 1 }; }
            m[n++] = (MItem){ "-", 0, 0 };
            m[n++] = (MItem){ "Rosetta Toolkit…", M_CONVERT, 1 };
            m[n++] = (MItem){ "More…", 99, 1 };
            int a = pop_menu(m, n, x, y);
            if (a >= 1 && a <= na) {
                const char *tx = alt[a - 1];
                apply_edits(d, &la, &lb, &tx, 1);
                msg("%s → %s", lit, alt[a - 1]);
                return;
            }
            if (a == M_CONVERT) { d->cur = d->anchor = la; app_menu(M_CONVERT); return; }
            if (a != 99) return;
        }
    }
    char run[300], dbg[300], w[256];
    snprintf(run, sizeof(run), "Run ‘%s’", d->name);
    snprintf(dbg, sizeof(dbg), "Debug ‘%s’", d->name);
    word_under_cursor(d, w, sizeof(w));
    int paused = dap_active() && run_state() == RS_PAUSED, idle = run_state() == RS_IDLE;
    MItem m[] = { { run, A_RUN, idle }, { dbg, A_DEBUG, idle }, { "Run to Cursor", M_RUN_TO_CURSOR, paused }, { "-", 0, 0 },
                  { "Toggle Breakpoint", M_TOGGLE_BP, 1 }, { "Evaluate Expression…", M_EVAL, paused }, { "Add to Watches", A_WATCH_SEL, w[0] && !strchr(w, '\n') },
                  { "Show in Memory", 9001, paused && w[0] && !strchr(w, '\n') },
                  { "-", 0, 0 }, { "Documentation", M_DOCS, 1 }, { "Jump to Definition", M_GOTO_DEFINITION, 1 }, { "Rename Symbol…", M_RENAME, !d->ro },
                  { "Find in Project", M_FIND_IN_PROJECT, G.proj != NULL }, { "Show Assembly", M_ASM, asm_lang_ok(d) }, { "Show in Code Map", M_CODEMAP, 1 }, { "Quick Fix…", M_QUICKFIX, !d->ro }, { "-", 0, 0 }, { "Cut", M_CUT, has_sel(d) && !d->ro }, { "Copy", M_COPY, has_sel(d) },
                  { "Paste", M_PASTE, !d->ro }, { "Compare with Clipboard", M_DIFF_CLIP, 1 } };
    MItem all[48];
    char fl[24][160];
    int nf = fix_items(d, (int64_t)doc_line_of(d, d->cur), all, fl);
    memcpy(all + nf, m, sizeof(m));
    int a = pop_menu(all, nf + (int)PAP_COUNTOF(m), x, y);
    if (fix_pick(a)) return;
    if (a == A_RUN) do_run(0);
    else if (a == A_DEBUG) do_run(1);
    else if (a == A_WATCH_SEL) { dap_watch_add(w); panel_show(PT_WATCH, 0); }
    else if (a == 9001) mem_open(w);
    else if (a && app_menu_enabled(a)) app_menu(a);
}
static void gutter_menu(Doc *d, double x, double y) {
    uint64_t p = pos_at(d, G.r_text.x + 1, y);
    int64_t L = (int64_t)doc_line_of(d, p);
    d->cur = d->anchor = doc_line_start(d, (uint64_t)L);
    int has = bp_has(d, L), paused = dap_active() && run_state() == RS_PAUSED;
    int bi = bp_index(d, L), off = bi >= 0 && d->bpoff[bi];
    MItem m[] = { { has ? "Remove Breakpoint" : "Add Breakpoint", M_TOGGLE_BP, 1 }, { off ? "Enable Breakpoint" : "Disable Breakpoint", A_BP_EN, has },
                  { "Edit Breakpoint Condition…", M_EDIT_BP, 1 }, { "-", 0, 0 }, { "View Breakpoints…", M_BPLIST, 1 },
                  { G.bp_mute ? "Unmute Breakpoints" : "Mute Breakpoints", M_BPMUTE, 1 }, { "Remove All Breakpoints in File", A_BP_ALL, d->nbp > 0 },
                  { "-", 0, 0 }, { "Run to Cursor", M_RUN_TO_CURSOR, paused }, { "-", 0, 0 },
                  { "Rollback Lines", M_GIT_ROLLBACK, git_change_at(d, L) }, { "Show Diff", M_GIT_DIFF, git_change_at(d, L) },
                  { git_blame_w(d) > 0 ? "Close Annotations" : "Annotate with Git Blame", M_GIT_BLAME, d->path != NULL } };
    MItem all[44];
    char fl[24][160];
    int nf = fix_items(d, L, all, fl);
    memcpy(all + nf, m, sizeof(m));
    int a = pop_menu(all, nf + (int)PAP_COUNTOF(m), x, y);
    if (fix_pick(a)) return;
    if (a == A_BP_ALL) { for (int i = d->nbp - 1; i >= 0; i--) bp_toggle(d, d->bp[i]); msg("Breakpoints removed"); }
    else if (a == A_BP_EN) bp_enable(d, L, off);
    else if (a) app_menu(a);
}
static void tab_menu(int i, double x, double y) {
    if (i < 0 || i >= G.ndocs) return;
    Doc *d = G.docs[i];
    char run[300];
    snprintf(run, sizeof(run), "Run ‘%s’", d->name);
    MItem m[] = { { "Close", A_CLOSE, 1 }, { "Close Others", A_CLOSE_OTHERS, G.ndocs > 1 }, { "Close Tabs to the Right", A_CLOSE_RIGHT, i + 1 < G.ndocs },
                  { "Close All", A_CLOSE_ALL, 1 }, { "-", 0, 0 }, { "Copy Path", A_COPY_PATH, d->path != NULL }, { "Reveal in Finder", A_REVEAL, d->path != NULL },
                  { "-", 0, 0 }, { "Open in Split", A_SPLIT, 1 }, { run, A_RUN, d->path != NULL && run_state() == RS_IDLE } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    if (a == A_CLOSE) close_tab(i);
    else if (a == A_CLOSE_OTHERS || a == A_CLOSE_ALL || a == A_CLOSE_RIGHT) {
        for (int k = G.ndocs - 1; k >= 0; k--) {
            if (k < G.ndocs && G.docs[k] != d) { if (a != A_CLOSE_RIGHT || k > i) close_tab(k); }
        }
        if (a == A_CLOSE_ALL) for (int k = G.ndocs - 1; k >= 0; k--) if (G.docs[k] == d) close_tab(k);
    } else if (a == A_COPY_PATH) copy_text(d->path, "Path");
    else if (a == A_REVEAL) plat_reveal(d->path);
    else if (a == A_SPLIT) { switch_doc(i); if (G.npane < 2) split_toggle(); }
    else if (a == A_RUN) { switch_doc(i); do_run(0); }
}
static int file_builds(const char *nm) {
    const Lang *L = lang_get(lang_detect(nm, NULL, 0));
    return L->build && !lang_is_header(L, nm);
}
static char BUILT[PATH_MAX];
static int bin_free(const char *bin) {
    struct stat st;
    uint32_t m = 0;
    if (lstat(bin, &st)) return 1;
    FILE *f = S_ISREG(st.st_mode) ? fopen(bin, "rb") : NULL;
    if (!f) return 0;
    if (fread(&m, sizeof(m), 1, f) != 1) m = 0;
    fclose(f);
    return m == 0xfeedfacf || m == 0xbebafeca;
}
typedef struct { char *path; int cpp, main, dl; } BSrc;
typedef struct { Str all, one; int n, bad, clash; char cwd[PATH_MAX], bin[PATH_MAX]; } BPlan;
static const char *marker_cmd(const char *dir) {
    static const struct { const char *file, *cmd; } MK[] = { { "Makefile", "make" }, { "makefile", "make" }, { "CMakeLists.txt", CMAKE_BUILD }, { "go.mod", "go build ./..." } };
    char f[PATH_MAX * 2];
    for (size_t i = 0; i < PAP_COUNTOF(MK); i++) {
        snprintf(f, sizeof(f), "%s/%s", dir, MK[i].file);
        if (!access(f, R_OK)) return MK[i].cmd;
    }
    return NULL;
}
static int has_main(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    Str t = { 0 };
    char b[16384];
    size_t g = sizeof(b);
    for (int k = 0; k < 1024 && g == sizeof(b); k++) {
        g = fread(b, 1, sizeof(b), f);
        str_catn(&t, b, g);
    }
    fclose(f);
    int hit = 0;
    for (const char *p = t.s; !hit && (p = strstr(p, "main")) != NULL; p += 4) {
        const char *q = p + 4, *w = p;
        while (isspace((unsigned char)*q)) q++;
        while (w > t.s && isspace((unsigned char)w[-1])) w--;
        hit = *q == '(' && w < p && ((w - t.s >= 3 && !memcmp(w - 3, "int", 3)) || (w - t.s >= 4 && (!memcmp(w - 4, "void", 4) || !memcmp(w - 4, "auto", 4))));
    }
    free(t.s);
    return hit;
}
static void plan_put(BPlan *b, Str *cmd, const char *cwd) {
    str_cat(&b->all, "cd ");
    str_q(&b->all, cwd);
    str_cat(&b->all, " && printf '\\n▸ %s\\n' \"$PWD\" && ");
    str_cat(&b->all, cmd->s);
    str_cat(&b->all, " || bad=1; ");
    free(b->one.s);
    b->one = *cmd;
    snprintf(b->cwd, sizeof(b->cwd), "%s", cwd);
    b->n++;
}
static void plan_marker(BPlan *b, const char *dir, const char *tool) {
    if (!tool_ready(tool)) { b->bad = 1; return; }
    Str cmd = { 0 };
    str_cat(&cmd, tool);
    plan_put(b, &cmd, dir);
}
static void plan_prog(BPlan *b, const char *dir, const char *name, const BSrc *s, const int *ix, int k, int prog) {
    char nm[256], bin[PATH_MAX];
    Doc d = { 0 };
    for (int i = 0; i < k; i++) if (!i || s[ix[i]].cpp) d.lang = lang_detect(s[ix[i]].path, NULL, 0);
    const char *tool = lang_get(d.lang)->build;
    if (!tool || !tool_ready(tool)) { b->bad = 1; return; }
    snprintf(nm, sizeof(nm), "%s", name);
    d.name = nm;
    d.path = s[ix[0]].path;
    char *dot = strrchr(nm, '.');
    snprintf(bin, sizeof(bin), "%s/%.*s", dir, dot && dot != nm ? (int)(dot - nm) : (int)strlen(nm), nm);
    Str cmd = { 0 };
    if (prog && !bin_free(bin)) {
        char say[PATH_MAX + 128];
        snprintf(say, sizeof(say), "%s is already there and is not a program — rename it, or the build would overwrite it", bin);
        msg("%s", say);
        str_cat(&cmd, "echo ");
        str_q(&cmd, say);
        str_cat(&cmd, " && false");
        b->clash++;
        plan_put(b, &cmd, dir);
        return;
    }
    expand_in(&cmd, tool, &d, dir);
    add_sanitizer(&cmd, &d);
    for (int i = 1; i < k; i++) { str_cat(&cmd, " "); str_q(&cmd, s[ix[i]].path); }
    if (prog) expand_in(&cmd, " && echo Built {bin}", &d, dir);
    else {
        char say[400];
        snprintf(say, sizeof(say), "Checked %s: it compiles, but has no main() so there is no program", name);
        str_cat(&cmd, " -fsyntax-only -Wno-unused-command-line-argument && echo ");
        str_q(&cmd, say);
    }
    snprintf(b->bin, sizeof(b->bin), "%s", prog ? bin : dir);
    plan_put(b, &cmd, dir);
}
static int fts_name(const FTSENT **a, const FTSENT **b) { return strcmp((*a)->fts_name, (*b)->fts_name); }
static int build_skips(const char *n) {
    size_t l = strlen(n);
    return n[0] == '.' || !strcmp(n, "build") || !strcmp(n, "rosetta-build") || (l > 5 && !strcmp(n + l - 5, ".dSYM"));
}
static int build_scan(BPlan *b, const char *path, BSrc **out) {
    char *root = xstrdup(path), *argv[] = { root, NULL };
    FTS *t = fts_open(argv, FTS_PHYSICAL | FTS_NOCHDIR, fts_name);
    BSrc *v = NULL;
    int n = 0, cap = 0, seen = 0;
    for (FTSENT *e; t && n < 4000 && seen++ < 200000 && (e = fts_read(t)) != NULL;) {
        if (e->fts_info == FTS_D && e->fts_level > 0) {
            const char *mk = build_skips(e->fts_name) ? "" : marker_cmd(e->fts_path);
            if (!mk) continue;
            if (*mk) plan_marker(b, e->fts_path, mk);
            fts_set(t, e, FTS_SKIP);
        } else if (e->fts_info == FTS_F && e->fts_name[0] != '.') {
            const char *id = lang_get(lang_detect(e->fts_name, NULL, 0))->id;
            int cpp = !strcmp(id, "cpp");
            if ((!cpp && strcmp(id, "c")) || !file_builds(e->fts_name)) continue;
            PAP_GROW(v, cap, n + 1);
            v[n++] = (BSrc){ xstrdup(e->fts_path), cpp, has_main(e->fts_path), (int)(e->fts_pathlen - e->fts_namelen) - 1 };
        }
    }
    if (t) fts_close(t);
    free(root);
    *out = v;
    return n;
}
static void build_own(BPlan *b, const char *dir, const BSrc *v, const int *own, int k, int mains) {
    char nm[256];
    base_name(dir, nm, sizeof(nm));
    if (k && mains < 2) { plan_prog(b, dir, nm, v, own, k, mains); return; }
    int *one = xmalloc((size_t)(k + 1) * sizeof(int));
    for (int m = 0; m < k && !b->bad; m++) {
        if (!v[own[m]].main) continue;
        int c = 0;
        one[c++] = own[m];
        for (int j = 0; j < k; j++) if (!v[own[j]].main) one[c++] = own[j];
        base_name(v[own[m]].path, nm, sizeof(nm));
        plan_prog(b, dir, nm, v, one, c, 1);
    }
    free(one);
}
static void build_tree(BPlan *b, const char *path, const BSrc *v, int n) {
    int *ix = xmalloc((size_t)(n + 1) * sizeof(int)), *own = xmalloc((size_t)(n + 1) * sizeof(int));
    char (*todo)[PATH_MAX] = xcalloc((size_t)n + 1, PATH_MAX);
    int nt = 1;
    snprintf(todo[0], PATH_MAX, "%s", path);
    for (int q = 0; q < nt && !b->bad; q++) {
        size_t dl = strlen(todo[q]);
        int k = 0, mains = 0, no = 0, om = 0;
        for (int i = 0; i < n; i++) {
            if (strncmp(v[i].path, todo[q], dl) || v[i].path[dl] != '/') continue;
            ix[k++] = i;
            mains += v[i].main;
            if ((size_t)v[i].dl == dl) { own[no++] = i; om += v[i].main; }
        }
        if (!k) continue;
        if (mains < 2) { build_own(b, todo[q], v, ix, k, mains); continue; }
        build_own(b, todo[q], v, own, no, om);
        for (int i = 0; i < k; i++) {
            const BSrc *s = &v[ix[i]];
            if ((size_t)s->dl == dl) continue;
            char sub[PATH_MAX];
            snprintf(sub, sizeof(sub), "%.*s", (int)(dl + 1 + strcspn(s->path + dl + 1, "/")), s->path);
            int seen = 0;
            for (int t = q + 1; t < nt && !seen; t++) seen = !strcmp(todo[t], sub);
            if (!seen && nt <= n) snprintf(todo[nt++], PATH_MAX, "%s", sub);
        }
    }
    free(todo);
    free(own);
    free(ix);
}
static void side_build(const char *path, int dir) {
    BPlan b = { 0 };
    BSrc *v = NULL;
    int n = 0;
    char nm[256], up[PATH_MAX];
    save_all();
    base_name(path, nm, sizeof(nm));
    snprintf(b.bin, sizeof(b.bin), "%s", path);
    const char *mk = dir ? marker_cmd(path) : NULL;
    if (mk) plan_marker(&b, path, mk);
    else if (dir) n = build_scan(&b, path, &v);
    else {
        const char *id = lang_get(lang_detect(nm, NULL, 0))->id;
        v = xcalloc(1, sizeof(BSrc));
        v[n++] = (BSrc){ xstrdup(path), !strcmp(id, "cpp"), (strcmp(id, "c") && strcmp(id, "cpp")) || has_main(path), 0 };
    }
    snprintf(up, sizeof(up), "%s", path);
    char *sl = strrchr(up, '/');
    int only = 0;
    if (!dir && sl && sl != up) *sl = 0;
    if (dir) build_tree(&b, path, v, n);
    else plan_prog(&b, up, nm, v, &only, 1, v[0].main);
    for (int i = 0; i < n; i++) free(v[i].path);
    free(v);
    Str cmd = { 0 };
    if (!b.bad && b.n == 1) str_cat(&cmd, b.one.s);
    else if (!b.bad && b.n) {
        Str sh = { 0 };
        str_cat(&sh, "bad=0; ");
        str_cat(&sh, b.all.s);
        str_cat(&sh, "exit $bad");
        str_cat(&cmd, "/bin/sh -c ");
        str_q(&cmd, sh.s);
        free(sh.s);
        snprintf(b.cwd, sizeof(b.cwd), "%s", path);
        snprintf(b.bin, sizeof(b.bin), "%s", path);
    }
    free(b.one.s);
    free(b.all.s);
    if (b.bad || (b.n == 1 && b.clash)) { free(cmd.s); return; }
    if (!b.n) { msg("Nothing to build in %s — no Makefile, CMakeLists.txt, go.mod or C/C++ files", nm); return; }
    show_output();
    G.term_sy[0] = 0;
    if (b.n > 1) snprintf(nm, sizeof(nm), "all of %.200s (%d builds)", up, b.n);
    start_cmd(&cmd, b.cwd, DBG_NONE, nm, "Building");
    if (run_state() != RS_IDLE) snprintf(BUILT, sizeof(BUILT), "%s", b.bin);
}
static void side_act(int a, const char *path, int dir) {
    char nm[256];
    base_name(path, nm, sizeof(nm));
    if (a == A_OPEN && dir) {
        int64_t k = G.proj ? proj_find_rel(G.proj, path + PAP_MIN(strlen(path), strlen(G.proj->root) + 1)) : -1;
        if (k >= 0) proj_toggle(G.proj, (uint32_t)k);
    } else if (a == A_OPEN) open_doc(path, 1);
    else if (a == A_SPLIT) { if (G.npane < 2) split_toggle(); open_doc(path, 1); }
    else if (a == A_COPY_PATH) copy_text(path, "Path");
    else if (a == A_NEWFILE || a == A_NEWDIR || a == A_FRENAME) {
        snprintf(SIDE_PATH, sizeof(SIDE_PATH), "%s", path);
        ov_open(a == A_NEWFILE ? OV_NEWFILE : a == A_NEWDIR ? OV_NEWDIR : OV_FRENAME);
        if (a == A_FRENAME) { snprintf(G.ov_text, sizeof(G.ov_text), "%s", nm); G.ov_len = (int)strlen(G.ov_text); G.ov_all = 1; }
    } else if (a == A_TRASH) {
        char q[400];
        snprintf(q, sizeof(q), dir ? "Delete the folder “%s” and everything in it?" : "Delete “%s”?", nm);
        if (!plat_alert(q, "It is moved to the Trash, so you can still get it back.", "Delete", "Cancel", NULL)) side_trash(path);
    }
    else if (a == A_REVEAL) plat_reveal(path);
    else if (a == A_SHELL_HERE) {
        char d2[PATH_MAX];
        snprintf(d2, sizeof(d2), "%s", path);
        if (!dir) { char *sl = strrchr(d2, '/'); if (sl && sl != d2) *sl = 0; }
        panel_show(PT_TERM, 1);
        char cmd[PATH_MAX + 16];
        Str q = { 0 };
        str_q(&q, d2);
        snprintf(cmd, sizeof(cmd), "cd %s\r", q.s ? q.s : "");
        free(q.s);
        shell_input(cmd, strlen(cmd));
    } else if (a == A_RUN) { if (open_doc(path, 1)) do_run(0); }
    else if (a == A_BUILD) side_build(path, dir);
    else if (a == A_COMPARE) compare_files(app_doc(), path);
    else if (a) app_menu(a);
}
static void side_menu(double x, double y) {
    Project *p = G.proj;
    double ly = y - (G.r_side.y + SIDE_HDR), ry = ly + G.side_sy;
    char path[PATH_MAX], nm[256], run[300], bld[300];
    int idle = run_state() == RS_IDLE, ok = p && proj_ready(p);
    if (!ok || ly < 0 || (uint32_t)(ry / SIDE_ROW) >= p->nrows) {
        MItem hm[] = { { G.side_right ? "Move Sidebar to the Left" : "Move Sidebar to the Right", M_SIDE_RIGHT, 1 }, { "Hide Sidebar", M_TOGGLE_SIDEBAR, 1 },
                       { "-", 0, 0 }, { "Open Folder…", M_OPEN, 1 }, { "Build All", A_BUILD, ok && idle }, { "-", 0, 0 },
                       { "New File…", A_NEWFILE, ok }, { "New Folder…", A_NEWDIR, ok }, { "-", 0, 0 },
                       { "Copy Path", A_COPY_PATH, ok }, { "Reveal in Finder", A_REVEAL, ok }, { "Open in Terminal", A_SHELL_HERE, ok } };
        snprintf(path, sizeof(path), "%s", ok ? p->root : "");
        side_act(pop_menu(hm, (int)PAP_COUNTOF(hm), x, y), path, 1);
        return;
    }
    uint32_t idx = p->rows[(uint32_t)(ry / SIDE_ROW)];
    G.side_sel = idx;
    snprintf(path, sizeof(path), "%s/%s", p->root, proj_rel(p, idx));
    base_name(path, nm, sizeof(nm));
    snprintf(run, sizeof(run), "Run ‘%s’", nm);
    int dir = p->e[idx].is_dir;
    Doc *cd = app_doc();
    char cmpl[300];
    int cmp = !dir && cd && !cd->tool && (!cd->path || strcmp(cd->path, path));
    snprintf(cmpl, sizeof(cmpl), "Compare with ‘%s’", cmp ? cd->name : "the open file");
    snprintf(bld, sizeof(bld), dir ? "Build All in ‘%s’" : "Build ‘%s’", nm);
    MItem m[] = { { dir ? "Expand / Collapse" : "Open", A_OPEN, 1 }, { "Open in Split", A_SPLIT, !dir }, { "-", 0, 0 },
                  { "Copy Path", A_COPY_PATH, 1 }, { "Reveal in Finder", A_REVEAL, 1 }, { "Open in Terminal", A_SHELL_HERE, 1 }, { "-", 0, 0 },
                  { run, A_RUN, !dir && idle }, { bld, A_BUILD, (dir || file_builds(nm)) && idle }, { "-", 0, 0 }, { "New File…", A_NEWFILE, 1 }, { "New Folder…", A_NEWDIR, 1 },
                  { "Rename…", A_FRENAME, 1 }, { dir ? "Delete Folder…" : "Delete…", A_TRASH, 1 }, { "-", 0, 0 }, { cmpl, A_COMPARE, cmp },
                  { G.side_right ? "Move Sidebar to the Left" : "Move Sidebar to the Right", M_SIDE_RIGHT, 1 } };
    side_act(pop_menu(m, (int)PAP_COUNTOF(m), x, y), path, dir);
}
static void order_reset(int *o, int n) { for (int i = 0; i < n; i++) o[i] = i; }
static int order_pos(const int *o, int n, int id) {
    for (int i = 0; i < n; i++) if (o[i] == id) return i;
    return -1;
}
static void order_move(int *o, int n, int id, int to);
static void tool_place(int *o, int map, int tools) {
    if (map) order_move(o, TI_COUNT, TI_MAP, order_pos(o, TI_COUNT, TI_RUN) + 1);
    if (tools) order_move(o, TI_COUNT, TI_MAPTOOLS, order_pos(o, TI_COUNT, TI_CFG));
}
static void order_move(int *o, int n, int id, int to) {
    int from = order_pos(o, n, id);
    if (from < 0 || to < 0 || to >= n || from == to) return;
    if (from < to) for (int i = from; i < to; i++) o[i] = o[i + 1];
    else for (int i = from; i > to; i--) o[i] = o[i - 1];
    o[to] = id;
}
static void order_load(int *o, int n, const JVal *a) {
    int k = 0;
    for (size_t i = 0; i < jlen(a) && k < n; i++) {
        JVal *v = jat(a, i);
        int id = v && v->t == J_NUM ? (int)v->num : -1;
        if (id >= 0 && id < n && order_pos(o, k, id) < 0) o[k++] = id;
    }
    for (int id = 0; id < n && k < n; id++) if (order_pos(o, k, id) < 0) o[k++] = id;
}
static void order_save(JBuf *b, const char *key, const int *o, int n) {
    jb_raw(b, ",\"");
    jb_raw(b, key);
    jb_raw(b, "\":[");
    for (int i = 0; i < n; i++) { if (i) jb_raw(b, ","); jb_int(b, o[i]); }
    jb_raw(b, "]");
}
static int tool_item_of(int hot) {
    switch (hot) {
    case HOT_STEP_OVER: case HOT_STEP_INTO: case HOT_STEP_OUT: return TI_STEPS;
    case HOT_CFGSEL: return TI_CFG;
    case HOT_RUN: return TI_RUN;
    case HOT_DEBUG: return TI_DEBUG;
    case HOT_PAUSE: return TI_PAUSE;
    case HOT_STOP: return TI_STOP;
    case HOT_MAP: return TI_MAP;
    case HOT_CMAP: return TI_MAPTOOLS;
    case HOT_TOGGLE_SIDE: return TI_SIDE;
    default: return -1;
    }
}
static int *strip(int k, int *n) {
    switch (k) {
    case RS_TABS: *n = PT_COUNT; return G.tab_order;
    case RS_TOOL: *n = TI_COUNT; return G.tool_order;
    case RS_PHDR: *n = 2; return G.phdr_order;
    case RS_STATUS: *n = ST_COUNT; return G.status_order;
    case RS_GIT: *n = 5; return G.git_order;
    case RS_CARDS: *n = 6; return G.card_order;
    default: *n = 0; return NULL;
    }
}
int app_reorder_item(const Hot *h, int *kind) {
    *kind = RS_NONE;
    switch (h->id) {
    case HOT_PANEL_TAB: *kind = RS_TABS; return h->arg;
    case HOT_CLEAR: *kind = RS_PHDR; return 0;
    case HOT_PANEL_CLOSE: *kind = RS_PHDR; return 1;
    case HOT_STATUS: *kind = RS_STATUS; return h->arg;
    case HOT_LANG: *kind = RS_STATUS; return ST_LANG;
    case HOT_ENC: *kind = RS_STATUS; return ST_ENC;
    case HOT_GIT_TOGGLE: *kind = RS_STATUS; return ST_GIT;
    case HOT_TOGGLE_PANEL: *kind = RS_STATUS; return ST_PANEL;
    case HOT_TAB: *kind = RS_FILES; return h->arg;
    case HOT_PERF_CARD: *kind = RS_CARDS; return h->arg;
    case HOT_GIT_BTN: if (h->arg >= 0 && h->arg < 5) { *kind = RS_GIT; return h->arg; } return -1;
    default: break;
    }
    int t = tool_item_of(h->id);
    if (t >= 0 && in_rect(G.r_tool, h->r.x + 1, h->r.y + 1)) { *kind = RS_TOOL; return t; }
    return -1;
}
static void reorder_move(double x) {
    Hot *h = hot_at(x, G.rd_y);
    int k = 0, it = h ? app_reorder_item(h, &k) : -1;
    if (it < 0 || k != G.rd_kind || it == G.rd_item) return;
    double cx = h->r.x + h->r.w / 2;
    if (k == RS_FILES) {
        int pd = G.rd_item, pt = it;
        if (pd < 0 || pd >= G.ndocs || pt < 0 || pt >= G.ndocs || !((pt > pd && x > cx) || (pt < pd && x < cx))) return;
        Doc *cur = G.cur >= 0 && G.cur < G.ndocs ? G.docs[G.cur] : NULL, *mv = G.docs[pd];
        if (pd < pt) memmove(G.docs + pd, G.docs + pd + 1, (size_t)(pt - pd) * sizeof(Doc *));
        else memmove(G.docs + pt + 1, G.docs + pt, (size_t)(pd - pt) * sizeof(Doc *));
        G.docs[pt] = mv;
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == cur) G.cur = i;
        G.rd_item = pt;
        return;
    }
    int n = 0, *o = strip(k, &n);
    if (!o) return;
    int pt = order_pos(o, n, it), pd = order_pos(o, n, G.rd_item);
    if ((pt > pd && x > cx) || (pt < pd && x < cx)) order_move(o, n, G.rd_item, pt);
}
static void order_menu(int kind, double x, double y) {
    int n = 0, *o = strip(kind, &n);
    if (!o) return;
    static const char *const tn[PT_COUNT] = { "Output", "Debugger", "Debugger Console", "Terminal", "Watches", "Memory", "Problems", "CPU & Memory", "Git" };
    MItem m[PT_COUNT + 3];
    char lab[PT_COUNT][64];
    int k = 0;
    m[k++] = (MItem){ "Reset Order", 1, 1 };
    if (kind == RS_TABS) {
        m[k++] = (MItem){ "-", 0, 0 };
        for (int i = 0; i < PT_COUNT; i++) {
            int t = o[i];
            snprintf(lab[i], sizeof(lab[i]), "%s%s", G.tab_hide >> t & 1 ? "" : "✓ ", tn[t]);
            m[k++] = (MItem){ lab[i], 100 + t, 1 };
        }
    }
    int a = pop_menu(m, k, x, y);
    if (a == 1) { order_reset(o, n); if (o == G.tool_order) tool_place(o, 1, 1); }
    else if (a >= 100 && a < 100 + PT_COUNT) {
        int t = a - 100, nh = G.tab_hide ^ (1 << t), vis = 0;
        for (int i = 0; i < PT_COUNT; i++) vis += !(nh >> i & 1);
        if (!vis) { msg("At least one tab stays visible"); return; }
        G.tab_hide = nh;
        if (nh >> G.panel_tab & 1) for (int i = 0; i < PT_COUNT; i++) if (!(nh >> G.tab_order[i] & 1)) { G.panel_tab = G.tab_order[i]; break; }
        msg("%s tab %s · right-click the tabs to bring it back", tn[t], nh >> t & 1 ? "hidden" : "shown");
    } else return;
    app_save_session();
}
static struct { int cand, live; double px, py; } XM;
static int xsel_mouse(int type, double x, double y) {
    if (type == 0) {
        if (xsel_active()) { xsel_clear(); plat_redraw(); }
        XM.cand = xsel_hit(x, y);
        XM.live = 0;
        XM.px = x;
        XM.py = y;
        return 0;
    }
    if (type == 1 && XM.live) { xsel_move(x, y); plat_redraw(); return 1; }
    if (type == 1 && XM.cand && (G.drag == DRAG_NONE || G.drag == DRAG_HOT) && !G.rd_kind && G.pressed != HOT_MEM_COLHDR && hypot(x - XM.px, y - XM.py) > 4) {
        XM.live = 1;
        G.pressed = 0;
        G.drag = DRAG_NONE;
        xsel_begin(XM.px, XM.py);
        xsel_move(x, y);
        plat_redraw();
        return 1;
    }
    if (type == 2 && XM.live) { XM.live = XM.cand = 0; return 1; }
    if (type == 2) XM.cand = 0;
    return 0;
}
void app_mouse(int type, double x, double y, int clicks, int mods) {
    x /= UZ;
    y /= UZ;
    if (type != 3 && xsel_mouse(type, x, y)) return;
    app_layout();
    G.tip_on = 0;
    if (type != 2 && G.hover_sticky) { G.hover_sticky = 0; G.hover_visible = 0; }
    G.marked[0] = 0;
    Doc *d = app_doc();
    if (type == 3 && xsel_contains(x, y)) {
        MItem cm[] = { { "Copy", M_COPY, 1 } };
        if (pop_menu(cm, 1, x, y) == M_COPY) xsel_copy();
        return;
    }
    if (type == 3) {
        if (G.ov) return;
        if (G.npane > 1 && in_rect(G.pane[1 - G.fpane].r, x, y)) { pane_focus(1 - G.fpane); d = app_doc(); }
        Hot *h = hot_at(x, y);
        int rk = 0, ri = h ? app_reorder_item(h, &rk) : -1;
        if (ri >= 0 && rk != RS_FILES) order_menu(rk, x, y);
        else if (h && h->id == HOT_SECT) { if (dock_menu(h->arg, x, y)) app_save_session(); }
        else if (in_rect(G.r_tool, x, y) && x > G.w - G.tool_w) order_menu(RS_TOOL, x, y);
        else if (in_rect(G.r_status, x, y)) order_menu(RS_STATUS, x, y);
        else if (G.show_panel && in_rect(G.r_con, x, y)) panel_menu(x, y);
        else if (h && (h->id == HOT_TAB || h->id == HOT_TAB_CLOSE)) tab_menu(h->arg, x, y);
        else if (h && (h->id == HOT_COLHDR || h->id == HOT_COLW)) col_reset_menu(h->arg / 8, x, y);
        else if (G.show_side && in_rect(G.r_side, x, y)) side_menu(x, y);
        else if (d && (in_rect(G.r_gutter, x, y) || in_rect(G.r_blame, x, y))) gutter_menu(d, x, y);
        else if (d && d->tool != 6 && in_rect(G.r_text, x, y)) edit_menu(d, x, y);
        plat_redraw();
        return;
    }
    if (type == 0 && G.qf_open && !in_rect(G.r_qf, x, y)) qf_close();
    if (type == 0 && G.qf_open) {
        Hot *qh = hot_at(x, y);
        if (!qh || qh->id != HOT_QF_ROW) return;
    }
    if (type == 0) {
        if (G.ov == OV_GITCOMMIT) G.ov = OV_NONE;
        if (!G.ov && G.hover_visible && MI.hov.ok && in_rect(G.hover_r, x, y)) { hov_open(); plat_redraw(); return; }
        if (G.ov && in_rect(G.r_ov, x, y) && sbar_down(x, y)) { plat_redraw(); return; }
        if (!G.ov && !(G.show_side && fabs(x - side_edge()) <= 4) && !panel_edge_hit(x, y) && sbar_down(x, y)) { if (G.qf_open) qf_close(); plat_redraw(); return; }
        if (G.ov) {
            Hot *h = hot_at(x, y);
            int through = 0;
            if (h && (h->id == HOT_OV_ROW || h->id == HOT_CFG || h->id == HOT_KEYREC || h->id == HOT_KEYRESET || h->id == HOT_SETBTN)) hot_activate(h->id, h->arg);
            else if (G.ov == OV_RUNCFG || G.ov == OV_SETTINGS) { if (G.ov == OV_SETTINGS) G.key_rec = -1; }
            else if (in_rect(G.r_ov, x, y) && clicks >= 2) { G.ov_dx = G.ov_dy = 0; app_save_session(); }
            else if (in_rect(G.r_ov, x, y)) { G.drag = DRAG_OVMOVE; G.ovm_x0 = x - G.ov_dx; G.ovm_y0 = y - G.ov_dy; }
            else { through = G.ov == OV_FIND && d && d->tool; G.ov = OV_NONE; }
            if (!through) { plat_redraw(); return; }
        }
        Hot *ph = G.npane > 1 ? hot_at(x, y) : NULL;
        if (ph && ph->id == HOT_PANE_CLOSE) {
            G.pressed = HOT_PANE_CLOSE;
            G.pressed_arg = ph->arg;
            G.pressed_inside = 1;
            G.rd_kind = 0;
            G.drag = DRAG_HOT;
            plat_redraw();
            return;
        }
        if (G.npane > 1 && in_rect(G.r_editors, x, y)) {
            double dv = G.split_stack ? G.pane[1].hdr.y - 0.5 : G.pane[1].hdr.x - 0.5;
            if (fabs((G.split_stack ? y : x) - dv) <= 3) { G.drag = DRAG_EDIT_SPLIT; return; }
            int o = 1 - G.fpane;
            if (in_rect(G.pane[o].r, x, y) || in_rect(G.pane[o].hdr, x, y)) { pane_focus(o); d = app_doc(); }
            if (in_rect(G.pane[G.fpane].hdr, x, y)) { plat_redraw(); return; }
        }
        Hot *dh = hot_at(x, y);
        if (d && d->tool == 6 && in_rect(G.r_edit, x, y) && !(dh && (dh->id == HOT_SECT || dh->id == HOT_DOCKV || dh->id == HOT_DOCKH))) {
            G.focus = FOCUS_EDITOR;
            cmap_mouse(0, x, y, clicks);
            if (app_doc() == d) G.drag = DRAG_CMAP;
            plat_redraw();
            return;
        }
        Hot *h = hot_at(x, y);
        if (h && (h->id == HOT_SECT || h->id == HOT_DOCKV || h->id == HOT_DOCKH)) {
            dock_press(h->id, h->arg, x, y);
            G.drag = DRAG_DOCK;
            plat_redraw();
            return;
        }
        if (h && h->id == HOT_COLW) {
            int tb = h->arg / 8, k = h->arg % 8;
            if (clicks >= 2) { G.colw[tb][k] = G.colfit[tb][k] > 0 ? PAP_MAX(G.colfit[tb][k], 40.0) : 0; app_save_session(); }
            else { G.drag = DRAG_COLW; G.colw_tb = tb; G.colw_k = k; G.colw_x0 = x; G.colw_w0 = G.colcur[tb][k]; }
            plat_redraw();
            return;
        }
        if (h && h->id == HOT_COLHDR) {
            int tb = h->arg / 8, cs = 0;
            for (int s = 0; s < G.coln[tb]; s++) if (G.colshow[tb][s] == h->arg % 8) cs = s;
            G.drag = DRAG_COLMOVE;
            G.colm_tb = tb;
            G.colm_i = h->arg % 8;
            G.colm_x0 = G.colm_x = x;
            G.colm_off = G.colb[tb][cs] - (h->r.x + 4);
            G.colm_to = -1;
            plat_redraw();
            return;
        }
        if (h) {
            int rk = 0, ri = app_reorder_item(h, &rk);
            if (rk == RS_STATUS && ri == ST_SPACER) ri = -1;
            G.rd_kind = ri >= 0 ? rk : 0;
            G.rd_item = ri;
            G.rd_x0 = x;
            G.rd_y = h->r.y + h->r.h / 2;
            if (ri >= 0) G.drag = DRAG_HOT;
            if (h->enabled) {
                G.pressed = h->id;
                G.pressed_arg = h->arg;
                G.pressed_inside = 1;
                G.press_clicks = clicks;
                G.drag = DRAG_HOT;
            }
            plat_redraw();
            return;
        }
        if (G.show_side && fabs(x - side_edge()) <= 4 && y > G.r_side.y && y < G.r_side.y + G.r_side.h) {
            G.drag = DRAG_SIDE_SPLIT;
            return;
        }
        if (gutter_edge_hit(x, y)) {
            if (clicks >= 2) { G.gutter_set = 0; msg("Line-number column back to its automatic width"); }
            else G.drag = DRAG_GUTTER;
            plat_redraw();
            return;
        }
        if (panel_edge_hit(x, y)) {
            G.drag = DRAG_PANEL_SPLIT;
            return;
        }
        if (G.show_side && in_rect(G.r_side, x, y)) { side_click(y, clicks); plat_redraw(); return; }
        G.mem_focus = in_rect(G.r_con, x, y) && G.show_panel && G.panel_tab == PT_MEMORY;
        if (G.mem_focus) {
            int64_t a = mem_hit(x, y);
            uint64_t pv;
            if (a >= 0 && (mods & MOD_CMD) && mx_ptr_at((uint64_t)a, &pv)) {
                char e[32];
                snprintf(e, sizeof(e), "0x%llx", (unsigned long long)pv);
                mem_open(e);
            } else if (a >= 0) {
                mem_col_use(G.mem_hitcol);
                if (mods & MOD_SHIFT) G.mem_sel = a;
                else G.mem_sel = G.mem_sel0 = a;
                if (clicks >= 2) ov_open(OV_MEMSET);
                else G.drag = DRAG_MEM;
            }
            plat_redraw();
            return;
        }
        if (in_rect(G.r_con, x, y) && G.show_panel) {
            if (term_tab() >= 0) {
                G.focus = FOCUS_CONSOLE;
                term_mouse_sel(x, y, clicks, 0);
                G.drag = DRAG_TERM_SEL;
            }
            plat_redraw();
            return;
        }
        if (!d) return;
        G.focus = FOCUS_EDITOR;
        if (d->tool && in_rect(G.r_edit, x, y)) { plat_redraw(); return; }
        if (in_rect(G.r_vbar, x, y)) {
            double ty, th;
            if (app_vbar(d, &ty, &th)) {
                if (y >= ty && y <= ty + th) G.drag_off = y - ty;
                else G.drag_off = th / 2;
                G.drag = DRAG_VSCROLL;
                vscroll_to(d, y);
                plat_redraw();
            }
            return;
        }
        if (in_rect(G.r_gutter, x, y) || in_rect(G.r_blame, x, y)) {
            int64_t L = (int64_t)floor((y - G.r_text.y + d->sy) / G.lh);
            if (L >= 0) L = app_row_to_line(d, L);
            if (L >= 0 && in_rect(G.r_blame, x, y)) git_blame_click(d, L);
            else if (L >= 0 && (uint64_t)L <= d->lf) {
                if (mods & MOD_ALT) { G.bp_edit_doc = d; G.bp_edit_line = L; ov_open(OV_BPCOND); }
                else bp_toggle(d, L);
            }
            plat_redraw();
            return;
        }
        if (in_rect(G.r_edit, x, y) && (mods & MOD_CMD) && clicks == 1) {
            uint64_t p = pos_at(d, x, y);
            d->cur = d->anchor = p;
            goto_definition_at(d, p);
            plat_redraw();
            return;
        }
        if (in_rect(G.r_edit, x, y) && (mods & MOD_ALT) && clicks == 1) {
            uint64_t p = pos_at(d, x, y);
            if (mods & MOD_SHIFT) {
                mc_add(d, d->cur, d->anchor);
                d->cur = d->anchor = p;
            } else {
                mc_clear(d);
                G.col_l0 = (int64_t)doc_line_of(d, p);
                G.col_c0 = col_of_off(d, p);
                d->cur = d->anchor = p;
                G.drag = DRAG_COLUMN;
            }
            plat_redraw();
            return;
        }
        if (in_rect(G.r_edit, x, y)) {
            if (G.comp_open) comp_close();
            if (d->nx) mc_clear(d);
            uint64_t p = pos_at(d, x, y);
            d->coalesce = CO_NONE;
            d->want_col = -1;
            G.drag_clicks = clicks;
            if (clicks == 2) {
                word_at(d, p, &G.drag_a, &G.drag_b);
                d->anchor = G.drag_a;
                d->cur = G.drag_b;
            } else if (clicks >= 3) {
                uint64_t L = doc_line_of(d, p);
                G.drag_a = doc_line_start(d, L);
                G.drag_b = L < d->lf ? doc_line_start(d, L + 1) : d->len;
                d->anchor = G.drag_a;
                d->cur = G.drag_b;
            } else {
                d->cur = p;
                if (!(mods & MOD_SHIFT)) d->anchor = p;
                if (d->ro && !(mods & MOD_SHIFT) && page_click(d, p)) { plat_redraw(); return; }
            }
            G.drag = DRAG_TEXT;
            plat_redraw();
        }
        return;
    }
    if (type == 1) {
        switch (G.drag) {
        case DRAG_TEXT:
            if (d) {
                if (y < G.r_text.y) d->sy -= G.lh;
                else if (y > G.r_text.y + G.r_text.h) d->sy += G.lh;
                clamp_scroll(d);
                uint64_t p = pos_at(d, x, PAP_CLAMP(y, G.r_text.y, G.r_text.y + G.r_text.h - 1));
                if (G.drag_clicks >= 2) {
                    uint64_t a, b;
                    if (G.drag_clicks == 2) word_at(d, p, &a, &b);
                    else {
                        uint64_t L = doc_line_of(d, p);
                        a = doc_line_start(d, L);
                        b = L < d->lf ? doc_line_start(d, L + 1) : d->len;
                    }
                    if (p < G.drag_a) { d->anchor = G.drag_b; d->cur = a; }
                    else { d->anchor = G.drag_a; d->cur = PAP_MAX(b, G.drag_b); }
                } else {
                    d->cur = p;
                }
            }
            break;
        case DRAG_COLUMN:
            if (d) {
                uint64_t p = pos_at(d, x, PAP_CLAMP(y, G.r_text.y, G.r_text.y + G.r_text.h - 1));
                int64_t L1 = (int64_t)doc_line_of(d, p);
                int64_t c1 = (int64_t)floor((x - G.r_text.x + d->sx) / G.cw + 0.5);
                if (c1 < 0) c1 = 0;
                int64_t lo = PAP_MIN(G.col_l0, L1), hi = PAP_MAX(G.col_l0, L1);
                if (hi - lo > 5000) hi = lo + 5000;
                mc_clear(d);
                for (int64_t L = lo; L <= hi; L++) {
                    uint64_t a = off_of_col(d, (uint64_t)L, G.col_c0), b = off_of_col(d, (uint64_t)L, c1);
                    if (L == L1) { d->anchor = a; d->cur = b; }
                    else mc_add(d, b, a);
                }
            }
            break;
        case DRAG_VSCROLL: vscroll_to(d, y); break;
        case DRAG_SBAR: sbar_drag(x, y); if (G.sbd.v == &G.mem_sy) mem_more(); break;
        case DRAG_MEM: { int64_t a = mem_hit(x, PAP_CLAMP(y, G.r_con.y + 50, G.r_con.y + G.r_con.h - 2)); if (a >= 0) G.mem_sel = a; break; }
        case DRAG_TERM_SEL: term_mouse_sel(x, y, 0, 1); break;
        case DRAG_GUTTER: G.gutter_set = PAP_CLAMP(x - G.r_gutter.x - 1, 1, G.r_edit.w * 0.5); break;
        case DRAG_SIDE_SPLIT: G.side_w = PAP_CLAMP(G.side_right ? G.w - x : x, 140, G.w * 0.6); break;
        case DRAG_PANEL_SPLIT:
            if (G.panel_right) G.panel_w = PAP_CLAMP(G.r_panel.x + G.r_panel.w - x, 380, G.w * 0.7);
            else G.panel_h = PAP_CLAMP(G.r_status.y - y, 90, G.h * 0.8);
            break;
        case DRAG_EDIT_SPLIT: {
            PRect A = G.r_editors;
            double f = G.split_stack ? (y - A.y) / PAP_MAX(1.0, A.h) : (x - A.x) / PAP_MAX(1.0, A.w);
            G.split_frac = PAP_CLAMP(f, 0.1, 0.9);
            app_layout();
            break;
        }
        case DRAG_HOT: {
            if (G.rd_kind && fabs(x - G.rd_x0) > 6) { G.drag = DRAG_REORDER; G.pressed_inside = 1; reorder_move(x); break; }
            if (G.pressed == HOT_MEM_COLHDR && G.mem_ncol > 1 && fabs(x - G.rd_x0) > 6) {
                G.drag = DRAG_COLMOVE;
                G.colm_tb = -1;
                G.colm_i = G.pressed_arg;
                G.colm_x0 = G.rd_x0;
                G.colm_off = 0;
                G.pressed = 0;
                G.colm_to = col_target(x);
                break;
            }
            Hot *h = hot_at(x, y);
            G.pressed_inside = h && h->id == G.pressed && h->arg == G.pressed_arg;
            break;
        }
        case DRAG_REORDER: reorder_move(x); break;
        case DRAG_COLW: G.colw[G.colw_tb][G.colw_k] = PAP_CLAMP(G.colw_w0 + x - G.colw_x0, 24.0, 3000.0); break;
        case DRAG_COLMOVE: G.colm_x = x; if (G.colm_to >= 0 || fabs(x - G.colm_x0) > 4) G.colm_to = col_target(x); break;
        case DRAG_OVMOVE: G.ov_dx = x - G.ovm_x0; G.ov_dy = y - G.ovm_y0; break;
        case DRAG_DOCK: dock_drag(x, y); break;
        case DRAG_CMAP: cmap_mouse(1, x, y, 0); break;
        }
        plat_redraw();
        return;
    }
    if (G.drag == DRAG_HOT) {
        Hot *h = hot_at(x, y);
        int id = G.pressed, arg = G.pressed_arg;
        G.pressed = 0;
        if (h && h->id == id && h->arg == arg) hot_activate(id, arg);
    }
    if (G.drag == DRAG_REORDER) {
        G.pressed = 0;
        if (G.rd_kind == RS_FILES && G.rd_item >= 0 && G.rd_item < G.ndocs) switch_doc(G.rd_item);
        app_save_session();
        msg("New order saved · right-click to reset it");
    }
    if (G.drag == DRAG_TERM_SEL && G.tsel_l0 == G.tsel_l1 && G.tsel_c0 == G.tsel_c1) G.tsel_on = 0;
    if (G.drag == DRAG_COLW || G.drag == DRAG_OVMOVE || (G.drag == DRAG_DOCK && dock_release())) app_save_session();
    if (G.drag == DRAG_CMAP) cmap_mouse(2, x, y, 0);
    if (G.drag == DRAG_COLMOVE && G.colm_to >= 0) col_move();
    G.drag = DRAG_NONE;
    G.rd_kind = 0;
    update_title();
    plat_redraw();
}
void app_scroll(double x, double y, double dx, double dy, int precise) {
    x /= UZ;
    y /= UZ;
    dx /= UZ;
    dy /= UZ;
    if (G.hover_sticky) { G.hover_sticky = 0; G.hover_visible = 0; }
    if (G.qf_open) qf_close();
    G.tip_on = 0;
    {
        Doc *td = app_doc();
        if (td && td->tool == 6 && !G.ov && in_rect(G.r_edit, x, y)) {
            cmap_scroll(x, y, dx, dy, precise);
            plat_redraw();
            return;
        }
        if (td && td->tool && !G.ov && in_rect(G.r_edit, x, y)) {
            if (td->tool == 5) *diff_sx() = PAP_MAX(0.0, *diff_sx() - dx * (precise ? 1.0 : G.cw * 3));
            G.tool_sy = PAP_CLAMP(G.tool_sy - dy * (precise ? 1.0 : G.lh * 3), 0.0, PAP_MAX(0.0, G.tool_h - G.r_edit.h + 40));
            plat_redraw();
            return;
        }
    }
    app_layout();
    double k = precise ? 1.0 : G.lh * 3;
    if (G.comp_open && in_rect(G.r_comp, x, y)) {
        G.comp_sy = PAP_CLAMP(G.comp_sy - dy * k, 0, PAP_MAX(0.0, G.ncomp * 20.0 - G.r_comp.h));
    } else if (G.ov && in_rect(G.r_ov_list, x, y)) {
        double maxs = PAP_MAX(0.0, G.ov_nres * OV_ROW - G.r_ov_list.h);
        G.ov_sy = PAP_CLAMP(G.ov_sy - dy * k, 0, maxs);
    } else if (G.show_side && in_rect(G.r_side, x, y)) {
        double rows = G.proj && proj_ready(G.proj) ? G.proj->nrows : 0;
        double maxs = PAP_MAX(0.0, rows * SIDE_ROW - (G.r_side.h - SIDE_HDR) + SIDE_ROW);
        G.side_sy = PAP_CLAMP(G.side_sy - dy * k, 0, maxs);
    } else if (G.show_panel && in_rect(G.r_panel, x, y)) {
        if (term_tab() >= 0) term_wheel(dy * k);
        else if (sbar_wheel(x, y, dx * k, dy * k)) { if (G.panel_tab == PT_MEMORY && !MI.heap) mem_more(); }
        else if (G.panel_tab == PT_DEBUG) G.dbg_sy = PAP_MAX(0.0, G.dbg_sy - dy * k);
        else if (G.panel_tab == PT_WATCH) G.watch_sy = PAP_MAX(0.0, G.watch_sy - dy * k);
        else if (G.panel_tab == PT_MEMORY && MI.heap) G.mem_heap_sy = PAP_MAX(0.0, G.mem_heap_sy - dy * k);
        else if (G.panel_tab == PT_MEMORY) {
            G.mem_sy = PAP_MAX(0.0, G.mem_sy - dy * k);
            G.mem_sx = PAP_CLAMP(G.mem_sx - dx * k, 0.0, G.mem_sxmax);
            mem_more();
        }
        else if (G.panel_tab == PT_PROBLEMS) G.prob_sy = PAP_MAX(0.0, G.prob_sy - dy * k);
        else if (G.panel_tab == PT_PERF) { int pv = PAP_CLAMP(G.perf_view, 0, 3); G.pv_sy[pv] = PAP_MAX(0.0, G.pv_sy[pv] - dy * k); }
        else if (G.panel_tab == PT_GIT && in_rect(G.r_git_files, x, y)) G.gitf_sy = PAP_MAX(0.0, G.gitf_sy - dy * k);
        else if (G.panel_tab == PT_GIT && in_rect(G.r_git_br, x, y)) G.gitb_sy = PAP_MAX(0.0, G.gitb_sy - dy * k);
        else if (G.panel_tab == PT_GIT) G.git_sy = PAP_MAX(0.0, G.git_sy - dy * k);
    } else {
        int p = G.fpane;
        if (G.npane > 1) for (int q = 0; q < 2; q++) if (in_rect(G.pane[q].r, x, y)) p = q;
        app_pane_begin(p);
        Doc *d = app_doc();
        if (d) {
            d->sy -= dy * k;
            d->sx -= dx * k;
            clamp_scroll(d);
        }
        app_pane_end();
    }
    plat_redraw();
}
int app_cursor_at(double x, double y) {
    x /= UZ;
    y /= UZ;
    app_layout();
    if (G.ov || sbar_hit(x, y) >= 0) return 0;
    Hot *ch = hot_at(x, y);
    if (ch && (ch->id == HOT_COLW || ch->id == HOT_DOCKV)) return 2;
    if (ch && ch->id == HOT_DOCKH) return 3;
    if (app_doc() && app_doc()->tool && in_rect(G.r_text, x, y)) return 0;
    if (G.show_side && fabs(x - side_edge()) <= 4 && y > G.r_side.y && y < G.r_side.y + G.r_side.h) return 2;
    if (panel_edge_hit(x, y)) return G.panel_right ? 2 : 3;
    if (G.npane > 1 && in_rect(G.r_editors, x, y)) {
        double dv = G.split_stack ? G.pane[1].hdr.y - 0.5 : G.pane[1].hdr.x - 0.5;
        if (fabs((G.split_stack ? y : x) - dv) <= 3) return G.split_stack ? 3 : 2;
        PRect o = G.pane[1 - G.fpane].r;
        if (G.pane[1 - G.fpane].doc && in_rect(o, x, y) && x > o.x + G.gutter_w && x < o.x + o.w - 11) return 1;
    }
    if (gutter_edge_hit(x, y)) return 2;
    if (app_doc() && in_rect(G.r_gutter, x, y)) return 4;
    if (app_doc() && in_rect(G.r_text, x, y)) return app_doc()->ro && page_link_at(app_doc(), (int64_t)doc_line_of(app_doc(), pos_at(app_doc(), x, y))) ? 4 : 1;
    if (G.show_panel && G.panel_tab == 0 && in_rect(G.r_con, x, y)) return 1;
    return 0;
}
void app_caret_rect(double *x, double *y, double *h) {
    app_layout();
    Doc *d = app_doc();
    *h = G.lh * UZ;
    if (!d) { *x = G.r_text.x * UZ; *y = G.r_text.y * UZ; return; }
    app_off_xy(d, d->cur, x, y);
    *x *= UZ;
    *y *= UZ;
}
typedef struct { char path[1024]; uint64_t off; } NavEntry;
static NavEntry NAV[128];
static int NNAV, NAVPOS;
static void nav_push(void) {
    Doc *d = app_doc();
    if (!d || !d->path) return;
    if (NAVPOS > 0 && !strcmp(NAV[NAVPOS - 1].path, d->path) && NAV[NAVPOS - 1].off == d->cur) return;
    if (NAVPOS >= (int)PAP_COUNTOF(NAV)) { memmove(NAV, NAV + 1, sizeof(NAV) - sizeof(NavEntry)); NAVPOS--; }
    snprintf(NAV[NAVPOS].path, sizeof(NAV[NAVPOS].path), "%s", d->path);
    NAV[NAVPOS].off = d->cur;
    NAVPOS++;
    NNAV = NAVPOS;
}
static void nav_go(int dir) {
    Doc *d = app_doc();
    if (dir < 0) {
        if (NAVPOS == 0) { msg("Nothing to go back to"); return; }
        if (NAVPOS == NNAV && d && d->path) { nav_push(); NAVPOS--; }
        NAVPOS--;
    } else {
        if (NAVPOS + 1 >= NNAV) { msg("Nothing to go forward to"); return; }
        NAVPOS++;
    }
    NavEntry *e = &NAV[NAVPOS];
    Doc *t = open_doc(e->path, 1);
    if (!t) return;
    t->cur = t->anchor = PAP_MIN(e->off, t->len);
    t->want_col = -1;
    center_line(t, doc_line_of(t, t->cur));
}
typedef struct { Doc *d; dispatch_source_t src; int fd; double ignore_until; } Watch;
static Watch WATCH[256];
static int NWATCH;
static void unwatch(Doc *d) {
    for (int i = 0; i < NWATCH; i++)
        if (WATCH[i].d == d) {
            dispatch_source_cancel(WATCH[i].src);
            dispatch_release(WATCH[i].src);
            close(WATCH[i].fd);
            WATCH[i] = WATCH[--NWATCH];
            i--;
        }
}
static void watch_doc(Doc *d);
static void watch_event(void *ctx) {
    Doc *d = ctx;
    if (!doc_alive(d)) return;
    double ign = 0;
    for (int i = 0; i < NWATCH; i++) if (WATCH[i].d == d) ign = WATCH[i].ignore_until;
    if (now_ms() < ign) { unwatch(d); watch_doc(d); return; }
    if (!d->path || access(d->path, R_OK) != 0) { msg("%s was removed or renamed on disk", d->name); unwatch(d); return; }
    if (doc_modified(d)) { msg("%s changed on disk — your unsaved version is kept", d->name); unwatch(d); watch_doc(d); return; }
    reload_doc(d);
}
static void watch_doc(Doc *d) {
    if (!d->path || NWATCH >= (int)PAP_COUNTOF(WATCH) || G.headless) return;
    int fd = open(d->path, O_EVTONLY);
    if (fd < 0) return;
    dispatch_source_t s = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, (uintptr_t)fd,
                                                 DISPATCH_VNODE_WRITE | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_EXTEND,
                                                 dispatch_get_main_queue());
    if (!s) { close(fd); return; }
    dispatch_set_context(s, d);
    dispatch_source_set_event_handler_f(s, watch_event);
    WATCH[NWATCH++] = (Watch){ d, s, fd, 0 };
    dispatch_resume(s);
}
static void watch_ignore_save(Doc *d) {
    for (int i = 0; i < NWATCH; i++) if (WATCH[i].d == d) WATCH[i].ignore_until = now_ms() + 1500;
    if (!NWATCH || G.headless) return;
}
static void reload_enc(Doc *d, uint32_t enc) {
    char err[512];
    Doc *n = doc_open_enc(d->path, enc, err, sizeof(err));
    if (!n) { msg("Reload failed: %s", err); return; }
    n->cur = n->anchor = PAP_MIN(d->cur, n->len);
    n->sy = d->sy;
    n->want_col = -1;
    n->wrap = d->wrap;
    n->lang = d->lang;
    n->lang_set = d->lang_set;
    if (d->wrap && d->wrap_cols) wrap_build(n, d->wrap_cols);
    for (int i = 0; i < d->nbp; i++) { bp_ensure(n, n->nbp + 1); n->bp[n->nbp] = d->bp[i]; n->bpcond[n->nbp] = d->bpcond[i] ? xstrdup(d->bpcond[i]) : NULL; n->bpoff[n->nbp] = d->bpoff[i]; n->nbp++; }
    for (int i = 0; i < G.ndocs; i++) {
        if (G.docs[i] != d) continue;
        unwatch(d);
        lsp_doc_closed(d);
        if (G.dbg_doc == d) G.dbg_doc = n;
        if (G.comp_doc == d) { comp_close(); G.comp_doc = NULL; }
        asm_swap(d, n);
        G.docs[i] = n;
        n->vp = d->vp;
        for (int q = 0; q < G.npane; q++) {
            if (G.pane[q].vdoc == d) pane_unpark(q);
            if (G.pane[q].doc == d) G.pane[q].doc = n;
        }
        doc_free(d);
        lsp_doc_opened(n);
        watch_doc(n);
        git_refresh(n->path);
        if (enc == ENC_AUTO || !n->enc_forced) msg("%s reloaded (changed on disk)", n->name);
        else msg("%s reopened as %s", n->name, doc_encoding_name(n));
        update_title();
        break;
    }
}
void reload_doc(Doc *d) { reload_enc(d, d->enc_forced ? d->enc : ENC_AUTO); }
static void enc_menu(double x, double y) {
    Doc *d = app_doc();
    if (!d) return;
    enum { EO = 22000, ES = 22100 };
    MItem m[24];
    char lab[24][96];
    int n = 0;
    m[n++] = (MItem){ "Reopen with Encoding", 0, 0 };
    for (int i = 0; i < enc_count() && n < 10; i++) {
        snprintf(lab[n], sizeof(lab[n]), "%s%s", enc_at(i) == d->enc && !(d->bom && !d->enc) ? "✓ " : "", enc_name(enc_at(i)));
        m[n] = (MItem){ lab[n], EO + i, d->path != NULL };
        n++;
    }
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "Save with Encoding", 0, 0 };
    m[n++] = (MItem){ "UTF-8 with BOM", ES + 99, 1 };
    for (int i = 0; i < enc_count() && n < 22; i++) {
        snprintf(lab[n], sizeof(lab[n]), "%s", enc_name(enc_at(i)));
        m[n] = (MItem){ lab[n], ES + i, 1 };
        n++;
    }
    int a = pop_menu(m, n, x, y);
    char t[400];
    if (a >= EO && a < EO + 99) {
        uint32_t e = enc_at(a - EO);
        snprintf(t, sizeof(t), "Reopen “%s” as %s?", d->name, enc_name(e));
        if (doc_modified(d) && plat_alert(t, "Your unsaved changes will be lost.", "Reopen", "Cancel", NULL) != 0) return;
        reload_enc(d, e);
        return;
    }
    if (a < ES || a > ES + 99) return;
    int bom = a == ES + 99;
    uint32_t e = bom ? 0 : enc_at(a - ES);
    if (!doc_enc_fits(d, e)) {
        snprintf(t, sizeof(t), "Some characters of “%s” don't exist in %s.", d->name, enc_name(e));
        if (plat_alert(t, "They will be written as “?”.", "Convert", "Cancel", NULL) != 0) return;
    }
    int has = d->len >= 3 && doc_byte(d, 0) == 0xEF && doc_byte(d, 1) == 0xBB && doc_byte(d, 2) == 0xBF;
    if (has && !bom) { doc_push_undo(d); doc_delete(d, 0, 3); }
    if (!has && bom) { doc_push_undo(d); doc_insert(d, 0, "\xEF\xBB\xBF", 3); }
    d->enc = e;
    d->bom = bom || e == kCFStringEncodingUTF16LE || e == kCFStringEncodingUTF16BE;
    d->enc_forced = e != 0;
    if (!d->path) { msg("%s will be saved as %s", d->name, doc_encoding_name(d)); return; }
    if (save_doc(d) == 0) msg("Saved %s as %s", d->name, doc_encoding_name(d));
}
static void session_path(char *out, size_t cap) {
    char dir[PATH_MAX];
    app_support(dir, sizeof(dir));
    snprintf(out, cap, "%s/session.json", dir);
}
void app_save_session(void) {
    if (G.headless || G.fresh) return;
    JBuf b = { 0 };
    jb_raw(&b, "{\"project\":");
    jb_str(&b, G.proj ? G.proj->root : "");
    jb_raw(&b, ",\"active\":");
    jb_int(&b, G.cur);
    jb_raw(&b, ",\"side\":");
    jb_int(&b, G.show_side);
    jb_raw(&b, ",\"side_w\":");
    jb_num(&b, G.side_w);
    jb_raw(&b, ",\"panel\":");
    jb_int(&b, G.show_panel);
    jb_raw(&b, ",\"panel_h\":");
    jb_num(&b, G.panel_h);
    jb_raw(&b, ",\"gutter\":");
    jb_num(&b, G.gutter_set);
    watches_save(&b);
    order_save(&b, "tab_order", G.tab_order, PT_COUNT);
    jb_raw(&b, ",\"tab_hide\":");
    jb_int(&b, G.tab_hide);
    order_save(&b, "tool_order", G.tool_order, TI_COUNT);
    order_save(&b, "phdr_order", G.phdr_order, 2);
    order_save(&b, "status_order", G.status_order, ST_COUNT);
    order_save(&b, "git_order", G.git_order, 5);
    order_save(&b, "card_order", G.card_order, 6);
    dock_save(&b);
    if (G.npane > 1 && G.pane[0].doc && G.pane[1].doc && G.pane[0].doc->path && G.pane[1].doc->path) {
        jb_raw(&b, ",\"split\":{\"left\":");
        jb_str(&b, G.pane[0].doc->path);
        jb_raw(&b, ",\"right\":");
        jb_str(&b, G.pane[1].doc->path);
        jb_raw(&b, ",\"focus\":");
        jb_int(&b, G.fpane);
        jb_raw(&b, ",\"stack\":");
        jb_int(&b, G.split_stack);
        jb_raw(&b, ",\"frac\":");
        jb_num(&b, G.split_frac);
        jb_raw(&b, "}");
    }
    jb_raw(&b, ",\"docs\":[");
    int first = 1;
    for (int i = 0; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        if (!d->path) continue;
        if (!first) jb_raw(&b, ",");
        first = 0;
        jb_raw(&b, "{\"path\":");
        jb_str(&b, d->path);
        jb_raw(&b, ",\"cur\":");
        jb_int(&b, (long long)d->cur);
        jb_raw(&b, ",\"sy\":");
        jb_num(&b, d->sy);
        jb_raw(&b, ",\"top\":");
        jb_int(&b, (long long)app_row_to_line(d, (int64_t)(d->sy / G.lh)));
        jb_raw(&b, ",\"wrap\":");
        jb_int(&b, d->wrap);
        jb_raw(&b, ",\"lang\":");
        jb_str(&b, lang_get(d->lang)->id);
        jb_raw(&b, ",\"bp\":[");
        for (int k = 0; k < d->nbp; k++) { if (k) jb_raw(&b, ","); jb_int(&b, (long long)d->bp[k]); }
        jb_raw(&b, "],\"bpoff\":[");
        for (int k = 0, f1 = 1; k < d->nbp; k++) if (d->bpoff[k]) { if (!f1) jb_raw(&b, ","); f1 = 0; jb_int(&b, (long long)d->bp[k]); }
        jb_raw(&b, "]}");
    }
    jb_raw(&b, "],\"assoc\":{");
    for (int i = 0; i < NASSOC; i++) { if (i) jb_raw(&b, ","); jb_str(&b, ASSOC[i][0]); jb_raw(&b, ":"); jb_str(&b, ASSOC[i][1]); }
    jb_raw(&b, "},\"side_right\":");
    jb_int(&b, G.side_right);
    jb_raw(&b, ",\"rules\":");
    jb_int(&b, G.rules);
    jb_raw(&b, ",\"panel_right\":");
    jb_int(&b, G.panel_right);
    jb_raw(&b, ",\"mem_cols\":[");
    for (int i = 0; i < G.mem_ncol; i++) { char t[32]; snprintf(t, sizeof(t), "%s[%d,%d]", i ? "," : "", G.mem_col_size[i], G.mem_col_kind[i]); jb_raw(&b, t); }
    jb_raw(&b, "]");
    jb_raw(&b, ",\"panel_w\":");
    jb_num(&b, G.panel_w);
    jb_raw(&b, ",\"ov_dx\":");
    jb_num(&b, G.ov_dx);
    jb_raw(&b, ",\"ov_dy\":");
    jb_num(&b, G.ov_dy);
    jb_raw(&b, ",\"colord\":[");
    for (int t = 0, f1 = 1; t < TB_COUNT; t++) {
        if (G.colordn[t] < 2) continue;
        char e[96];
        int k = snprintf(e, sizeof(e), "%s[%d", f1 ? "" : ",", t);
        for (int s = 0; s < G.colordn[t] && s < TB_MAXC; s++) k += snprintf(e + k, sizeof(e) - (size_t)k, ",%d", G.colord[t][s]);
        snprintf(e + k, sizeof(e) - (size_t)k, "]");
        jb_raw(&b, e);
        f1 = 0;
    }
    jb_raw(&b, "]");
    jb_raw(&b, ",\"colw\":[");
    for (int t = 0, f1 = 1; t < TB_COUNT; t++)
        for (int k = 0; k < TB_MAXC; k++) {
            if (G.colw[t][k] <= 0) continue;
            char e[64];
            snprintf(e, sizeof(e), "%s[%d,%d,%.0f]", f1 ? "" : ",", t, k, G.colw[t][k]);
            jb_raw(&b, e);
            f1 = 0;
        }
    jb_raw(&b, "]");
    jb_raw(&b, ",\"runcfg\":");
    runcfg_json(&b);
    jb_raw(&b, "}");
    char path[PATH_MAX];
    session_path(path, sizeof(path));
    FILE *f = fopen(path, "w");
    if (f) { fwrite(b.s, 1, b.n, f); fclose(f); }
    jb_free(&b);
}
int app_restore_session(void) {
    char path[PATH_MAX];
    session_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (8 << 20)) { fclose(f); return 0; }
    char *buf = xmalloc((size_t)n);
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    JArena ar = { 0 };
    JVal *s = json_parse(&ar, buf, got);
    free(buf);
    if (!s) return 0;
    JVal *as = jget(s, "assoc");
    for (size_t i = 0; as && as->t == J_OBJ && i < jlen(as) && NASSOC < 64; i++) {
        if (as->items[i]->t != J_STR) continue;
        snprintf(ASSOC[NASSOC][0], sizeof(ASSOC[0][0]), "%s", as->keys[i]);
        snprintf(ASSOC[NASSOC][1], sizeof(ASSOC[0][1]), "%s", as->items[i]->str);
        NASSOC++;
    }
    G.side_right = (int)jnum(s, "side_right", 0);
    G.panel_right = (int)jnum(s, "panel_right", 0);
    G.rules = (int)jnum(s, "rules", 0) & (RU_MISRA | RU_CERT | RU_NASA);
    G.panel_w = jnum(s, "panel_w", G.panel_w);
    G.ov_dx = PAP_CLAMP(jnum(s, "ov_dx", 0), -4000, 4000);
    G.ov_dy = PAP_CLAMP(jnum(s, "ov_dy", 0), -4000, 4000);
    JVal *col = jget(s, "colord");
    for (size_t i = 0; i < jlen(col); i++) {
        const JVal *e = jat(col, i), *e0 = jat(e, 0);
        size_t ne = jlen(e);
        if (!e0 || e0->t != J_NUM || ne < 3 || ne > TB_MAXC + 1) continue;
        int t = (int)e0->num, ok = t >= 0 && t < TB_COUNT, seen[TB_MAXC] = { 0 };
        for (size_t k = 1; k < ne && ok; k++) {
            const JVal *v = jat(e, k);
            int o = v && v->t == J_NUM ? (int)v->num : -1;
            ok = o >= 0 && o < (int)ne - 1 && !seen[o]++;
            if (ok) G.colord[t][k - 1] = o;
        }
        if (ok) G.colordn[t] = (int)ne - 1;
    }
    JVal *cwl = jget(s, "colw");
    for (size_t i = 0; i < jlen(cwl); i++) {
        const JVal *e = jat(cwl, i), *e0 = jat(e, 0), *e1 = jat(e, 1), *e2 = jat(e, 2);
        if (!e0 || !e1 || !e2 || e0->t != J_NUM || e1->t != J_NUM || e2->t != J_NUM) continue;
        int t = (int)e0->num, k = (int)e1->num;
        if (t >= 0 && t < TB_COUNT && k >= 0 && k < TB_MAXC && e2->num >= 24 && e2->num <= 3000) G.colw[t][k] = e2->num;
    }
    JVal *mc = jget(s, "mem_cols");
    int nmc = 0;
    for (size_t i = 0; i < jlen(mc) && nmc < 8; i++) {
        const JVal *e = jat(mc, i);
        const JVal *e0 = jat(e, 0), *e1 = jat(e, 1);
        if (!e0 || !e1 || e0->t != J_NUM || e1->t != J_NUM) continue;
        int sz = (int)e0->num, kd = (int)e1->num;
        if ((sz != 1 && sz != 2 && sz != 4 && sz != 8) || kd < 0 || kd > MXK_UTF8) continue;
        G.mem_col_size[nmc] = sz;
        G.mem_col_kind[nmc] = kd;
        nmc++;
    }
    if (nmc) G.mem_ncol = nmc;
    runcfg_load(jget(s, "runcfg"));
    const char *proj = jstr(s, "project", "");
    if (*proj && access(proj, R_OK) == 0) app_open_path(proj);
    G.show_side = (int)jnum(s, "side", G.show_side);
    G.side_w = jnum(s, "side_w", G.side_w);
    G.show_panel = (int)jnum(s, "panel", G.show_panel);
    G.panel_h = jnum(s, "panel_h", G.panel_h);
    G.gutter_set = jnum(s, "gutter", G.gutter_set);
    watches_load(jget(s, "watches"));
    order_load(G.tab_order, PT_COUNT, jget(s, "tab_order"));
    G.tab_hide = (int)jnum(s, "tab_hide", 0) & ((1 << PT_COUNT) - 1);
    if (G.tab_hide == (1 << PT_COUNT) - 1) G.tab_hide = 0;
    order_load(G.tool_order, TI_COUNT, jget(s, "tool_order"));
    {
        const JVal *to = jget(s, "tool_order");
        int hm = 0, ht = 0;
        for (size_t i = 0; i < jlen(to); i++) {
            int id = jat(to, i) && jat(to, i)->t == J_NUM ? (int)jat(to, i)->num : -1;
            hm |= id == TI_MAP;
            ht |= id == TI_MAPTOOLS;
        }
        tool_place(G.tool_order, !hm, !ht);
    }
    order_load(G.phdr_order, 2, jget(s, "phdr_order"));
    order_load(G.status_order, ST_COUNT, jget(s, "status_order"));
    order_load(G.git_order, 5, jget(s, "git_order"));
    order_load(G.card_order, 6, jget(s, "card_order"));
    dock_load(jget(s, "dock"));
    JVal *docs = jget(s, "docs");
    for (size_t i = 0; i < jlen(docs); i++) {
        JVal *x = jat(docs, i);
        const char *p = jstr(x, "path", NULL);
        if (!p || access(p, R_OK) != 0) continue;
        Doc *d = open_doc(p, 0);
        if (!d) continue;
        d->cur = d->anchor = PAP_MIN((uint64_t)jnum(x, "cur", 0), d->len);
        d->sy = jnum(x, "sy", 0);
        d->wrap = (int)jnum(x, "wrap", d->wrap);
        int ll = lang_by_id(jstr(x, "lang", ""));
        if (ll > 0) doc_set_lang(d, ll);
        if (jget(x, "top")) d->sy = jnum(x, "top", 0) * G.lh;
        JVal *bps = jget(x, "bp");
        for (size_t k = 0; k < jlen(bps); k++) {
            const JVal *bv = jat(bps, k);
            int64_t L = bv && bv->t == J_NUM ? (int64_t)bv->num : -1;
            if (L >= 0 && (uint64_t)L <= d->lf && !bp_has(d, L)) bp_toggle(d, L);
        }
        JVal *bo = jget(x, "bpoff");
        for (size_t k = 0; k < jlen(bo); k++) { const JVal *bv = jat(bo, k); if (bv && bv->t == J_NUM) bp_enable(d, (int64_t)bv->num, 0); }
    }
    JVal *ws = jget(s, "watches");
    for (size_t i = 0; i < jlen(ws); i++) { const JVal *wv = jat(ws, i); if (wv && wv->t == J_STR) dap_watch_add(wv->str); }
    int act = (int)jnum(s, "active", 0);
    if (G.ndocs) switch_doc(PAP_CLAMP(act, 0, G.ndocs - 1));
    JVal *sp = jget(s, "split");
    if (sp && G.ndocs) {
        int l = find_doc(jstr(sp, "left", "")), r = find_doc(jstr(sp, "right", ""));
        if (l >= 0 && r >= 0) {
            G.split_stack = (int)jnum(sp, "stack", 0);
            G.split_frac = PAP_CLAMP(jnum(sp, "frac", 0.5), 0.1, 0.9);
            switch_doc(l);
            split_toggle();
            switch_doc(r);
            if (!(int)jnum(sp, "focus", 1)) pane_focus(0);
        }
    }
    json_arena_free(&ar);
    return G.ndocs > 0 || G.proj != NULL;
}
uint8_t *MPREV;
int64_t MPREV_LEN;
uint64_t MPREV_ADDR;
MOwner MOWN[32];
int NMOWN, MOWN_GEN;
int app_mem_owner(uint64_t a) {
    for (int i = 0; i < NMOWN; i++) if (MOWN[i].size && a >= MOWN[i].addr && a < MOWN[i].addr + MOWN[i].size) return i;
    return -1;
}
int app_mem_owners(void) { return NMOWN; }
const char *app_mem_owner_info(int i, uint64_t *addr, uint64_t *size) {
    if (i < 0 || i >= NMOWN) return NULL;
    *addr = MOWN[i].addr;
    *size = MOWN[i].size;
    return MOWN[i].name;
}
int app_mem_changed(uint64_t a) {
    if (!MPREV || a < MPREV_ADDR || a >= MPREV_ADDR + (uint64_t)MPREV_LEN || a < G.mem_addr || a >= G.mem_addr + (uint64_t)G.mem_len) return 0;
    return MPREV[a - MPREV_ADDR] != G.mem[a - G.mem_addr];
}
uint64_t hover_gen;
const MemInfo *app_meminfo(void) { return &MI; }
void app_mem_kind(uint64_t a, char *out, size_t cap) { mx_quick(a, out, cap); }
void app_mem_where(uint64_t a) {
    if (!dap_active() || run_state() != RS_PAUSED || !a || (a == MI.where_addr && MI.where_step == MI.step)) return;
    if (MI.where_busy) { MI.where_pending = a; return; }
    MI.where_addr = a;
    MI.where_step = MI.step;
    mx_quick(a, MI.where, sizeof(MI.where));
    int r = mx_region_at(MI.reg, MI.nreg, a);
    if (!strncmp(MI.where, "Stack", 5) || r < 0) return;
    if (MI.reg[r].name[0]) {
        char cmd[64];
        snprintf(cmd, sizeof(cmd), "`image lookup -a 0x%llx", (unsigned long long)a);
        dap_evaluate(cmd, "repl", on_mx_lookup, (void *)(uintptr_t)a);
    } else if (MI.pid > 0) {
        char cmd[96];
        snprintf(cmd, sizeof(cmd), "/usr/bin/malloc_history -q %d 0x%llx 2>&1", MI.pid, (unsigned long long)a);
        MI.where_busy = 1;
        snprintf(MI.where, sizeof(MI.where), "Heap · looking up the block…");
        prof_bg(cmd, mx_where_heap, (void *)(uintptr_t)a);
    }
}
int blk_cmp(const void *a, const void *b) {
    uint64_t x = ((const MxBlock *)a)->lo, y = ((const MxBlock *)b)->lo;
    return x < y ? -1 : x > y;
}
static void on_hover(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    if ((uint64_t)(uintptr_t)ctx != hover_gen || !ok) return;
    const char *type = jstr(body, "type", NULL);
    snprintf(G.hover_text, sizeof(G.hover_text), "%s = %s%s%s%s", G.hover_word, jstr(body, "result", ""),
             type ? "    " : "", type ? type : "", "");
    G.hover_visible = 1;
    hov_start(G.hover_word);
    plat_redraw();
}
static void hover_fire(void *ctx) {
    if ((uint64_t)(uintptr_t)ctx != hover_gen) return;
    Doc *d = app_doc();
    if (!d || !dap_active() || run_state() != RS_PAUSED || !in_rect(G.r_text, G.hover_x, G.hover_y)) return;
    uint64_t p = pos_at(d, G.hover_x, G.hover_y), a, b;
    word_at(d, p, &a, &b);
    if (b <= a || b - a > 200 || cclass(doc_byte(d, a)) != 1) return;
    for (;;) {
        int c1 = a >= 1 ? doc_byte(d, a - 1) : -1, c2 = a >= 2 ? doc_byte(d, a - 2) : -1;
        uint64_t k = c1 == '.' ? 1 : (c1 == '>' && c2 == '-') ? 2 : 0;
        if (!k || a < k + 1 || cclass(doc_byte(d, a - k - 1)) != 1) break;
        uint64_t x, y;
        word_at(d, a - k - 1, &x, &y);
        a = x;
    }
    if (b - a >= sizeof(G.hover_word)) return;
    doc_read(d, a, b - a, G.hover_word);
    G.hover_word[b - a] = 0;
    dap_evaluate(G.hover_word, "hover", on_hover, (void *)(uintptr_t)hover_gen);
}
static int lsp_hover_text(const char *t, char *out, size_t cap) {
    size_t k = 0;
    int lines = 0;
    for (const char *p = t; *p && k + 4 < cap && lines < 3; p++) {
        if (*p == '`' || *p == '#') continue;
        if (*p == '\n') {
            if (k && out[k - 1] != ' ') { out[k++] = ' '; out[k++] = ' '; lines++; }
            continue;
        }
        out[k++] = *p;
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    return k > 0;
}
static void on_lsp_hover(void *ctx, const char *t) {
    if ((uint64_t)(uintptr_t)ctx != hover_gen || !t || !*t) return;
    if (!lsp_hover_text(t, G.hover_text, sizeof(G.hover_text))) return;
    G.hover_visible = 1;
    plat_redraw();
}
static void hover_fire_edit(void *ctx) {
    if ((uint64_t)(uintptr_t)ctx != hover_gen) return;
    Doc *d = app_doc();
    if (!d || d->tool || G.ov || !in_rect(G.r_text, G.hover_x, G.hover_y)) return;
    uint64_t p = pos_at(d, G.hover_x, G.hover_y);
    uint64_t L = doc_line_of(d, p);
    int col = (int)(p - doc_line_start(d, L));
    const Diag *dg;
    int n = lsp_diags(d, &dg);
    for (int i = 0; i < n; i++) {
        if (dg[i].line != (int)L) continue;
        if (col >= dg[i].col - 1 && (col <= dg[i].ecol + 1 || dg[i].eline > dg[i].line)) {
            snprintf(G.hover_text, sizeof(G.hover_text), "%s %s", dg[i].severity == 1 ? "✕" : dg[i].severity == 2 ? "⚠" : "ℹ", dg[i].msg);
            G.hover_visible = 1;
            plat_redraw();
            return;
        }
    }
    uint64_t a, b;
    const char *lid = lang_get(d->lang)->id;
    char ft[128];
    if (!strcmp(lid, "asm") && asm_word(d, p, ft, sizeof(ft), &a)) {
        char doc[600];
        if (asm_doc(ft, doc, sizeof(doc))) {
            snprintf(G.hover_text, sizeof(G.hover_text), "%s\n%s", ft, doc);
            G.hover_visible = 1;
            plat_redraw();
            return;
        }
    }
    if ((!strcmp(lid, "make") || !strcmp(lid, "cmake") || !strcmp(lid, "shell") || !strcmp(lid, "text") || !strcmp(lid, "markdown")) && flag_token(d, p, ft, sizeof(ft), NULL)) {
        char doc[500];
        if (flag_doc(ft, doc, sizeof(doc))) {
            snprintf(G.hover_text, sizeof(G.hover_text), "%s\n%s", ft, doc);
            G.hover_visible = 1;
            plat_redraw();
            return;
        }
    }
    if (literal_at(d, p, &a, &b)) {
        char lit[96];
        doc_read(d, a, b - a, lit);
        lit[b - a] = 0;
        if (conv_summary(lit, G.hover_text, sizeof(G.hover_text))) { G.hover_visible = 1; plat_redraw(); return; }
    }
    word_at(d, p, &a, &b);
    if (b <= a || cclass(doc_byte(d, a)) != 1) return;
    if (lsp_active(d)) { lsp_hover(d, p, on_lsp_hover, (void *)(uintptr_t)hover_gen); return; }
    const ApiEnt *e = api_at(d, a, b);
    if (!e) return;
    snprintf(G.hover_text, sizeof(G.hover_text), "%s%s%s", e->sig, e->doc[0] ? "\n" : "", e->doc);
    G.hover_visible = 1;
    plat_redraw();
}
void open_text_doc(const char *title, const char *text, size_t n) {
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->ro && !strcmp(G.docs[i]->name, title)) { switch_doc(i); return; }
    Doc *d = doc_new_mem(title, text, n);
    d->want_col = -1;
    d->ro = 1;
    d->lang = lang_by_id("man");
    PAP_GROW(G.docs, G.capdocs, G.ndocs + 1);
    G.docs[G.ndocs++] = d;
    switch_doc(G.ndocs - 1);
}
static int go_docs(const ApiEnt *e) {
    char exe[1024], q[300], cmd[1500];
    if (!tool_resolve("go", exe, sizeof(exe))) return 0;
    if (e->kind == 'p') {
        const char *a = strchr(e->sig, '"'), *b = a ? strchr(a + 1, '"') : NULL;
        if (!b) return 0;
        snprintf(q, sizeof(q), "%.*s", (int)(b - a - 1), a + 1);
    } else snprintf(q, sizeof(q), "%s.%s", e->scope, e->name);
    for (const char *x = q; *x; x++)
        if (!is_idc((unsigned char)*x) && !strchr("/.", *x)) return 0;
    snprintf(cmd, sizeof(cmd), "'%s' doc -all=false '%s' 2>&1", exe, q);
    FILE *f = popen(cmd, "r");
    if (!f) return 0;
    Str out = { 0 };
    char buf[4096];
    size_t got;
    while ((got = fread(buf, 1, sizeof(buf), f)) > 0) str_catn(&out, buf, got);
    int ok = pclose(f) == 0 && out.n;
    char title[320];
    snprintf(title, sizeof(title), "go doc %s", q);
    if (ok) open_text_doc(title, out.s, out.n);
    free(out.s);
    return ok;
}
int flag_token(Doc *d, uint64_t off, char *out, size_t cap, uint64_t *fa) {
    uint64_t s = off, e = off;
    for (int g = 0; g < 120 && s > 0; g++) { int c = doc_byte(d, s - 1); if (c <= ' ' || c == '"' || c == '\'' || c == '(' || c == ')') break; s--; }
    for (int g = 0; g < 120 && e < d->len; g++) { int c = doc_byte(d, e); if (c <= ' ' || c == '"' || c == '\'' || c == '(' || c == ')') break; e++; }
    if (e <= s + 1 || e - s >= cap || doc_byte(d, s) != '-' || !isalpha(doc_byte(d, s + 1))) return 0;
    doc_read(d, s, e - s, out);
    out[e - s] = 0;
    if (fa) *fa = s;
    return 1;
}
static void manual_open(void) {
    Str s = { 0 };
    str_cat(&s, "ROSETTA STONED MANUAL\n\n"
                "DOCUMENTATION\n"
                "    Put the cursor on a name — a C function, a type, a flag such as -Wall — and press ⌃⌘H, or right-click → Documentation.\n"
                "    C and C++ names open their manual page (man 3 printf); compiler flags show what they do.\n"
                "    Help → Compiler Flags lists every flag Rosetta Stoned knows, grouped.\n    Your own functions and variables show where they are defined; while debugging, ⌃⌘H shows the value and its memory.\n\n"
                "ROSETTA TOOLKIT (Help → Rosetta Toolkit, ⌃⌘X)\n"
                "    One page for everything: type a number (42, 0x2A, 0b101010, -1, 3.14, 'A'), text in quotes or bytes (de ad be ef).\n"
                "    Numbers: every base, two's complement, bytes in memory, the bits as boxes you can click to flip, masks, bit counts,\n"
                "    power of two, alignment, byte swap, bit reversal, Gray code, BCD and fixed point (Q15, Q31, Q16.16).\n"
                "    Text and bytes: hex, binary, C string and C array, Base64, CRC-8, CRC-16 (CCITT, XMODEM, MODBUS), CRC-32, sum and XOR.\n"
                "    The ASCII table with the control names and Ctrl keys is at the bottom. Click any value to copy it.\n"
                "    In the code, point at a number to see its forms; right-click it to convert it in place.\n\n"
                "ASSEMBLY (Run → Show Assembly, ⌥⌘A, or right-click C/C++ code)\n"
                "    Opens next to the code and follows every edit. Lines with the same colour in both sides belong together;\n"
                "    the line under the cursor and its instructions are highlighted. Right-click the assembly for -O0…-Os,\n"
                "    arm64 or x86-64 and Intel syntax. Point at an instruction (or ⌃⌘H) to see what it does.\n\n"
                "RUNNING PROGRAMS\n"
                "    Run ⌘R · Debug ⌘Y · Stop ⌘. — Run → Edit Configurations… sets arguments, input, environment, the C/C++ standard,\n"
                "    compiler flags, sanitizers, Debug/Release and the process limit that stops fork bombs.\n\n"
                "MEMORY (while the debugger is paused)\n"
                "    Point at a variable: the tooltip shows its address, its bytes, where it lives (stack frame, heap block, global)\n"
                "    and, for a struct, every field with its offset, size and the padding between them. Click the tooltip to open it in Memory.\n"
                "    The Memory tab names every local and field on the right, stripes struct padding, marks each stack frame, sp, the saved\n"
                "    frame pointer and the return address, underlines pointers (⌘-click follows them, ◀ ▶ go back and forward) and turns\n"
                "    the bytes of the last step red. Point at a byte to see what it belongs to and which line last changed it.\n"
                "    Find (⌘F inside Memory) searches bytes, text or numbers. Snapshot keeps a copy: later differences turn orange.\n"
                "    Malloc Blocks lists every live malloc block of the program with the line that allocated it.\n"
                "    Right-click selected bytes: Stop When These Bytes Change (a watchpoint), View as Array (int, double, a struct…), Add Bookmark.\n"
                "    ••• changes the columns, the byte order (little/big-endian) and the text column (ASCII/UTF-8).\n\n"
                "KEYBOARD SHORTCUTS (Rosetta Stoned → Settings… changes them)\n");
    const char *menu = "";
    for (int i = 0; i < keys_count(); i++) {
        MenuCmd *m = keys_at(i);
        if (!m || !strcmp(m->title, "-")) continue;
        if (strcmp(menu, m->menu)) { menu = m->menu; str_cat(&s, "\n    "); str_cat(&s, menu); str_cat(&s, "\n"); }
        char k[48] = "", line[300];
        if (m->key[0]) keys_label(m->key, m->mods, k, sizeof(k));
        snprintf(line, sizeof(line), "        %-44s %s\n", m->title, k);
        str_cat(&s, line);
    }
    open_text_doc(APP_NAME " Manual", s.s, s.n);
    free(s.s);
}
static uint64_t DOC_GEN;
static double DOC_X, DOC_Y;
static int DOC_DONE;
static void doc_tip(void) {
    G.hover_x = DOC_X;
    G.hover_y = DOC_Y;
    hover_gen++;
    DOC_DONE = 1;
    G.hover_visible = 1;
    G.hover_sticky = 1;
    plat_redraw();
}
static int doc_symbol(Doc *d, const char *w) {
    for (int k = -1; k < G.ndocs; k++) {
        Doc *o = k < 0 ? d : G.docs[k];
        if (k >= 0 && o == d) continue;
        Sym *sy = NULL;
        int n = struct_symbols(o, &sy), hit = -1;
        for (int i = 0; i < n && hit < 0; i++) if (!strcmp(sy[i].name, w)) hit = i;
        if (hit >= 0) {
            char ln[300];
            uint64_t ls = doc_line_start(o, (uint64_t)sy[hit].line), le = doc_line_end(o, (uint64_t)sy[hit].line);
            size_t n2 = (size_t)PAP_MIN(le - ls, (uint64_t)sizeof(ln) - 1);
            doc_read(o, ls, n2, ln);
            ln[n2] = 0;
            char *t = ln;
            while (*t == ' ' || *t == '\t') t++;
            snprintf(G.hover_text, sizeof(G.hover_text), "%s\n%s %s · %s line %lld · ⌃⌘J jumps there", t, sy[hit].kind[0] ? sy[hit].kind : "defined", w, o->name, (long long)sy[hit].line + 1);
            free(sy);
            doc_tip();
            return 1;
        }
        free(sy);
    }
    return 0;
}
static Doc *DOCD;
static char DOCW[96];
static int lsp_hover_text(const char *t, char *out, size_t cap);
static void doc_fallback(void) {
    int alive = 0;
    for (int i = 0; i < G.ndocs; i++) alive |= G.docs[i] == DOCD;
    if (!alive || !doc_symbol(DOCD, DOCW)) msg("No documentation for %s — not a C library name, a keyword or something defined in the open files", DOCW);
    DOC_DONE = 1;
    plat_redraw();
}
static void on_doc_lsp(void *ctx, const char *t) {
    if ((uint64_t)(uintptr_t)ctx != DOC_GEN || DOC_DONE) return;
    if (t && lsp_hover_text(t, G.hover_text, sizeof(G.hover_text))) { doc_tip(); return; }
    doc_fallback();
}
static void doc_timeout(void *ctx) {
    if ((uint64_t)(uintptr_t)ctx == DOC_GEN && !DOC_DONE) doc_fallback();
}
static void on_doc_eval(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    if ((uint64_t)(uintptr_t)ctx != DOC_GEN || DOC_DONE) return;
    if (!ok) { doc_fallback(); return; }
    const char *type = jstr(body, "type", NULL);
    snprintf(G.hover_text, sizeof(G.hover_text), "%s = %s%s%s", G.hover_word, jstr(body, "result", ""), type ? "    " : "", type ? type : "");
    doc_tip();
    hov_start(G.hover_word);
}
static void show_docs(Doc *d, uint64_t off) {
    uint64_t a, b;
    char ft[128];
    G.hover_sticky = 0;
    DOC_GEN++;
    DOC_DONE = 0;
    if (flag_token(d, off, ft, sizeof(ft), &a)) {
        char doc[500];
        if (flag_doc(ft, doc, sizeof(doc))) {
            double x, y;
            app_off_xy(d, a, &x, &y);
            DOC_X = x;
            DOC_Y = y + G.lh - 18;
            snprintf(G.hover_text, sizeof(G.hover_text), "%s\n%s\nHelp → Compiler Flags lists them all", ft, doc);
            doc_tip();
            return;
        }
    }
    if (!strcmp(lang_get(d->lang)->id, "asm") && asm_word(d, off, ft, sizeof(ft), &a)) {
        char doc[600];
        if (asm_doc(ft, doc, sizeof(doc))) {
            double x, y;
            app_off_xy(d, a, &x, &y);
            DOC_X = x;
            DOC_Y = y + G.lh - 18;
            snprintf(G.hover_text, sizeof(G.hover_text), "%s\n%s", ft, doc);
            doc_tip();
            return;
        }
    }
    word_at(d, off, &a, &b);
    if (b <= a || b - a > 90 || !is_idc(doc_byte(d, a)) || isdigit(doc_byte(d, a))) { msg("Put the cursor on a name to see its documentation"); return; }
    char w[96], path[1024], title[128];
    doc_read(d, a, b - a, w);
    w[b - a] = 0;
    const ApiEnt *e = api_at(d, a, b);
    const char *id = lang_get(d->lang)->id;
    int cf = !strcmp(id, "c") || !strcmp(id, "cpp") || !strcmp(id, "objc") || !strcmp(id, "cuda") || !strcmp(id, "man");
    man_sdk_init();
    if ((cf || (e && e->ref[0])) && api_man(w, e, path, sizeof(path))) {
        const char *bn = strrchr(path, '/') + 1, *dot = strrchr(bn, '.');
        snprintf(title, sizeof(title), "%.*s(%s)", (int)(dot - bn), bn, dot + 1);
        for (int i = 0; i < G.ndocs; i++)
            if (G.docs[i]->ro && !strcmp(G.docs[i]->name, title)) { switch_doc(i); return; }
        size_t n;
        char *t = api_man_render(path, &n);
        if (t) { open_text_doc(title, t, n); free(t); return; }
    }
    if (e && !strcmp(id, "go") && go_docs(e)) return;
    double x, y;
    app_off_xy(d, a, &x, &y);
    DOC_X = x;
    DOC_Y = y + G.lh - 18;
    DOCD = d;
    snprintf(DOCW, sizeof(DOCW), "%s", w);
    char kd[600];
    if (e) {
        snprintf(G.hover_text, sizeof(G.hover_text), "%s%s%s", e->sig, e->doc[0] ? "\n" : "", e->doc);
        doc_tip();
    } else if (kw_doc(w, kd, sizeof(kd))) {
        snprintf(G.hover_text, sizeof(G.hover_text), "%s\n%s", w, kd);
        doc_tip();
    } else if (dap_active() && run_state() == RS_PAUSED) {
        snprintf(G.hover_word, sizeof(G.hover_word), "%s", w);
        msg("Looking up %s…", w);
        dap_evaluate(G.hover_word, "hover", on_doc_eval, (void *)(uintptr_t)DOC_GEN);
    } else if (lsp_active(d)) {
        msg("Looking up %s…", w);
        lsp_hover(d, a, on_doc_lsp, (void *)(uintptr_t)DOC_GEN);
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 2500 * NSEC_PER_MSEC), dispatch_get_main_queue(), (void *)(uintptr_t)DOC_GEN, doc_timeout);
    } else doc_fallback();
}
static void tip_fire(void *ctx) {
    if ((uint64_t)(uintptr_t)ctx != hover_gen || G.hover_visible || G.drag) return;
    for (int i = G.ntrunc - 1; i >= 0; i--)
        if (in_rect(G.trunc[i].r, G.hover_x, G.hover_y)) {
            snprintf(G.tip_text, sizeof(G.tip_text), "%s", draw_trunc_text(i));
            G.tip_on = 1;
            plat_redraw();
            return;
        }
}
void app_magnify(double x, double y, double m) {
    Doc *d = app_doc();
    x /= UZ;
    y /= UZ;
    if (!d || d->tool != 6 || !in_rect(G.r_edit, x, y)) return;
    cmap_zoom(1 + m, x, y);
    plat_redraw();
}
void app_mouse_moved(double x, double y) {
    x /= UZ;
    y /= UZ;
    Doc *hd = app_doc();
    if (hd && hd->tool == 6 && !G.ov && in_rect(G.r_edit, x, y)) {
        if (cmap_hover(x, y)) plat_redraw();
        return;
    }
    int64_t gh = -1;
    if (hd && in_rect(G.r_gutter, x, y) && !G.ov) {
        int64_t L = (int64_t)floor((y - G.r_text.y + hd->sy) / G.lh);
        if (L >= 0) L = app_row_to_line(hd, L);
        if (L >= 0 && (uint64_t)L <= hd->lf) gh = L;
    }
    if (gh != G.gut_hover) { G.gut_hover = gh; plat_redraw(); }
    if (G.hover_sticky && G.hover_visible) return;
    int64_t mh = G.show_panel && G.panel_tab == PT_MEMORY && !MI.heap && in_rect(G.r_con, x, y) && !G.ov ? mem_hit(x, y) : -1;
    if (mh != G.mem_hover || (mh >= 0 && (fabs(x - G.mem_hx) > 2 || fabs(y - G.mem_hy) > 2))) { G.mem_hover = mh; G.mem_hx = x; G.mem_hy = y; plat_redraw(); }
    if (G.hover_visible && MI.hov.ok && in_rect(G.hover_r, x, y)) return;
    if (fabs(x - G.hover_x) < 3 && fabs(y - G.hover_y) < 3) return;
    G.hover_x = x;
    G.hover_y = y;
    hover_gen++;
    if (G.hover_visible) { G.hover_visible = 0; plat_redraw(); }
    if (G.tip_on) { G.tip_on = 0; plat_redraw(); }
    if (!app_doc() || !in_rect(G.r_text, x, y) || app_doc()->tool) {
        if (G.ntrunc) dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 550 * NSEC_PER_MSEC), dispatch_get_main_queue(), (void *)(uintptr_t)hover_gen, tip_fire);
        return;
    }
    if (dap_active() && run_state() == RS_PAUSED)
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 350 * NSEC_PER_MSEC), dispatch_get_main_queue(),
                         (void *)(uintptr_t)hover_gen, hover_fire);
    else
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC), dispatch_get_main_queue(),
                         (void *)(uintptr_t)hover_gen, hover_fire_edit);
}
static atomic_int wake_pending;
static void wake_cb(void *ctx) {
    (void)ctx;
    atomic_store(&wake_pending, 0);
    app_on_wakeup();
    plat_redraw();
}
void app_post_wakeup(void) {
    if (G.headless) return;
    if (!atomic_exchange(&wake_pending, 1)) dispatch_async_f(dispatch_get_main_queue(), NULL, wake_cb);
}
void app_on_wakeup(void) {
    if (run_state() != RS_IDLE || dap_active()) watchdog_arm();
    proj_pend_take();
    static uint64_t ggen;
    if (git_info()->gen != ggen) {
        ggen = git_info()->gen;
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->path) git_refresh(G.docs[i]->path);
        git_blame_sync();
    }
    if (G.proj && proj_ready(G.proj) && !G.proj_announced) {
        G.proj_announced = 1;
        words_index_project(G.proj);
        char nf[32], nd[32];
        fmt_num(nf, sizeof(nf), G.proj->nfiles);
        fmt_num(nd, sizeof(nd), G.proj->ndirs);
        msg("%s · %s files in %s folders indexed in %.0f ms", G.proj->name, nf, nd, G.proj->scan_ms);
        sync_side_sel();
        if (G.ov == OV_FILE) ov_changed();
    }
    if (G.ov == OV_TOOLS) { int keep = G.ov_sel; ov_changed(); G.ov_sel = PAP_MIN(keep, PAP_MAX(0, G.ov_nres - 1)); }
    dap_pump();
    lsp_pump();
    analyze_take();
    prof_pump();
    {
        static int last_serial = -1;
        int ns = 0;
        DVar *sc = dap_active() && run_state() == RS_PAUSED ? dap_scopes(&ns) : NULL;
        const void *kids = sc && ns ? (const void *)sc[0].kids : NULL;
        static int was_paused;
        int pz = dap_active() && run_state() == RS_PAUSED;
        if (pz && !was_paused) perf_mark(dap_crash()[0] ? 2 : 1);
        was_paused = pz;
        if (kids && dap_scopes_serial() != last_serial) {
            last_serial = dap_scopes_serial();
            if (G.mem_expr[0]) mem_refresh();
            if (G.mem_expr[0] || (G.show_panel && G.panel_tab == PT_MEMORY)) mem_owners();
            mx_stop();
        }
        static int was_active;
        if (dap_active() && !was_active) mx_reset();
        was_active = dap_active();
        if (!dap_active()) last_serial = -1;
    }
    const char *dn = dap_take_note();
    if (dn) msg("%s", dn);
    static uint64_t git_done;
    if (git_info()->done != git_done) {
        git_done = git_info()->done;
        git_after();
        if (git_info()->result[0]) msg("%s", git_info()->result);
    }
    int code;
    if (run_take_exit(&code)) {
        parse_problems();
        if (BUILT[0]) { proj_refresh(BUILT); BUILT[0] = 0; }
        coverage_after_run();
        if (G.leak_run) {
            G.leak_run = 0;
            size_t ln;
            char *lt = con_copy_from(G.run_con_start, &ln);
            prof_parse_leaks(lt);
            free(lt);
            const Prof *pr = prof_get();
            G.show_panel = 1;
            G.panel_tab = PT_PERF;
            G.perf_view = 2;
            if (pr->err[PJ_LEAKS][0]) msg("Leak check: %s", pr->err[PJ_LEAKS]);
            else if (pr->leak_count) msg("Leak check: %d leak%s, %llu bytes never freed", pr->leak_count, pr->leak_count == 1 ? "" : "s", (unsigned long long)pr->leak_bytes);
            else msg("Leak check: no leaks");
        }
        if (G.pending_dap) {
            G.pending_dap = 0;
            if (code == 0) launch_dap(G.pend_prog, G.pend_cwd);
            else { msg("Build failed (exit %d) — the debugger was not started", code); if (G.ncprob) { G.panel_tab = PT_PROBLEMS; } }
        }
    }
    if (G.rerun && run_state() == RS_IDLE && !G.pending_dap) { G.rerun = 0; do_run(G.rerun_debug); }
    if (dap_active() && strcmp(dap_crash(), G.crash) && dap_crash()[0]) {
        snprintf(G.crash, sizeof(G.crash), "%s", dap_crash());
        msg("Crashed: %s", G.crash);
    }
    char f[1024];
    int line;
    int col = -1;
    if (run_take_location(f, sizeof(f), &line, &col)) {
        jump_to_location(f, line, col);
        if (dap_active()) {
            if (G.temp_bp_doc) { Doc *t = G.temp_bp_doc; G.temp_bp_doc = NULL; bp_sync_debugger(t); }
            if (G.panel_tab == PT_CONSOLE) G.panel_tab = PT_DEBUG;
            G.show_panel = 1;
        }
    }
}
static int proc_limit(void) {
    RunCfg *rc = rc_cur();
    return rc && rc->maxproc > 0 ? rc->maxproc : 256;
}
int WD_ON, WD_TICK, HK_ACTIVE, GW_PENDING;
dispatch_source_t HK_T, GW[3];
static void watchdog(void *ctx) {
    int live = run_state() != RS_IDLE || dap_active();
    if (run_state() != RS_IDLE) {
        int lim = proc_limit(), n = run_track(), cap = run_proc_cap();
        if (n >= lim - 8 || (cap > 0 && n >= lim / 2 && reap_user_procs() >= cap - 8)) {
            G.bomb = n;
            stop_all();
            msg("Stopped: the program started %d processes — a fork bomb? Limit %d (Run Configurations → Process limit)", n, lim);
            con_note("\x1b[1;31m", "\n[Stopped by Rosetta Stoned: %d processes — the limit for one run is %d. Fork bomb protection]\n", n, lim);
        }
    }
    if (++WD_TICK % 3 == 0 || !live) {
        int root = dap_active() ? dap_adapter_pid() : run_pid(), was = perf_get()->alive;
        if (root || was) perf_sample(root);
        if ((root || was) && G.show_panel && G.panel_tab == PT_PERF) plat_redraw();
    }
    if (!live) { WD_ON = 0; return; }
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ctx, watchdog);
}
static void watchdog_arm(void) {
    if (WD_ON) return;
    WD_ON = 1;
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, watchdog);
}
static void housekeeping(void *ctx) {
    (void)ctx;
    watch_sync_project();
    git_dir_sync();
    git_poll();
    git_watch_sync();
}
void app_set_active(int on) {
    if (!HK_T) {
        HK_T = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        if (!HK_T) return;
        dispatch_source_set_timer(HK_T, dispatch_time(DISPATCH_TIME_NOW, 10 * (int64_t)NSEC_PER_SEC), 10 * NSEC_PER_SEC, 5 * NSEC_PER_SEC);
        dispatch_source_set_event_handler_f(HK_T, housekeeping);
    }
    if (on) housekeeping(NULL);
    if (on == HK_ACTIVE) return;
    HK_ACTIVE = on;
    if (on) dispatch_resume(HK_T);
    else dispatch_suspend(HK_T);
}
void app_init(void) {
    if (!G.mem_ncol) mem_cols_default();
    G.prob_sel = -1;
    G.mem_cols = 16;
    G.mem_unit = 1;
    G.mem_sel = G.mem_sel0 = -1;
    G.watch_edit = -1;
    G.watch_sel = -1;
    order_reset(G.tab_order, PT_COUNT);
    order_reset(G.tool_order, TI_COUNT);
    tool_place(G.tool_order, 1, 1);
    order_reset(G.phdr_order, 2);
    order_reset(G.status_order, ST_COUNT);
    order_reset(G.git_order, 5);
    order_reset(G.card_order, 6);
    G.cur = -1;
    G.npane = 1;
    G.split_frac = 0.5;
    G.show_side = 1;
    G.side_w = 230;
    G.panel_h = 240;
    G.panel_w = 520;
    G.side_sel = -1;
    G.dbg_line = -1;
    G.gut_hover = -1;
    G.key_rec = -1;
    G.font_size = 12;
    G.ui_zoom = 1;
    keys_load();
    ui_fonts_init(G.font_size);
    G.va_count = 10;
    signal(SIGPIPE, SIG_IGN);
    lldb_set_handler(lldb_line);
    app_set_active(1);
}
void app_dirty_add(double x, double y, double w, double h) {
    x /= UZ;
    y /= UZ;
    w /= UZ;
    h /= UZ;
    if (G.ndirty < (int)PAP_COUNTOF(G.dirty)) G.dirty[G.ndirty++] = rect(x, y, w, h);
    else { G.dirty[0] = rect(0, 0, G.w, G.h); G.ndirty = 1; }
}
static void redraw_edit(void) {
    Doc *d = app_doc();
    int mod = d ? doc_modified(d) : 0;
    if (!d || mod != G.last_modified || G.comp_open || G.hover_visible || G.ov || G.sig_open) {
        G.last_modified = mod;
        plat_redraw();
        return;
    }
    app_layout();
    double y0 = G.r_edit.y, y1 = G.r_status.y + G.r_status.h;
    plat_redraw_rect(G.r_edit.x, y0, G.r_edit.w, G.r_edit.h);
    if (G.npane > 1 && G.pane[1 - G.fpane].doc == d) { PRect o = G.pane[1 - G.fpane].r; plat_redraw_rect(o.x, o.y, o.w, o.h); }
    plat_redraw_rect(0, G.r_status.y, G.w, y1 - G.r_status.y);
}
void app_draw(CGContextRef c) {
    app_layout();
    Doc *d = app_doc();
    if (d) clamp_scroll(d);
    CGContextSaveGState(c);
    CGContextScaleCTM(c, UZ, UZ);
    draw_all(c);
    CGContextRestoreGState(c);
}
void app_demo_state(void) {
    Doc *d = app_doc();
    if (d) {
        uint64_t L = PAP_MIN((uint64_t)6, d->lf);
        bp_toggle(d, (int64_t)PAP_MIN((uint64_t)3, d->lf));
        d->cur = doc_line_start(d, L) + 4;
        d->anchor = doc_line_start(d, L);
        G.dbg_doc = d;
        G.dbg_col = -1;
        G.dbg_line = (int64_t)PAP_MIN((uint64_t)9, d->lf);
    }
    con_printf("$ cc -g -O0 -Wall -o rosetta-build/main main.c -lm && rosetta-build/main\n");
    con_printf("hello from Rosetta Stoned\nsum = 285\nmain.c:12:5: warning: unused variable 'k'\n");
    con_printf("\n[Process exited with code 0 · 0.21 s]\n");
    G.show_panel = 1;
}
