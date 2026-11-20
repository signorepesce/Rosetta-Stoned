#include "diff.h"
#define D_CAP 2000
void dtext_set(DText *d, char *t, size_t n) {
    free(d->t);
    free(d->off);
    d->t = t;
    d->n = n;
    d->nl = 0;
    for (size_t i = 0; i < n; i++) d->nl += t[i] == '\n';
    d->nl += n && t[n - 1] != '\n';
    d->off = xmalloc(((size_t)d->nl + 1) * sizeof(uint32_t));
    int k = 0;
    for (size_t i = 0; i < n && k < d->nl; i++) if (!i || t[i - 1] == '\n') d->off[k++] = (uint32_t)i;
    d->off[d->nl] = (uint32_t)n;
}
size_t dtext_line(const DText *d, int i, const char **s) {
    size_t n = d->off[i + 1] - d->off[i];
    *s = d->t + d->off[i];
    return n && (*s)[n - 1] == '\n' ? n - 1 : n;
}
static uint64_t *hashes(const DText *d) {
    uint64_t *h = xcalloc((size_t)PAP_MAX(d->nl, 0) + 1, sizeof(uint64_t));
    for (int i = 0; i < d->nl; i++) {
        const char *s;
        size_t n = dtext_line(d, i, &s);
        uint64_t v = 1469598103934665603ull ^ n;
        for (size_t k = 0; k < n; k++) v = (v ^ (uint8_t)s[k]) * 1099511628211ull;
        h[i] = v;
    }
    return h;
}
typedef struct { const DText *a, *b; const uint64_t *ha, *hb; } Pair;
static int same(const Pair *p, int i, int j) {
    const char *x, *y;
    if (p->ha[i] != p->hb[j]) return 0;
    size_t n = dtext_line(p->a, i, &x);
    return n == dtext_line(p->b, j, &y) && !memcmp(x, y, n);
}
static int step(const int *v, int k, int d) { return k == -d || (k != d && v[k - 1] < v[k + 1]) ? k + 1 : k - 1; }
static void mark(const Pair *p, int at, int n, int m, uint8_t *ma, uint8_t *mb) {
    int max = PAP_MIN(n + m, D_CAP), *row = xcalloc((size_t)max * 2 + 3, sizeof(int)), *v = row + max + 1, *tr = NULL, done = -1;
    size_t cap = 0;
    for (int d = 0; d <= max && done < 0; d++) {
        size_t base = (size_t)d * (size_t)d, need = base + (size_t)d * 2 + 1;
        if (need > cap) { cap = need * 2; tr = xrealloc(tr, cap * sizeof(int)); }
        memcpy(tr + base, v - d, ((size_t)d * 2 + 1) * sizeof(int));
        for (int k = -d; k <= d && done < 0; k += 2) {
            int q = d ? step(v, k, d) : 0, x = !d ? 0 : q > k ? v[q] : v[q] + 1, y = x - k;
            while (x < n && y < m && same(p, at + x, at + y)) { x++; y++; }
            v[k] = x;
            if (x >= n && y >= m) done = d;
        }
    }
    int x = n, y = m;
    for (int d = done; d > 0; d--) {
        const int *w = tr + (size_t)d * (size_t)d + d;
        int k = x - y, q = step(w, k, d), px = w[q], py = px - q;
        while (x > px && y > py) { x--; y--; ma[at + x] = mb[at + y] = 1; }
        x = px;
        y = py;
    }
    while (done >= 0 && x > 0 && y > 0) { x--; y--; ma[at + x] = mb[at + y] = 1; }
    free(row);
    free(tr);
}
int diff_texts(const DText *a, const DText *b, DHunk **out) {
    Pair p = { a, b, hashes(a), hashes(b) };
    uint8_t *ma = xcalloc((size_t)a->nl + 1, 1), *mb = xcalloc((size_t)b->nl + 1, 1);
    int pre = 0, suf = 0, lo = PAP_MIN(a->nl, b->nl), n = 0, cap = 0;
    while (pre < lo && same(&p, pre, pre)) { ma[pre] = mb[pre] = 1; pre++; }
    while (suf < lo - pre && same(&p, a->nl - 1 - suf, b->nl - 1 - suf)) { suf++; ma[a->nl - suf] = mb[b->nl - suf] = 1; }
    if (a->nl - pre - suf > 0 && b->nl - pre - suf > 0) mark(&p, pre, a->nl - pre - suf, b->nl - pre - suf, ma, mb);
    DHunk *h = NULL;
    for (int i = 0, j = 0; i < a->nl || j < b->nl;) {
        if (i < a->nl && j < b->nl && ma[i] && mb[j]) { i++; j++; continue; }
        DHunk k = { i, i, j, j };
        while (k.a1 < a->nl && !ma[k.a1]) k.a1++;
        while (k.b1 < b->nl && !mb[k.b1]) k.b1++;
        PAP_GROW(h, cap, n + 1);
        h[n++] = k;
        i = k.a1;
        j = k.b1;
    }
    free(ma);
    free(mb);
    free((void *)(uintptr_t)p.ha);
    free((void *)(uintptr_t)p.hb);
    *out = h;
    return n;
}
