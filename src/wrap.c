#include "wrap.h"
#include "app.h"
#include <dispatch/dispatch.h>
int wrap_breaks(const char *s, int n, int W, int *brk, int cap, int *ind_out) {
    if (W < 8) W = 8;
    int64_t ind = 0;
    int i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) { ind = s[i] == '\t' ? (ind / TABW + 1) * TABW : ind + 1; i++; }
    int m = i;
    while (m < n && m - i < 4 && s[m] >= '0' && s[m] <= '9') m++;
    if (m > i && m < n && (s[m] == '.' || s[m] == ')')) m++;
    else if (m == i && m < n && (s[m] == '-' || s[m] == '*' || s[m] == '+' || s[m] == '>')) m++;
    if (m > i && m + 1 < n && s[m] == ' ') ind += m + 1 - i;
    if (ind > W / 2) ind = 0;
    if (ind_out) *ind_out = (int)ind;
    int rows = 1;
    if (brk) brk[0] = 0;
    int rs = 0, bo = -1;
    int64_t rc = 0, bc = 0, col = 0;
    int64_t avail = W;
    for (i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) == 0x80 || c == '\r') { i++; continue; }
        if (c == ' ' || c == '\t') {
            col = c == '\t' ? (col / TABW + 1) * TABW : col + 1;
            i++;
            bo = i;
            bc = col;
            continue;
        }
        if (col + 1 - rc > avail && i > rs) {
            if (brk && rows + 1 >= cap) break;
            int nb = bo > rs ? bo : i;
            int64_t nc = bo > rs ? bc : col;
            if (brk) brk[rows] = nb;
            rows++;
            rs = nb;
            rc = nc;
            bo = -1;
            avail = W - ind;
            continue;
        }
        col++;
        i++;
    }
    if (brk) brk[rows] = n;
    return rows;
}
typedef struct { int64_t *l; int32_t *x; int n, cap; } WList;
static void wl_push(WList *o, int64_t L, int32_t x) {
    if (o->n + 1 > o->cap) {
        o->cap = o->cap ? o->cap * 2 : 64;
        o->l = xrealloc(o->l, (size_t)o->cap * sizeof(int64_t));
        o->x = xrealloc(o->x, (size_t)o->cap * sizeof(int32_t));
    }
    o->l[o->n] = L;
    o->x[o->n++] = x;
}
static int line_rows(const char *s, size_t len, int W) {
    if (len <= (size_t)W && !memchr(s, '\t', len)) return 1;
    if (len * TABW <= (size_t)W) return 1;
    return wrap_breaks(s, (int)PAP_MIN(len, (size_t)LINE_CAP), W, NULL, 0, NULL);
}
#define BLK (1u << 20)
static void scan_lines(Doc *d, int W, uint64_t La, uint64_t Lb, WList *o) {
    if (Lb > d->lf + 1) Lb = d->lf + 1;
    if (La >= Lb) return;
    uint64_t p = doc_line_start(d, La), end = Lb > d->lf ? d->len : doc_line_start(d, Lb);
    char *buf = xmalloc(BLK);
    uint64_t L = La;
    while (L < Lb) {
        uint64_t k = PAP_MIN((uint64_t)BLK, end - p);
        if (!k) break;
        doc_read(d, p, k, buf);
        size_t i = 0;
        int progressed = 0;
        while (L < Lb && i < k) {
            const char *nl = memchr(buf + i, '\n', k - i);
            size_t le;
            if (nl) le = (size_t)(nl - buf);
            else if (p + k >= end) le = k;
            else break;
            int r = line_rows(buf + i, le - i, W);
            if (r > 1) wl_push(o, (int64_t)L, r - 1);
            L++;
            progressed = 1;
            i = le + 1;
        }
        if (!progressed) {
            uint64_t le = doc_line_end(d, L);
            uint64_t n = doc_read(d, p, PAP_MIN(le - p, (uint64_t)LINE_CAP), buf);
            int r = line_rows(buf, n, W);
            if (r > 1) wl_push(o, (int64_t)L, r - 1);
            L++;
            p = le + 1;
            continue;
        }
        p += PAP_MIN(i, k);
    }
    free(buf);
}
typedef struct { Doc *d; int W; uint64_t nl; WList out[64]; } Job;
static void scan_chunk(void *arg, size_t ci) {
    Job *j = arg;
    uint64_t per = (j->nl + 63) / 64;
    scan_lines(j->d, j->W, ci * per, PAP_MIN((ci + 1) * per, j->nl), &j->out[ci]);
}
static void rebuild_sums(Doc *d, int from) {
    if (d->nw + 1 > d->capws) {
        d->capws = d->nw + 1 + 64;
        d->wsum = xrealloc(d->wsum, (size_t)d->capws * sizeof(int64_t));
    }
    if (from <= 0) { d->wsum[0] = 0; from = 0; }
    for (int i = from; i < d->nw; i++) d->wsum[i + 1] = d->wsum[i] + d->wx[i];
}
void wrap_build(Doc *d, int W) {
    d->nw = 0;
    d->wrap_cols = W;
    uint64_t nl = d->lf + 1;
    WList all = { d->wl, d->wx, 0, d->capw };
    if (d->len < (8u << 20)) {
        scan_lines(d, W, 0, nl, &all);
    } else {
        Job *j = xcalloc(1, sizeof(Job));
        j->d = d;
        j->W = W;
        j->nl = nl;
        dispatch_apply_f(64, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), j, scan_chunk);
        for (int c = 0; c < 64; c++) {
            for (int q = 0; q < j->out[c].n; q++) wl_push(&all, j->out[c].l[q], j->out[c].x[q]);
            free(j->out[c].l);
            free(j->out[c].x);
        }
        free(j);
    }
    d->wl = all.l;
    d->wx = all.x;
    d->nw = all.n;
    d->capw = all.cap;
    rebuild_sums(d, 0);
}
static int lower(Doc *d, int64_t L) {
    int lo = 0, hi = d->nw;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (d->wl[mid] < L) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
void wrap_edit(Doc *d, int64_t L0, int64_t old_last, int64_t new_last) {
    if (!d->wrap || !d->wrap_cols) return;
    int a = lower(d, L0), b = lower(d, old_last + 1);
    WList fresh = { 0 };
    scan_lines(d, d->wrap_cols, (uint64_t)L0, (uint64_t)new_last + 1, &fresh);
    int64_t delta = new_last - old_last;
    int tail = d->nw - b, nn = a + fresh.n + tail;
    if (nn > d->capw) {
        d->capw = nn + 64;
        d->wl = xrealloc(d->wl, (size_t)d->capw * sizeof(int64_t));
        d->wx = xrealloc(d->wx, (size_t)d->capw * sizeof(int32_t));
    }
    if (tail && fresh.n != b - a) {
        memmove(d->wl + a + fresh.n, d->wl + b, (size_t)tail * sizeof(int64_t));
        memmove(d->wx + a + fresh.n, d->wx + b, (size_t)tail * sizeof(int32_t));
    }
    if (fresh.n) {
        memcpy(d->wl + a, fresh.l, (size_t)fresh.n * sizeof(int64_t));
        memcpy(d->wx + a, fresh.x, (size_t)fresh.n * sizeof(int32_t));
    }
    if (delta) for (int i = a + fresh.n; i < nn; i++) d->wl[i] += delta;
    d->nw = nn;
    free(fresh.l);
    free(fresh.x);
    rebuild_sums(d, a);
}
int64_t wrap_before(Doc *d, int64_t L) {
    if (!d->wrap || !d->wrap_cols || !d->nw) return 0;
    return d->wsum[lower(d, L)];
}
int wrap_extra(Doc *d, int64_t L) {
    if (!d->wrap || !d->wrap_cols || !d->nw) return 0;
    int i = lower(d, L);
    return i < d->nw && d->wl[i] == L ? d->wx[i] : 0;
}
