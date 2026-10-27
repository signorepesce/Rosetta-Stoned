#include "textbuf.h"
#include <stdatomic.h>
#include <stdint.h>
#include "lexer.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <dispatch/dispatch.h>
#include <CoreFoundation/CoreFoundation.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#define UNDO_MAX 2000
static uint64_t g_gen = 1;
static uint64_t next_gen(void) { return ++g_gen; }
uint64_t pap_count_nl(const char *p, uint64_t n) {
    const uint8_t *s = (const uint8_t *)p;
    uint64_t c = 0, i = 0;
#if defined(__ARM_NEON)
    const uint8x16_t nlv = vdupq_n_u8('\n');
    while (i + 64 <= n) {
        uint8x16_t acc = vdupq_n_u8(0);
        int blocks = 0;
        while (i + 64 <= n && blocks < 63) {
            acc = vsubq_u8(acc, vceqq_u8(vld1q_u8(s + i), nlv));
            acc = vsubq_u8(acc, vceqq_u8(vld1q_u8(s + i + 16), nlv));
            acc = vsubq_u8(acc, vceqq_u8(vld1q_u8(s + i + 32), nlv));
            acc = vsubq_u8(acc, vceqq_u8(vld1q_u8(s + i + 48), nlv));
            i += 64;
            blocks++;
        }
        c += vaddlvq_u8(acc);
    }
#endif
    for (; i < n; i++) c += (s[i] == '\n');
    return c;
}
static inline unsigned nl64(const uint8_t *s) {
#if defined(__ARM_NEON)
    const uint8x16_t nlv = vdupq_n_u8('\n');
    uint8x16_t a = vsubq_u8(vdupq_n_u8(0), vceqq_u8(vld1q_u8(s), nlv));
    a = vsubq_u8(a, vceqq_u8(vld1q_u8(s + 16), nlv));
    a = vsubq_u8(a, vceqq_u8(vld1q_u8(s + 32), nlv));
    a = vsubq_u8(a, vceqq_u8(vld1q_u8(s + 48), nlv));
    return vaddvq_u8(a);
#else
    unsigned c = 0;
    for (int k = 0; k < 64; k++) c += (s[k] == '\n');
    return c;
#endif
}
static void store_init_index(Store *s) {
    s->capck = 16;
    s->ck = xmalloc(s->capck * sizeof(uint64_t));
    s->ck[0] = 0;
    s->nck = 1;
    s->nl = 0;
}
static void store_push_ck(Store *s, uint64_t pos) {
    PAP_GROW(s->ck, s->capck, s->nck + 1);
    s->ck[s->nck++] = pos;
}
typedef struct {
    const uint8_t *data;
    uint64_t len, chunk;
    uint64_t *counts;
    uint64_t *ck;
} IdxJob;
static void job_count(void *ctx, size_t i) {
    IdxJob *j = ctx;
    uint64_t a = (uint64_t)i * j->chunk;
    uint64_t b = PAP_MIN(a + j->chunk, j->len);
    j->counts[i] = a < b ? pap_count_nl((const char *)j->data + a, b - a) : 0;
}
static void job_fill(void *ctx, size_t i) {
    IdxJob *j = ctx;
    uint64_t a = (uint64_t)i * j->chunk;
    uint64_t b = PAP_MIN(a + j->chunk, j->len);
    uint64_t n = j->counts[i];
    const uint8_t *s = j->data;
    uint64_t *ck = j->ck;
    uint64_t p = a;
    while (p + 64 <= b) {
        unsigned c = nl64(s + p);
        if ((n & (LI_STEP - 1)) + c >= LI_STEP) {
            for (uint64_t k = p; k < p + 64; k++)
                if (s[k] == '\n' && !(++n & (LI_STEP - 1))) ck[n >> LI_SHIFT] = k + 1;
        } else {
            n += c;
        }
        p += 64;
    }
    for (; p < b; p++)
        if (s[p] == '\n' && !(++n & (LI_STEP - 1))) ck[n >> LI_SHIFT] = p + 1;
}
static void store_build_index(Store *s) {
    uint64_t len = s->len;
    if (len == 0) { store_init_index(s); return; }
    int ncpu = 1;
    size_t sz = sizeof(ncpu);
    sysctlbyname("hw.activecpu", &ncpu, &sz, NULL, 0);
    if (ncpu < 1) ncpu = 1;
    uint64_t nchunks = 1;
    if (len > (4ull << 20)) nchunks = PAP_MIN((uint64_t)ncpu * 4, len >> 20);
    if (nchunks < 1) nchunks = 1;
    uint64_t chunk = (len + nchunks - 1) / nchunks;
    chunk = (chunk + 63) & ~63ull;
    nchunks = (len + chunk - 1) / chunk;
    IdxJob j = { (const uint8_t *)s->data, len, chunk, xcalloc(nchunks, sizeof(uint64_t)), NULL };
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
    if (nchunks > 1) dispatch_apply_f(nchunks, q, &j, job_count);
    else job_count(&j, 0);
    uint64_t total = 0;
    for (uint64_t i = 0; i < nchunks; i++) {
        uint64_t c = j.counts[i];
        j.counts[i] = total;
        total += c;
    }
    s->nl = total;
    s->nck = (total >> LI_SHIFT) + 1;
    s->capck = s->nck;
    s->ck = xmalloc(s->capck * sizeof(uint64_t));
    s->ck[0] = 0;
    j.ck = s->ck;
    if (nchunks > 1) dispatch_apply_f(nchunks, q, &j, job_fill);
    else job_fill(&j, 0);
    free(j.counts);
}
static uint64_t store_append(Store *s, const char *src, uint64_t n) {
    if (s->len + n > s->cap) {
        uint64_t nc = s->cap ? s->cap : 65536;
        while (nc < s->len + n) nc *= 2;
        s->data = xrealloc(s->data, nc);
        s->cap = nc;
    }
    memcpy(s->data + s->len, src, n);
    uint64_t before = s->nl;
    const char *p = s->data + s->len, *end = p + n;
    while (p < end) {
        const char *q = memchr(p, '\n', (size_t)(end - p));
        if (!q) break;
        s->nl++;
        if (!(s->nl & (LI_STEP - 1))) store_push_ck(s, (uint64_t)(q - s->data) + 1);
        p = q + 1;
    }
    s->len += n;
    return s->nl - before;
}
static uint64_t store_line_start(const Store *s, uint64_t j) {
    uint64_t p = s->ck[j >> LI_SHIFT];
    uint32_t r = (uint32_t)(j & (LI_STEP - 1));
    while (r--) {
        const char *q = memchr(s->data + p, '\n', (size_t)(s->len - p));
        p = (uint64_t)(q - s->data) + 1;
    }
    return p;
}
static uint64_t store_nl_before(const Store *s, uint64_t off) {
    uint64_t lo = 0, hi = s->nck - 1;
    while (lo < hi) {
        uint64_t mid = (lo + hi + 1) >> 1;
        if (s->ck[mid] <= off) lo = mid;
        else hi = mid - 1;
    }
    uint64_t n = lo << LI_SHIFT, p = s->ck[lo];
    while (p < off) {
        const char *q = memchr(s->data + p, '\n', (size_t)(off - p));
        if (!q) break;
        n++;
        p = (uint64_t)(q - s->data) + 1;
    }
    return n;
}
static void store_free(Store *s) {
    if (s->data) {
        if (s->mapped) munmap(s->data, s->len);
        else free(s->data);
    }
    free(s->ck);
    memset(s, 0, sizeof(*s));
}
static Piece mkpiece(Doc *d, int s, uint64_t off, uint64_t len) {
    Piece p;
    p.s = (uint8_t)s;
    p.off = off;
    p.len = len;
    uint64_t nb = store_nl_before(&d->st[s], off);
    p.lf = store_nl_before(&d->st[s], off + len) - nb;
    return p;
}
static void doc_rebuild(Doc *d) {
    if (d->npc + 1 > d->capcum) {
        uint32_t nc = d->capcum ? d->capcum : 16;
        while (nc < d->npc + 1) nc *= 2;
        d->cumlen = xrealloc(d->cumlen, nc * sizeof(uint64_t));
        d->cumlf = xrealloc(d->cumlf, nc * sizeof(uint64_t));
        d->capcum = nc;
    }
    d->cumlen[0] = 0;
    d->cumlf[0] = 0;
    for (uint32_t i = 0; i < d->npc; i++) {
        d->cumlen[i + 1] = d->cumlen[i] + d->pc[i].len;
        d->cumlf[i + 1] = d->cumlf[i] + d->pc[i].lf;
    }
    d->len = d->cumlen[d->npc];
    d->lf = d->cumlf[d->npc];
}
static void pieces_replace(Doc *d, uint32_t at, uint32_t nrem, const Piece *add, uint32_t nadd) {
    uint32_t nn = d->npc - nrem + nadd;
    PAP_GROW(d->pc, d->cappc, nn);
    memmove(d->pc + at + nadd, d->pc + at + nrem, (d->npc - at - nrem) * sizeof(Piece));
    if (nadd) memcpy(d->pc + at, add, nadd * sizeof(Piece));
    d->npc = nn;
}
static uint32_t piece_at(const Doc *d, uint64_t off) {
    uint32_t lo = 0, hi = d->npc - 1;
    while (lo < hi) {
        uint32_t mid = (lo + hi + 1) >> 1;
        if (d->cumlen[mid] <= off) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}
static inline uint64_t piece_nb(Doc *d, const Piece *p) {
    return store_nl_before(&d->st[p->s], p->off);
}
uint64_t doc_line_start(Doc *d, uint64_t L) {
    if (L == 0) return 0;
    if (L > d->lf) return d->len;
    uint32_t lo = 0, hi = d->npc - 1;
    while (lo < hi) {
        uint32_t mid = (lo + hi) >> 1;
        if (d->cumlf[mid + 1] >= L) hi = mid;
        else lo = mid + 1;
    }
    Piece *p = &d->pc[lo];
    Store *s = &d->st[p->s];
    uint64_t k = L - d->cumlf[lo];
    uint64_t pos = store_line_start(s, piece_nb(d, p) + k);
    return d->cumlen[lo] + (pos - p->off);
}
uint64_t doc_line_end(Doc *d, uint64_t L) {
    if (L >= d->lf) return d->len;
    return doc_line_start(d, L + 1) - 1;
}
uint64_t doc_line_of(Doc *d, uint64_t off) {
    if (off >= d->len) return d->lf;
    uint32_t i = piece_at(d, off);
    Piece *p = &d->pc[i];
    Store *s = &d->st[p->s];
    uint64_t rel = off - d->cumlen[i];
    if (rel < 4096) return d->cumlf[i] + pap_count_nl(s->data + p->off, rel);
    return d->cumlf[i] + (store_nl_before(s, p->off + rel) - piece_nb(d, p));
}
uint64_t doc_read(Doc *d, uint64_t off, uint64_t n, char *dst) {
    if (off >= d->len || !n) return 0;
    if (n > d->len - off) n = d->len - off;
    uint32_t i = piece_at(d, off);
    uint64_t done = 0;
    while (done < n && i < d->npc) {
        Piece *p = &d->pc[i];
        uint64_t rel = off + done - d->cumlen[i];
        uint64_t take = PAP_MIN(p->len - rel, n - done);
        memcpy(dst + done, d->st[p->s].data + p->off + rel, take);
        done += take;
        i++;
    }
    return done;
}
int doc_byte(Doc *d, uint64_t off) {
    if (off >= d->len) return -1;
    uint32_t i = piece_at(d, off);
    Piece *p = &d->pc[i];
    return (unsigned char)d->st[p->s].data[p->off + (off - d->cumlen[i])];
}
char *doc_text(Doc *d, uint64_t a, uint64_t b) {
    if (b > d->len) b = d->len;
    if (a > b) a = b;
    char *s = xmalloc(b - a + 1);
    doc_read(d, a, b - a, s);
    s[b - a] = 0;
    return s;
}
void doc_insert(Doc *d, uint64_t off, const char *s, uint64_t n) {
    if (!n) return;
    if (off > d->len) off = d->len;
    Store *a = &d->st[1];
    uint64_t aoff = a->len;
    uint64_t lf = store_append(a, s, n);
    Piece np = { 1, aoff, n, lf };
    if (d->npc == 0) {
        pieces_replace(d, 0, 0, &np, 1);
    } else if (off == d->len) {
        Piece *last = &d->pc[d->npc - 1];
        if (last->s == 1 && last->off + last->len == aoff) { last->len += n; last->lf += lf; }
        else pieces_replace(d, d->npc, 0, &np, 1);
    } else {
        uint32_t i = piece_at(d, off);
        uint64_t rel = off - d->cumlen[i];
        if (rel == 0) {
            Piece *pv = i > 0 ? &d->pc[i - 1] : NULL;
            if (pv && pv->s == 1 && pv->off + pv->len == aoff) { pv->len += n; pv->lf += lf; }
            else pieces_replace(d, i, 0, &np, 1);
        } else {
            Piece old = d->pc[i];
            Piece two[3];
            two[0] = mkpiece(d, old.s, old.off, rel);
            two[1] = np;
            two[2] = old;
            two[2].off += rel;
            two[2].len -= rel;
            two[2].lf = old.lf - two[0].lf;
            pieces_replace(d, i, 1, two, 3);
        }
    }
    doc_rebuild(d);
    d->gen = next_gen();
}
void doc_delete(Doc *d, uint64_t off, uint64_t n) {
    if (off >= d->len || !n) return;
    if (n > d->len - off) n = d->len - off;
    uint64_t end = off + n;
    uint32_t i0 = piece_at(d, off), i1 = piece_at(d, end - 1);
    Piece keep[2];
    uint32_t nk = 0;
    if (off > d->cumlen[i0]) {
        Piece p = d->pc[i0];
        keep[nk++] = mkpiece(d, p.s, p.off, off - d->cumlen[i0]);
    }
    if (end < d->cumlen[i1 + 1]) {
        Piece p = d->pc[i1];
        uint64_t rel = end - d->cumlen[i1];
        keep[nk++] = mkpiece(d, p.s, p.off + rel, p.len - rel);
    }
    pieces_replace(d, i0, i1 - i0 + 1, keep, nk);
    doc_rebuild(d);
    d->gen = next_gen();
}
static Snapshot snap_take(Doc *d) {
    Snapshot s;
    s.n = d->npc;
    s.pc = xmalloc((s.n ? s.n : 1) * sizeof(Piece));
    memcpy(s.pc, d->pc, s.n * sizeof(Piece));
    s.cur = d->cur;
    s.anchor = d->anchor;
    s.gen = d->gen;
    return s;
}
static void snap_restore(Doc *d, const Snapshot *s) {
    PAP_GROW(d->pc, d->cappc, s->n);
    memcpy(d->pc, s->pc, s->n * sizeof(Piece));
    d->npc = s->n;
    doc_rebuild(d);
    d->cur = PAP_MIN(s->cur, d->len);
    d->anchor = PAP_MIN(s->anchor, d->len);
    d->gen = s->gen;
}
static void snaps_clear(Snapshot *v, int *n) {
    for (int i = 0; i < *n; i++) free(v[i].pc);
    *n = 0;
}
void doc_push_undo(Doc *d) {
    if (d->nundo >= UNDO_MAX) {
        free(d->undo[0].pc);
        memmove(d->undo, d->undo + 1, (size_t)(d->nundo - 1) * sizeof(Snapshot));
        d->nundo--;
    }
    PAP_GROW(d->undo, d->capundo, d->nundo + 1);
    d->undo[d->nundo++] = snap_take(d);
    snaps_clear(d->redo, &d->nredo);
}
int doc_undo(Doc *d) {
    if (!d->nundo) return 0;
    PAP_GROW(d->redo, d->capredo, d->nredo + 1);
    d->redo[d->nredo++] = snap_take(d);
    Snapshot s = d->undo[--d->nundo];
    snap_restore(d, &s);
    free(s.pc);
    d->coalesce = 0;
    return 1;
}
int doc_redo(Doc *d) {
    if (!d->nredo) return 0;
    PAP_GROW(d->undo, d->capundo, d->nundo + 1);
    d->undo[d->nundo++] = snap_take(d);
    Snapshot s = d->redo[--d->nredo];
    snap_restore(d, &s);
    free(s.pc);
    d->coalesce = 0;
    return 1;
}
static int detect_tabs(Doc *d) {
    char buf[65536];
    uint64_t n = doc_read(d, 0, sizeof(buf), buf);
    int tabs = 0, spaces = 0, bol = 1;
    for (uint64_t i = 0; i < n; i++) {
        if (bol) {
            if (buf[i] == '\t') tabs++;
            else if (buf[i] == ' ' && i + 1 < n && buf[i + 1] == ' ') spaces++;
        }
        bol = (buf[i] == '\n');
    }
    return tabs > spaces;
}
static const char *base_name(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}
static void doc_finish_open(Doc *d) {
    store_init_index(&d->st[1]);
    if (d->st[0].len) {
        Piece p = { 0, 0, d->st[0].len, d->st[0].nl };
        pieces_replace(d, 0, 0, &p, 1);
    }
    doc_rebuild(d);
    char head[512];
    uint64_t hn = doc_read(d, 0, sizeof(head), head);
    d->lang = lang_detect(d->name, head, hn);
    d->use_tabs = detect_tabs(d);
    d->gen = d->saved_gen = next_gen();
}
static uint32_t to_utf8(char **buf, uint64_t *n, int *bom);
static uint32_t FORCE = ENC_AUTO;
Doc *doc_open_enc(const char *path, uint32_t enc, char *err, size_t errlen) {
    FORCE = enc;
    Doc *d = doc_open(path, err, errlen);
    FORCE = ENC_AUTO;
    if (d && enc != ENC_AUTO) d->enc_forced = 1;
    return d;
}
Doc *doc_open(const char *path, char *err, size_t errlen) {
    double t0 = now_ms();
    char real[PATH_MAX];
    if (!realpath(path, real)) { snprintf(err, errlen, "%s: %s", path, strerror(errno)); return NULL; }
    int fd = open(real, O_RDONLY);
    if (fd < 0) { snprintf(err, errlen, "%s: %s", real, strerror(errno)); return NULL; }
    struct stat st;
    if (fstat(fd, &st) != 0 || S_ISDIR(st.st_mode)) {
        snprintf(err, errlen, "%s: not a regular file", real);
        close(fd);
        return NULL;
    }
    Doc *d = xcalloc(1, sizeof(Doc));
    d->path = xstrdup(real);
    d->name = xstrdup(base_name(real));
    uint64_t len = (uint64_t)st.st_size;
    if (len && len < PAP_READ_LIMIT) {
        char *buf = malloc(len);
        uint64_t got = 0;
        while (buf && got < len) {
            ssize_t r = read(fd, buf + got, (size_t)PAP_MIN(len - got, (uint64_t)1 << 30));
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            got += (uint64_t)r;
        }
        if (!buf || got != len) {
            snprintf(err, errlen, "%s: read failed: %s", real, strerror(errno ? errno : EIO));
            free(buf);
            close(fd);
            free(d->path); free(d->name); free(d);
            return NULL;
        }
        d->enc = to_utf8(&buf, &len, &d->bom);
        d->st[0].data = buf;
        d->st[0].len = d->st[0].cap = len;
        d->st[0].mapped = 0;
    } else if (len) {
        void *m = mmap(NULL, len, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m == MAP_FAILED) {
            snprintf(err, errlen, "%s: mmap failed: %s", real, strerror(errno));
            close(fd);
            free(d->path); free(d->name); free(d);
            return NULL;
        }
        madvise(m, len, MADV_WILLNEED);
        d->st[0].data = m;
        d->st[0].len = len;
        d->st[0].mapped = 1;
    }
    close(fd);
    store_build_index(&d->st[0]);
    doc_finish_open(d);
    d->load_ms = now_ms() - t0;
    return d;
}
Doc *doc_new_mem(const char *name, const char *bytes, uint64_t n) {
    double t0 = now_ms();
    Doc *d = xcalloc(1, sizeof(Doc));
    d->name = xstrdup(name ? name : "untitled");
    if (n) {
        d->st[0].data = xmalloc(n);
        memcpy(d->st[0].data, bytes, n);
        d->st[0].len = d->st[0].cap = n;
    }
    store_build_index(&d->st[0]);
    doc_finish_open(d);
    d->load_ms = now_ms() - t0;
    return d;
}
void doc_free(Doc *d) {
    if (!d) return;
    store_free(&d->st[0]);
    store_free(&d->st[1]);
    free(d->pc);
    free(d->cumlen);
    free(d->cumlf);
    snaps_clear(d->undo, &d->nundo);
    snaps_clear(d->redo, &d->nredo);
    free(d->undo);
    free(d->redo);
    for (int i = 0; i < d->nbp; i++) free(d->bpcond ? d->bpcond[i] : NULL);
    free(d->bpcond);
    free(d->bpoff);
    free(d->bp);
    free(d->fs);
    free(d->fe);
    free(d->xc);
    free(d->xa);
    free(d->wl);
    free(d->wx);
    free(d->wsum);
    free(d->path);
    free(d->name);
    free(d);
}
static int write_all(int fd, const char *p, uint64_t n) {
    while (n) {
        ssize_t w = write(fd, p, (size_t)PAP_MIN(n, (uint64_t)1 << 30));
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w;
        n -= (uint64_t)w;
    }
    return 0;
}
static int utf8_ok(const uint8_t *s, size_t n) {
    size_t i = 0, good = 0, bad = 0;
    while (i < n) {
        if (i + 8 <= n) {
            uint64_t w;
            memcpy(&w, s + i, 8);
            if (!(w & 0x8080808080808080ull)) { i += 8; continue; }
        }
        uint8_t c = s[i];
        if (c < 0x80) { i++; continue; }
        int k = c >= 0xC2 && c <= 0xDF ? 1 : (c >> 4) == 14 ? 2 : c >= 0xF0 && c <= 0xF4 ? 3 : -1;
        int ok = k > 0 && i + (size_t)k < n;
        for (int j = 1; ok && j <= k; j++) ok = (s[i + j] & 0xC0) == 0x80;
        if (ok) { good++; i += (size_t)k + 1; }
        else { bad++; i++; }
    }
    return bad == 0 || (good > 0 && bad * 50 <= good);
}
static uint64_t top2(const uint32_t *h) {
    uint32_t a = 0, b = 0;
    for (int i = 0; i < 256; i++) {
        if (h[i] > a) { b = a; a = h[i]; }
        else if (h[i] > b) b = h[i];
    }
    return (uint64_t)a + b;
}
static uint32_t utf16_guess(const uint8_t *u, uint64_t n) {
    if (n < 4 || (n & 1)) return 0;
    static uint32_t he[256], ho[256];
    memset(he, 0, sizeof(he));
    memset(ho, 0, sizeof(ho));
    uint64_t m = PAP_MIN(n, (uint64_t)1 << 16), half = m / 2;
    for (uint64_t i = 0; i + 1 < m; i += 2) { he[u[i]]++; ho[u[i + 1]]++; }
    if (ho[0] > he[0] * 4 && top2(ho) * 10 >= half * 7) return kCFStringEncodingUTF16LE;
    if (he[0] > ho[0] * 4 && top2(he) * 10 >= half * 7) return kCFStringEncodingUTF16BE;
    return 0;
}
static uint32_t to_utf8(char **buf, uint64_t *n, int *bom) {
    const uint8_t *u = (const uint8_t *)*buf;
    CFStringEncoding enc;
    size_t skip = 0;
    *bom = 0;
    if (*n >= 3 && u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF && (FORCE == ENC_AUTO || FORCE == 0)) { *bom = 1; return 0; }
    if (*n >= 2 && u[0] == 0xFF && u[1] == 0xFE && (FORCE == ENC_AUTO || FORCE == kCFStringEncodingUTF16LE)) { enc = kCFStringEncodingUTF16LE; *bom = 1; skip = 2; }
    else if (*n >= 2 && u[0] == 0xFE && u[1] == 0xFF && (FORCE == ENC_AUTO || FORCE == kCFStringEncodingUTF16BE)) { enc = kCFStringEncodingUTF16BE; *bom = 1; skip = 2; }
    else if (FORCE == 0) return 0;
    else if (FORCE != ENC_AUTO) enc = FORCE;
    else if ((enc = utf16_guess(u, *n)) != 0) {}
    else if (utf8_ok(u, (size_t)*n)) return 0;
    else {
        uint64_t high = 0, letters = 0;
        for (uint64_t i = 0; i < *n && i < (1u << 20); i++) {
            if (u[i] >= 0xC1 && u[i] <= 0xFE) high++;
            if (u[i] >= 0xC1 || (u[i] | 0x20) - 'a' < 26) letters++;
        }
        enc = (letters && high * 100 / letters > 30) ? kCFStringEncodingWindowsGreek : kCFStringEncodingWindowsLatin1;
    }
    CFStringRef str = CFStringCreateWithBytes(NULL, u + skip, (CFIndex)(*n - skip), enc, false);
    if (!str) return 0;
    CFIndex len = CFStringGetLength(str), used = 0;
    CFStringGetBytes(str, CFRangeMake(0, len), kCFStringEncodingUTF8, '?', false, NULL, 0, &used);
    char *out = xmalloc((size_t)used + 1);
    CFStringGetBytes(str, CFRangeMake(0, len), kCFStringEncodingUTF8, '?', false, (UInt8 *)out, used, &used);
    CFRelease(str);
    free(*buf);
    *buf = out;
    *n = (uint64_t)used;
    return (uint32_t)enc;
}
static const struct { uint32_t enc; const char *name; } ENCS[] = {
    { 0, "UTF-8" }, { kCFStringEncodingUTF16LE, "UTF-16 LE" }, { kCFStringEncodingUTF16BE, "UTF-16 BE" },
    { kCFStringEncodingWindowsGreek, "Windows-1253 (Greek)" }, { kCFStringEncodingISOLatinGreek, "ISO-8859-7 (Greek)" },
    { kCFStringEncodingWindowsLatin1, "Windows-1252 (Western)" }, { kCFStringEncodingISOLatin1, "ISO-8859-1 (Latin-1)" },
};
int enc_count(void) { return (int)PAP_COUNTOF(ENCS); }
uint32_t enc_at(int i) { return i >= 0 && i < (int)PAP_COUNTOF(ENCS) ? ENCS[i].enc : 0; }
const char *enc_name(uint32_t enc) {
    if (enc == kCFStringEncodingUTF16) return "UTF-16 LE";
    for (size_t i = 0; i < PAP_COUNTOF(ENCS); i++) if (ENCS[i].enc == enc) return ENCS[i].name;
    return "converted";
}
const char *doc_encoding_name(const Doc *d) { return !d->enc && d->bom ? "UTF-8 with BOM" : enc_name(d->enc); }
int doc_enc_fits(Doc *d, uint32_t enc) {
    if (!enc || enc == kCFStringEncodingUTF16LE || enc == kCFStringEncodingUTF16BE) return 1;
    char *t = xmalloc(d->len + 1);
    doc_read(d, 0, d->len, t);
    CFStringRef str = CFStringCreateWithBytes(NULL, (const UInt8 *)t, (CFIndex)d->len, kCFStringEncodingUTF8, false);
    free(t);
    if (!str) return 0;
    CFIndex len = CFStringGetLength(str), used = 0;
    CFIndex got = CFStringGetBytes(str, CFRangeMake(0, len), enc, 0, false, NULL, 0, &used);
    CFRelease(str);
    return got == len;
}
static int write_encoded(int fd, Doc *d) {
    char *t = xmalloc(d->len + 1);
    doc_read(d, 0, d->len, t);
    CFStringRef str = CFStringCreateWithBytes(NULL, (const UInt8 *)t, (CFIndex)d->len, kCFStringEncodingUTF8, false);
    free(t);
    if (!str) return -1;
    CFStringEncoding enc = d->enc == kCFStringEncodingUTF16 ? kCFStringEncodingUTF16LE : d->enc;
    int le = enc == kCFStringEncodingUTF16LE, be = enc == kCFStringEncodingUTF16BE;
    CFIndex len = CFStringGetLength(str), used = 0;
    CFStringGetBytes(str, CFRangeMake(0, len), enc, '?', false, NULL, 0, &used);
    UInt8 *out = xmalloc((size_t)used + 2);
    CFStringGetBytes(str, CFRangeMake(0, len), enc, '?', false, out, used, &used);
    CFRelease(str);
    int r = 0;
    if (le && d->bom && write_all(fd, "\xFF\xFE", 2)) r = -1;
    if (be && d->bom && write_all(fd, "\xFE\xFF", 2)) r = -1;
    if (!r && write_all(fd, (const char *)out, (uint64_t)used)) r = -1;
    free(out);
    return r;
}
int doc_save(Doc *d, const char *path, char *err, size_t errlen) {
    if (!path) path = d->path;
    if (!path) { snprintf(err, errlen, "no file name"); return -1; }
    char tmp[PATH_MAX + 32];
    snprintf(tmp, sizeof(tmp), "%s.rosetta~%d", path, (int)getpid());
    mode_t mode = 0644;
    struct stat st;
    if (stat(path, &st) == 0) mode = st.st_mode & 07777;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) { snprintf(err, errlen, "%s: %s", tmp, strerror(errno)); return -1; }
    if (d->enc) {
        if (write_encoded(fd, d) != 0) {
            snprintf(err, errlen, "write failed: %s", strerror(errno));
            close(fd);
            unlink(tmp);
            return -1;
        }
    }
    for (uint32_t i = 0; !d->enc && i < d->npc; i++) {
        Piece *p = &d->pc[i];
        if (write_all(fd, d->st[p->s].data + p->off, p->len) != 0) {
            snprintf(err, errlen, "write failed: %s", strerror(errno));
            close(fd);
            unlink(tmp);
            return -1;
        }
    }
    fsync(fd);
    close(fd);
    if (rename(tmp, path) != 0) {
        snprintf(err, errlen, "rename failed: %s", strerror(errno));
        unlink(tmp);
        return -1;
    }
    if (!d->path || strcmp(d->path, path) != 0) {
        char real[PATH_MAX];
        free(d->path);
        free(d->name);
        d->path = xstrdup(realpath(path, real) ? real : path);
        d->name = xstrdup(base_name(d->path));
        char head[512];
        uint64_t hn = doc_read(d, 0, sizeof(head), head);
        d->lang = lang_detect(d->name, head, hn);
    }
    d->saved_gen = d->gen;
    return 0;
}
const char *pap_memmem(const char *h, size_t hn, const char *nd, size_t n) {
    if (n == 0) return h;
    if (hn < n) return NULL;
    if (n == 1) return memchr(h, nd[0], hn);
    size_t i = 0, lim = hn - n + 1;
#if defined(__ARM_NEON)
    const uint8x16_t f = vdupq_n_u8((uint8_t)nd[0]), l = vdupq_n_u8((uint8_t)nd[n - 1]);
    const uint8_t *u = (const uint8_t *)h;
    while (i + 16 <= lim) {
        uint8x16_t m = vandq_u8(vceqq_u8(vld1q_u8(u + i), f), vceqq_u8(vld1q_u8(u + i + n - 1), l));
        if (vmaxvq_u8(m)) {
            uint64_t bits = vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(m), 4)), 0);
            while (bits) {
                int k = __builtin_ctzll(bits) >> 2;
                if (!memcmp(h + i + k + 1, nd + 1, n - 2)) return h + i + k;
                bits &= ~(0xFull << (k * 4));
            }
        }
        i += 16;
    }
#endif
    for (; i < lim; i++)
        if (h[i] == nd[0] && h[i + n - 1] == nd[n - 1] && !memcmp(h + i + 1, nd + 1, n - 2)) return h + i;
    return NULL;
}
static int64_t find_range_seq(Doc *d, uint64_t a, uint64_t b, const char *nd, size_t n) {
    if (b > d->len) b = d->len;
    if (b <= a || b - a < n) return -1;
    uint32_t i = piece_at(d, a);
    uint64_t pos = a;
    char *tmp = NULL;
    int64_t res = -1;
    while (pos < b && i < d->npc) {
        uint64_t pend = PAP_MIN(d->cumlen[i + 1], b);
        Piece *p = &d->pc[i];
        const char *base = d->st[p->s].data + p->off + (pos - d->cumlen[i]);
        uint64_t avail = pend - pos;
        if (avail >= n) {
            const char *q = pap_memmem(base, (size_t)avail, nd, n);
            if (q) { res = (int64_t)(pos + (uint64_t)(q - base)); break; }
        }
        if (pend < b && n > 1) {
            uint64_t s0 = pend - PAP_MIN((uint64_t)n - 1, pend - pos);
            uint64_t e0 = PAP_MIN(pend + n - 1, b);
            uint64_t wl = e0 - s0;
            tmp = xrealloc(tmp, wl);
            doc_read(d, s0, wl, tmp);
            const char *q = pap_memmem(tmp, (size_t)wl, nd, n);
            if (q) { res = (int64_t)(s0 + (uint64_t)(q - tmp)); break; }
        }
        pos = pend;
        i++;
    }
    free(tmp);
    return res;
}
typedef struct { Doc *d; uint64_t a, b, cs; const char *nd; size_t n; _Atomic int64_t best; } ParFind;
static void par_chunk(void *ctx, size_t k) {
    ParFind *m = ctx;
    uint64_t a = m->a + k * m->cs;
    int64_t cur = atomic_load(&m->best);
    if (a >= m->b || (cur >= 0 && (uint64_t)cur <= a)) return;
    int64_t r = find_range_seq(m->d, a, PAP_MIN(m->b, a + m->cs + m->n - 1), m->nd, m->n);
    while (r >= 0 && (cur < 0 || r < cur) && !atomic_compare_exchange_weak(&m->best, &cur, r)) {}
}
static int64_t find_range(Doc *d, uint64_t a, uint64_t b, const char *nd, size_t n) {
    const uint64_t near = 1u << 20;
    if (b > d->len) b = d->len;
    if (b <= a || b - a < (32u << 20)) return find_range_seq(d, a, b, nd, n);
    int64_t r = find_range_seq(d, a, a + near + n - 1, nd, n);
    if (r >= 0) return r;
    ParFind m = { d, a + near, b, 8u << 20, nd, n, -1 };
    dispatch_apply_f((size_t)((m.b - m.a + m.cs - 1) / m.cs), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &m, par_chunk);
    return atomic_load(&m.best);
}
int64_t doc_find(Doc *d, uint64_t from, const char *nd, size_t n, int wrap) {
    if (!n || n > d->len) return -1;
    if (from > d->len) from = d->len;
    int64_t r = find_range(d, from, d->len, nd, n);
    if (r < 0 && wrap) r = find_range(d, 0, PAP_MIN(from + n - 1, d->len), nd, n);
    return r;
}
static int64_t rfind_range(Doc *d, uint64_t a, uint64_t b, const char *nd, size_t n) {
    const uint64_t CH = 1u << 20;
    char *buf = xmalloc(CH + n);
    int64_t res = -1;
    uint64_t hi = b;
    while (hi > a) {
        uint64_t lo = hi > a + CH ? hi - CH : a;
        uint64_t rd = doc_read(d, lo, (hi - lo) + n - 1, buf);
        const char *p = buf, *end = buf + rd;
        int64_t last = -1;
        while (p < end) {
            const char *q = pap_memmem(p, (size_t)(end - p), nd, n);
            if (!q || (uint64_t)(q - buf) + lo >= hi) break;
            last = (int64_t)(lo + (uint64_t)(q - buf));
            p = q + 1;
        }
        if (last >= 0) { res = last; break; }
        hi = lo;
    }
    free(buf);
    return res;
}
int64_t doc_find_back(Doc *d, uint64_t from, const char *nd, size_t n, int wrap) {
    if (!n || n > d->len) return -1;
    if (from > d->len) from = d->len;
    int64_t r = rfind_range(d, 0, from, nd, n);
    if (r < 0 && wrap) r = rfind_range(d, from, d->len, nd, n);
    return r;
}
