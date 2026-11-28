#include "ui.h"
#include "appint.h"
#include <dirent.h>
#include <sys/stat.h>
typedef struct { const char *s; int n, line; char k; unsigned char bol; } Tk;
typedef struct { char *name, *type; } CmVar;
typedef struct { const char *name; int kind; } CmCand;
typedef struct { char *name, *key, *ret; int file, line, st, nv, nc; CmVar *v; CmCand *c; } CmFn;
typedef struct { char *name, *key, *tag; int file, line, nv; CmVar *v; } CmSt;
typedef struct ABlk { struct ABlk *next; size_t used, cap; } ABlk;
typedef struct { ABlk *b; } Arena;
typedef struct { atomic_int ref; Arena ar; CmFn *fn; CmSt *st; int nfn, nst; long long mt, sz; char *abs; } CmFile;
typedef struct { int a, b, kind; } CmEdge;
typedef struct { const char **k; int *id, *next, *tab, n, cap; unsigned tcap; } SMap;
typedef struct {
    char **rel;
    CmFile **f;
    int nfile, nfn, nst, ne, npp;
    CmFn *fn;
    CmSt *st;
    CmEdge *e;
    int *oo, *oe, *io, *ie, *fo, *fv, *pc;
    long long *pp;
    SMap fm, sm;
} CmModel;
typedef struct { char root[PATH_MAX]; char **rel; int n, gen, nprev; CmFile **prev; char **prevabs; } CmJob;
typedef struct { int kind, id, col; double x, y, w, h; } CmNode;
typedef struct { int a, b, kind, cnt; } CmVEdge;
enum { CM_MAXROWS = 12, CM_FILEROWS = 40, CM_STRIDE = 300, CM_BOXW = 220, CM_EXTW = 170, CM_MAXNODES = 8000000 };
static CmModel *M;
static atomic_int BUSY, GENC, NDONE, NTOTAL;
static int RERUN;
static char ROOT[PATH_MAX], SRC[PATH_MAX];
static struct {
    int scope, depth, center, file, hov, sel, mode, moved, nn, capn, ne, cape, dirty, last, fit, hide, nh, ncol, col0, nvis, nlist;
    unsigned opt;
    double zoom, ox, oy, mx, my, px, py;
    PRect cv, lr;
    struct { int scope, center, file; } hist[64];
    char want[128], rq[128];
    const CmModel *rm;
    unsigned char *exp, *vis, *emark;
    int *vmap, *eo, *eadj, *colof, *colix, *rows, *visl, *act;
    CmNode *n;
    CmVEdge *e;
} V = { .depth = 1, .center = -1, .file = -1, .hov = -1, .sel = -1, .last = -1, .opt = 31, .zoom = 1 };
static void *aalloc(Arena *a, size_t n) {
    n = (n + 7) & ~(size_t)7;
    if (!a->b || a->b->used + n > a->b->cap) {
        size_t cap = PAP_MAX(n, a->b ? PAP_MIN(a->b->cap * 2, (size_t)1 << 16) : (size_t)4096);
        ABlk *b = xmalloc(sizeof(ABlk) + cap);
        b->next = a->b;
        b->used = 0;
        b->cap = cap;
        a->b = b;
    }
    void *p = (char *)(a->b + 1) + a->b->used;
    a->b->used += n;
    return p;
}
static void afree(Arena *a) {
    for (ABlk *b = a->b, *nx; b; b = nx) { nx = b->next; free(b); }
    a->b = NULL;
}
static void file_unref(CmFile *f) {
    if (!f || atomic_fetch_sub(&f->ref, 1) != 1) return;
    afree(&f->ar);
    free(f->fn);
    free(f->st);
    free(f->abs);
    free(f);
}
static unsigned hstr(const char *s, size_t n) {
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return h;
}
static void smap_link(SMap *m, int i) {
    unsigned h = hstr(m->k[i], strlen(m->k[i])) & (m->tcap - 1);
    while (m->tab[h] >= 0 && strcmp(m->k[m->tab[h]], m->k[i])) h = (h + 1) & (m->tcap - 1);
    if (m->tab[h] < 0) { m->tab[h] = i; return; }
    int t = m->tab[h];
    while (m->next[t] >= 0) t = m->next[t];
    m->next[t] = i;
}
static void smap_add(SMap *m, const char *k, int id) {
    if (m->n + 1 > m->cap) {
        int nc = m->cap ? m->cap * 2 : 1024;
        const char **nk = realloc((void *)m->k, sizeof(char *) * (size_t)nc);
        int *ni = realloc(m->id, sizeof(int) * (size_t)nc), *nn = nk && ni ? realloc(m->next, sizeof(int) * (size_t)nc) : NULL;
        if (!nk || !ni || !nn) abort();
        m->k = nk;
        m->id = ni;
        m->next = nn;
        m->cap = nc;
    }
    int i = m->n++;
    m->k[i] = k;
    m->id[i] = id;
    m->next[i] = -1;
    if ((unsigned)m->n * 2 > m->tcap) {
        unsigned nc = m->tcap ? m->tcap * 2 : 2048;
        free(m->tab);
        m->tab = xmalloc(sizeof(int) * nc);
        for (unsigned q = 0; q < nc; q++) m->tab[q] = -1;
        m->tcap = nc;
        for (int q = 0; q < m->n; q++) m->next[q] = -1;
        for (int q = 0; q < m->n; q++) smap_link(m, q);
        return;
    }
    smap_link(m, i);
}
static int smap_get(const SMap *m, const char *s, size_t n) {
    if (!m->tcap) return -1;
    unsigned h = hstr(s, n) & (m->tcap - 1);
    while (m->tab[h] >= 0) {
        const char *k = m->k[m->tab[h]];
        if (!strncmp(k, s, n) && !k[n]) return m->tab[h];
        h = (h + 1) & (m->tcap - 1);
    }
    return -1;
}
static void smap_free(SMap *m) {
    free((void *)m->k);
    free(m->id);
    free(m->next);
    free(m->tab);
    memset(m, 0, sizeof(*m));
}
typedef struct { const char *lc[3], *bo, *bc, *q; int pre, lines, fixed, tick, amp, idm; } TkCfg;
static int lc_at(const TkCfg *c, const char *t, size_t i, size_t n) {
    for (int k = 0; k < 3; k++) {
        const char *m = c->lc[k];
        size_t l = m ? strlen(m) : 0;
        if (l && i + l <= n && !memcmp(t + i, m, l)) return 1;
    }
    return 0;
}
static int idch(int m, unsigned char ch, int first) {
    if (isalpha(ch) || ch == '_' || ch >= 0x80) return 1;
    if (isdigit(ch)) return !first || m == 2;
    if (m == 1) return !first && ch == '-';
    if (m == 2) return ch == '.' || ch == '/' || ch == '-' || ch == '%';
    if (m == 4) return ch == '.' || ch == '$';
    return 0;
}
static void tpush(Tk **v, int *nv, int *cap, const char *s, int n, int line, char k, unsigned char bol) {
    PAP_GROW(*v, *cap, *nv + 1);
    (*v)[(*nv)++] = (Tk){ s, n, line, k, bol };
}
static int tokenize(const char *t, size_t n, const TkCfg *c, Tk **out) {
    Tk *v = NULL;
    int nv = 0, cap = 0, line = 1, bol = 1;
    size_t ls = 0;
    for (size_t i = 0; i < n && nv < 60000000;) {
        unsigned char ch = (unsigned char)t[i];
        if (ch == '\\' && i + 1 < n && t[i + 1] == '\n' && c->idm != 3) { i += 2; line++; continue; }
        if (ch == '\n') {
            if (c->amp && nv && v[nv - 1].k == 'p' && v[nv - 1].s[0] == '&') nv--;
            else if (c->lines && nv && v[nv - 1].k != 'l') tpush(&v, &nv, &cap, t + i, 1, line, 'l', 0);
            line++;
            bol = 1;
            ls = ++i;
            continue;
        }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\f' || ch == '\v') { i++; continue; }
        if (c->fixed && i == ls && (ch == 'c' || ch == 'C' || ch == '*' || ch == '!')) { while (i < n && t[i] != '\n') i++; continue; }
        if (c->pre && bol && ch == '#') {
            while (i < n && t[i] != '\n') {
                if (t[i] == '\\' && i + 1 < n && t[i + 1] == '\n') { i += 2; line++; continue; }
                i++;
            }
            continue;
        }
        if (lc_at(c, t, i, n)) { while (i < n && t[i] != '\n') i++; continue; }
        if (c->bo && c->bo[0] && !strncmp(t + i, c->bo, strlen(c->bo))) {
            size_t bl = c->bc ? strlen(c->bc) : 0;
            for (i += strlen(c->bo); i < n && !(bl && !strncmp(t + i, c->bc, bl)); i++) line += t[i] == '\n';
            i += bl;
            continue;
        }
        unsigned char fb = bol ? (unsigned char)(1 | (t[ls] == '\t' ? 2 : 0)) : 0;
        bol = 0;
        if (ch && c->q && strchr(c->q, ch) && !(c->tick && ch == '\'' && !(i + 2 < n && t[i + 2] == '\''))) {
            for (i++; i < n && t[i] != (char)ch; i++) {
                if (t[i] == '\\' && c->idm != 2) i++;
                else if (t[i] == '\n') line++;
            }
            i++;
            continue;
        }
        if (c->idm == 3 && ch == '\\' && i + 1 < n && (isalpha((unsigned char)t[i + 1]) || t[i + 1] == '@')) {
            size_t j = i + 1;
            while (j < n && (isalpha((unsigned char)t[j]) || t[j] == '@')) j++;
            tpush(&v, &nv, &cap, t + i, (int)(j - i), line, 'i', fb);
            i = j;
            continue;
        }
        if (idch(c->idm, ch, 1) && !(isdigit(ch) && c->idm != 2)) {
            size_t j = i + 1;
            while (j < n && idch(c->idm, (unsigned char)t[j], 0)) j++;
            tpush(&v, &nv, &cap, t + i, (int)(j - i), line, 'i', fb);
            i = j;
        } else if (isdigit(ch)) {
            size_t j = i;
            while (j < n && (isalnum((unsigned char)t[j]) || t[j] == '_' || t[j] == '.')) j++;
            tpush(&v, &nv, &cap, t + i, (int)(j - i), line, 'n', fb);
            i = j;
        } else if (ch == '-' && i + 1 < n && t[i + 1] == '>') { tpush(&v, &nv, &cap, t + i, 2, line, 'a', fb); i += 2; }
        else if (ch == ':' && i + 1 < n && t[i + 1] == ':') { tpush(&v, &nv, &cap, t + i, 2, line, 'c', fb); i += 2; }
        else if (ch == '.' && i + 2 < n && t[i + 1] == '.' && t[i + 2] == '.') { tpush(&v, &nv, &cap, t + i, 3, line, 'e', fb); i += 3; }
        else { tpush(&v, &nv, &cap, t + i, 1, line, 'p', fb); i++; }
    }
    *out = v;
    return nv;
}
static int tis(const Tk *t, const char *s) { size_t l = strlen(s); return t->k == 'i' && (size_t)t->n == l && !memcmp(t->s, s, l); }
static int tci(const Tk *t, const char *s) { size_t l = strlen(s); return t->k == 'i' && (size_t)t->n == l && !strncasecmp(t->s, s, l); }
static int tp(const Tk *t, char c) { return t->k == 'p' && t->s[0] == c; }
static int word(const Tk *t) { return t->k == 'i' || t->k == 'n'; }
static int is_kw(const Tk *t) {
    static const char *const K[] = { "if", "for", "while", "switch", "return", "sizeof", "do", "else", "case", "goto", "typeof", "__typeof__", "_Alignof", "alignof",
                                     "__attribute__", "defined", "_Static_assert", "static_assert", "decltype", "noexcept", "new", "delete", "throw", "catch", "operator", "func" };
    for (size_t i = 0; i < PAP_COUNTOF(K); i++) if (tis(t, K[i])) return 1;
    return 0;
}
static int is_typekw(const Tk *t) {
    static const char *const K[] = { "void", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "_Bool", "bool", "const", "volatile", "struct", "union", "enum", "restrict" };
    for (size_t i = 0; i < PAP_COUNTOF(K); i++) if (tis(t, K[i])) return 1;
    return 0;
}
static int close_of(const Tk *v, int n, int i) {
    int d = 0;
    for (int j = i; j < n; j++) {
        if (tp(&v[j], '{')) d++;
        else if (tp(&v[j], '}') && --d == 0) return j;
    }
    return n - 1;
}
static int paren_fwd(const Tk *v, int n, int i) {
    int d = 0;
    for (int j = i; j < n; j++) {
        if (tp(&v[j], '(')) d++;
        else if (tp(&v[j], ')') && --d == 0) return j;
    }
    return n - 1;
}
static int paren_back(const Tk *v, int q, int lo) {
    int d = 0;
    for (int j = q; j >= lo; j--) {
        if (tp(&v[j], ')')) d++;
        else if (tp(&v[j], '(') && --d == 0) return j;
    }
    return -1;
}
typedef struct {
    CmFile *f;
    int ci, cpp, ntv, ctv, ntc, ctc, cfn, cst;
    CmVar *tv;
    CmCand *tc;
    char **lt;
    unsigned lcap, ln;
} Px;
static char *px_str(Px *x, const char *s, size_t n, int low) {
    char *p = aalloc(&x->f->ar, n + 1);
    for (size_t i = 0; i < n; i++) p[i] = low ? (char)tolower((unsigned char)s[i]) : s[i];
    p[n] = 0;
    return p;
}
static char *px_empty(Px *x) { return px_str(x, "", 0, 0); }
static char *px_tok(Px *x, const Tk *t) { return px_str(x, t->s, (size_t)PAP_MIN(t->n, 200), 0); }
static char *px_lit(Px *x, const char *s) { return px_str(x, s, strlen(s), 0); }
static char *px_join(Px *x, const Tk *v, int a, int b, int skip) {
    char out[400];
    size_t k = 0;
    char pk = 0, pc = 0;
    for (int i = a; i < b && k + 80 < sizeof(out); i++) {
        if (i == skip || v[i].k == 'l') continue;
        const Tk *t = &v[i];
        int w = word(t);
        if (k && ((w && (pk == 'i' || pk == 'n' || pc == ',' || pc == ')' || pc == ']')) || ((pk == 'i' || pk == 'n') && (t->s[0] == '*' || t->s[0] == '&' || t->s[0] == '('))))
            out[k++] = ' ';
        int l = PAP_MIN(t->n, 72);
        memcpy(out + k, t->s, (size_t)l);
        k += (size_t)l;
        pk = t->k;
        pc = t->s[0];
    }
    return px_str(x, out, k, 0);
}
static void px_var(Px *x, char *name, char *type) {
    PAP_GROW(x->tv, x->ctv, x->ntv + 1);
    x->tv[x->ntv++] = (CmVar){ name, type };
}
static void px_cand(Px *x, const char *s, size_t n, int kind) {
    if (!n || n > 200) return;
    if ((x->ln + 1) * 2 > x->lcap) {
        unsigned nc = x->lcap ? x->lcap * 2 : 256;
        char **nt = xcalloc(nc, sizeof(char *));
        for (unsigned i = 0; i < x->lcap; i++) {
            if (!x->lt[i]) continue;
            unsigned h = hstr(x->lt[i], strlen(x->lt[i])) & (nc - 1);
            while (nt[h]) h = (h + 1) & (nc - 1);
            nt[h] = x->lt[i];
        }
        free(x->lt);
        x->lt = nt;
        x->lcap = nc;
    }
    char low[208];
    for (size_t i = 0; i < n; i++) low[i] = x->ci ? (char)tolower((unsigned char)s[i]) : s[i];
    unsigned h = hstr(low, n) & (x->lcap - 1);
    while (x->lt[h] && !(!strncmp(x->lt[h], low, n) && !x->lt[h][n])) h = (h + 1) & (x->lcap - 1);
    if (!x->lt[h]) { x->lt[h] = px_str(x, low, n, 0); x->ln++; }
    const char *nm = x->lt[h];
    for (int i = x->ntc - 1; i >= 0 && i >= x->ntc - 16; i--)
        if (x->tc[i].name == nm) { if (kind < x->tc[i].kind) x->tc[i].kind = kind; return; }
    PAP_GROW(x->tc, x->ctc, x->ntc + 1);
    x->tc[x->ntc++] = (CmCand){ nm, kind };
}
static void px_begin(Px *x) { x->ntv = x->ntc = 0; }
static CmFn *px_fn(Px *x, char *name, char *ret, int line, int st) {
    if (!name || !name[0]) { px_begin(x); return NULL; }
    PAP_GROW(x->f->fn, x->cfn, x->f->nfn + 1);
    CmFn *f = &x->f->fn[x->f->nfn++];
    memset(f, 0, sizeof(*f));
    char *base = name;
    for (char *p = name; *p; p++) if (p[0] == ':' && p[1] == ':') base = p + 2;
    f->name = name;
    f->key = x->ci ? px_str(x, base, strlen(base), 1) : base;
    f->ret = ret ? ret : px_empty(x);
    f->line = line;
    f->st = st;
    f->nv = x->ntv;
    f->v = aalloc(&x->f->ar, sizeof(CmVar) * (size_t)PAP_MAX(x->ntv, 1));
    if (x->ntv) memcpy(f->v, x->tv, sizeof(CmVar) * (size_t)x->ntv);
    f->nc = x->ntc;
    f->c = aalloc(&x->f->ar, sizeof(CmCand) * (size_t)PAP_MAX(x->ntc, 1));
    if (x->ntc) memcpy(f->c, x->tc, sizeof(CmCand) * (size_t)x->ntc);
    px_begin(x);
    return f;
}
static void px_st(Px *x, char *name, char *tag, int line, const CmVar *fl, int nfl) {
    if (!name || !name[0]) return;
    PAP_GROW(x->f->st, x->cst, x->f->nst + 1);
    CmSt *s = &x->f->st[x->f->nst++];
    memset(s, 0, sizeof(*s));
    s->name = name;
    s->key = x->ci ? px_str(x, name, strlen(name), 1) : name;
    s->tag = tag;
    s->line = line;
    s->nv = nfl;
    s->v = aalloc(&x->f->ar, sizeof(CmVar) * (size_t)PAP_MAX(nfl, 1));
    if (nfl) memcpy(s->v, fl, sizeof(CmVar) * (size_t)nfl);
}
static void add_field(CmVar **out, int *n, int *cap, char *name, char *type) {
    PAP_GROW(*out, *cap, *n + 1);
    (*out)[(*n)++] = (CmVar){ name, type };
}
static void one_decl(Px *x, const Tk *v, int s, int e, CmVar **out, int *n, int *cap) {
    if (e <= s || (e - s == 1 && tis(&v[s], "void"))) return;
    if (e - s == 1 && v[s].k == 'e') { add_field(out, n, cap, px_lit(x, "..."), px_empty(x)); return; }
    int nm = -1;
    for (int k = s; k + 2 < e && nm < 0; k++) if (tp(&v[k], '(') && tp(&v[k + 1], '*') && v[k + 2].k == 'i') nm = k + 2;
    if (nm < 0) {
        int end = e;
        for (int k = s; k < e; k++) if (tp(&v[k], '[') || tp(&v[k], ':') || tp(&v[k], '=')) { end = k; break; }
        if (end - 1 > s && v[end - 1].k == 'i' && !is_typekw(&v[end - 1])) nm = end - 1;
    }
    add_field(out, n, cap, nm >= 0 ? px_tok(x, &v[nm]) : px_empty(x), px_join(x, v, s, e, nm));
}
static void c_cands(Px *x, const Tk *v, int b0, int b1) {
    for (int k = b0; k < b1; k++) {
        if (v[k].k != 'i' || is_kw(&v[k])) continue;
        int mem = k > 0 && (v[k - 1].k == 'a' || tp(&v[k - 1], '.'));
        if (mem && !x->cpp) continue;
        int call = k + 1 < b1 && tp(&v[k + 1], '(');
        int cb = !call && !mem && k + 1 < b1 && (tp(&v[k + 1], ')') || tp(&v[k + 1], ',') || tp(&v[k + 1], ';') || tp(&v[k + 1], '}')) &&
                 (tp(&v[k - 1], '(') || tp(&v[k - 1], ',') || tp(&v[k - 1], '=') || tp(&v[k - 1], '&') || tp(&v[k - 1], '{') || tis(&v[k - 1], "return"));
        if (call || cb) px_cand(x, v[k].s, (size_t)v[k].n, call ? 0 : 1);
    }
}
static void split_params(Px *x, const Tk *v, int o, int q) {
    for (int k = o + 1, s = k, d = 0; k <= q; k++) {
        if (k < q && (tp(&v[k], '(') || tp(&v[k], '['))) d++;
        else if (k < q && (tp(&v[k], ')') || tp(&v[k], ']'))) d--;
        else if (k == q || (d == 0 && tp(&v[k], ','))) {
            one_decl(x, v, s, k, &x->tv, &x->ntv, &x->ctv);
            s = k + 1;
        }
    }
}
static char *c_ret(Px *x, const Tk *v, int stmt, int a, int *st) {
    char out[400];
    size_t len = 0;
    for (int k = stmt; k < a && len + 80 < sizeof(out); k++) {
        if (tis(&v[k], "static")) { *st = 1; continue; }
        if (tis(&v[k], "__attribute__") || tis(&v[k], "__declspec") || tis(&v[k], "alignas")) {
            int d = 0;
            for (k++; k < a; k++) {
                if (tp(&v[k], '(')) d++;
                else if (tp(&v[k], ')') && --d == 0) break;
            }
            continue;
        }
        if (tp(&v[k], '<')) {
            int d = 0;
            for (; k < a; k++) {
                if (tp(&v[k], '<')) d++;
                else if (tp(&v[k], '>') && --d == 0) break;
            }
            continue;
        }
        static const char *const SKIP[] = { "inline", "__inline", "__inline__", "extern", "constexpr", "virtual", "explicit", "friend", "CF_RETURNS_RETAINED",
                                            "template", "register", "public", "private", "protected" };
        int skip = tp(&v[k], ':');
        for (size_t q = 0; q < PAP_COUNTOF(SKIP) && !skip; q++) skip = tis(&v[k], SKIP[q]);
        if (skip) continue;
        const Tk *t = &v[k];
        if (len && (word(t) || t->s[0] == '*' || t->s[0] == '&') && !(out[len - 1] == '*' && t->s[0] == '*')) out[len++] = ' ';
        int l = PAP_MIN(t->n, 72);
        memcpy(out + len, t->s, (size_t)l);
        len += (size_t)l;
    }
    return px_str(x, out, len, 0);
}
static int c_body_fn(Px *x, const Tk *v, int n, int stmt, int i, const char *cls) {
    int q = i - 1;
    while (q > stmt && (tis(&v[q], "const") || tis(&v[q], "override") || tis(&v[q], "noexcept") || tis(&v[q], "final") || tis(&v[q], "volatile"))) q--;
    int kr = 0;
    if (q > stmt && tp(&v[q], ';')) {
        int r = q;
        while (r > stmt && !tp(&v[r], ')') && (v[r].k == 'i' || v[r].k == 'n' || tp(&v[r], '*') || tp(&v[r], ',') || tp(&v[r], ';') || tp(&v[r], '[') || tp(&v[r], ']'))) r--;
        if (r > stmt && tp(&v[r], ')')) { kr = q; q = r; }
    }
    if (q <= stmt || !tp(&v[q], ')')) return -1;
    int o = paren_back(v, q, stmt);
    if (o <= stmt || v[o - 1].k != 'i' || is_kw(&v[o - 1])) return -1;
    int nm = o - 1, a = nm, st = 0, j = close_of(v, n, i);
    while (a - 2 >= stmt && v[a - 1].k == 'c' && v[a - 2].k == 'i') a -= 2;
    if (a - 1 >= stmt && tp(&v[a - 1], '~')) a--;
    char *ret = c_ret(x, v, stmt, a, &st), nmb[420];
    snprintf(nmb, sizeof(nmb), "%s%s%s", cls ? cls : "", cls ? "::" : "", px_join(x, v, a, nm + 1, -1));
    for (char *p = nmb; *p; p++) if (*p == ' ') memmove(p, p + 1, strlen(p));
    px_begin(x);
    split_params(x, v, o, q);
    if (kr) {
        CmVar *decl = NULL;
        int nd = 0, cap = 0;
        for (int k = q + 1, s = k; k <= kr; k++) {
            if (!tp(&v[k], ';')) continue;
            int nmi = -1, base = s;
            while (base < k && (is_typekw(&v[base]) || tp(&v[base], '*') || (v[base].k == 'i' && base + 1 < k && v[base + 1].k == 'i'))) base++;
            for (int r = s, b = s; r <= k; r++) {
                if (r < k && !tp(&v[r], ',')) continue;
                nmi = -1;
                for (int z = b; z < r; z++) if (v[z].k == 'i' && !is_typekw(&v[z])) nmi = z;
                if (nmi >= 0) add_field(&decl, &nd, &cap, px_tok(x, &v[nmi]), px_join(x, v, s, base, -1));
                b = r + 1;
            }
            s = k + 1;
        }
        for (int p = 0; p < x->ntv; p++)
            for (int k = 0; k < nd; k++)
                if (!strcmp(x->tv[p].type, decl[k].name) || !strcmp(x->tv[p].name, decl[k].name)) { x->tv[p].name = decl[k].name; x->tv[p].type = decl[k].type; }
        free(decl);
    }
    c_cands(x, v, i + 1, j);
    px_fn(x, px_lit(x, nmb), ret, v[nm].line, st);
    return j;
}
static void c_fields(Px *x, const Tk *v, int s, int e, CmVar **out, int *n, int *cap, const char *cls) {
    int a = s;
    for (int k = s; k < e; k++) {
        if (tp(&v[k], '{')) {
            int j = c_body_fn(x, v, e + 1, a, k, cls);
            if (j < 0) j = close_of(v, e + 1, k);
            k = j;
            a = k + 1;
            continue;
        }
        if (tp(&v[k], ':') && k == a + 1 && (tis(&v[a], "public") || tis(&v[a], "private") || tis(&v[a], "protected"))) { a = k + 1; continue; }
        if (!tp(&v[k], ';')) continue;
        int fp = 0, paren = 0, first = -1;
        for (int q = a; q < k; q++) {
            paren |= tp(&v[q], '(');
            if (q + 2 < k && tp(&v[q], '(') && tp(&v[q + 1], '*')) fp = 1;
            if (first < 0 && tp(&v[q], ',')) first = q;
        }
        if (fp || !paren) {
            if (first < 0 || fp) one_decl(x, v, a, k, out, n, cap);
            else {
                one_decl(x, v, a, first, out, n, cap);
                int be = first - 1;
                for (int q = a; q < first; q++) if (tp(&v[q], '[') || tp(&v[q], ':')) { be = q - 1; break; }
                while (be > a && tp(&v[be - 1], '*')) be--;
                char *bt = px_join(x, v, a, be, -1);
                for (int q = first + 1, b = q; q <= k; q++) {
                    if (q < k && !tp(&v[q], ',')) continue;
                    int nm = -1, stars = 0;
                    for (int r = b; r < q; r++) {
                        if (tp(&v[r], '*')) stars++;
                        else if (v[r].k == 'i' && nm < 0) nm = r;
                    }
                    if (nm >= 0) {
                        char ty[200];
                        snprintf(ty, sizeof(ty), "%s%s%.*s", bt, stars ? " " : "", stars, "********");
                        add_field(out, n, cap, px_tok(x, &v[nm]), px_lit(x, ty));
                    }
                    b = q + 1;
                }
            }
        }
        a = k + 1;
    }
}
static void p_c(Px *x, const Tk *v, int n) {
    int stmt = 0;
    for (int i = 0; i < n; i++) {
        if (tp(&v[i], ';') || tp(&v[i], '}')) { stmt = i + 1; continue; }
        if (!tp(&v[i], '{')) continue;
        if (stmt < i && (tis(&v[stmt], "namespace") || tis(&v[i - 1], "extern") || (stmt + 1 < i && tis(&v[stmt + 1], "namespace")))) { stmt = i + 1; continue; }
        int j = c_body_fn(x, v, n, stmt, i, NULL);
        if (j >= 0) { i = j; stmt = j + 1; continue; }
        j = close_of(v, n, i);
        int ks = -1, bad = 0;
        for (int k = stmt; k < i; k++) {
            if (ks < 0 && (tis(&v[k], "struct") || tis(&v[k], "union") || tis(&v[k], "class"))) ks = k;
            bad |= tp(&v[k], '=') || tp(&v[k], '(');
        }
        if (ks >= 0 && !bad) {
            int end = j + 1;
            while (end < n && !tp(&v[end], ';') && !tp(&v[end], '{')) end++;
            const Tk *tag = ks + 1 < i && v[ks + 1].k == 'i' ? &v[ks + 1] : NULL, *alias = NULL;
            if (tis(&v[stmt], "typedef"))
                for (int k = j + 1; k < end; k++) if (v[k].k == 'i') alias = &v[k];
            if (tag || alias) {
                char *nm = px_tok(x, alias ? alias : tag);
                CmVar *fl = NULL;
                int nfl = 0, cap = 0;
                c_fields(x, v, i + 1, j, &fl, &nfl, &cap, nm);
                px_st(x, nm, tag && alias ? px_tok(x, tag) : NULL, v[ks].line, fl, nfl);
                free(fl);
            }
            i = end;
            stmt = end + 1;
            continue;
        }
        i = j;
    }
}
static int skip_l(const Tk *v, int n, int k) {
    while (k < n && v[k].k == 'l') k++;
    return k;
}
static void go_params(Px *x, const Tk *v, int o, int q) {
    int pend[64], np = 0, named = 0;
    for (int k = o + 1, s = k, d = 0; k <= q; k++) {
        if (k < q && (tp(&v[k], '(') || tp(&v[k], '[') || tp(&v[k], '{'))) d++;
        else if (k < q && (tp(&v[k], ')') || tp(&v[k], ']') || tp(&v[k], '}'))) d--;
        else if (k == q || (d == 0 && tp(&v[k], ','))) {
            int a = skip_l(v, k, s), b = k;
            while (b > a && v[b - 1].k == 'l') b--;
            if (b - a >= 2 && v[a].k == 'i' && !tp(&v[a + 1], '.')) {
                char *ty = px_join(x, v, a + 1, b, -1);
                for (int p = 0; p < np; p++) x->tv[pend[p]].type = ty;
                np = 0;
                px_var(x, px_tok(x, &v[a]), ty);
                named = 1;
            } else if (b > a) {
                px_var(x, px_join(x, v, a, b, -1), px_empty(x));
                if (np < 64) pend[np++] = x->ntv - 1;
            }
            s = k + 1;
        }
    }
    if (!named)
        for (int i = 0; i < x->ntv; i++) { x->tv[i].type = x->tv[i].name; x->tv[i].name = px_empty(x); }
}
static void go_cands(Px *x, const Tk *v, int b0, int b1) {
    for (int k = b0; k < b1; k++) {
        if (v[k].k != 'i' || is_kw(&v[k])) continue;
        int call = k + 1 < b1 && tp(&v[k + 1], '(');
        int cb = !call && k + 1 < b1 && (tp(&v[k + 1], ')') || tp(&v[k + 1], ',') || v[k + 1].k == 'l' || tp(&v[k + 1], '}')) && (tp(&v[k - 1], '(') || tp(&v[k - 1], ',') || tp(&v[k - 1], '='));
        if (call || cb) px_cand(x, v[k].s, (size_t)v[k].n, call ? 0 : 1);
    }
}
static int go_struct(Px *x, const Tk *v, int n, int k) {
    int s = skip_l(v, n, k + 1);
    if (v[k].k != 'i' || s >= n || !tis(&v[s], "struct")) return -1;
    int o = skip_l(v, n, s + 1);
    if (o >= n || !tp(&v[o], '{')) return -1;
    int j = close_of(v, n, o), nfl = 0, cap = 0;
    CmVar *fl = NULL;
    for (int a = o + 1, b = a; b <= j; b++) {
        if (b < j && v[b].k != 'l' && !tp(&v[b], ';')) {
            if (tp(&v[b], '{')) b = close_of(v, j, b);
            continue;
        }
        if (b > a) {
            int c = a;
            while (c + 1 < b && v[c].k == 'i' && tp(&v[c + 1], ',')) c += 2;
            if (b - c >= 2 && v[c].k == 'i') {
                char *ty = px_join(x, v, c + 1, b, -1);
                for (int z = a; z <= c; z += 2) add_field(&fl, &nfl, &cap, px_tok(x, &v[z]), ty);
            } else {
                char *ty = px_join(x, v, a, b, -1);
                add_field(&fl, &nfl, &cap, ty, ty);
            }
        }
        a = b + 1;
    }
    px_st(x, px_tok(x, &v[k]), NULL, v[k].line, fl, nfl);
    free(fl);
    return j;
}
static void p_go(Px *x, const Tk *v, int n) {
    for (int i = 0; i < n; i++) {
        if (tp(&v[i], '{')) { i = close_of(v, n, i); continue; }
        if (tis(&v[i], "type")) {
            int k = skip_l(v, n, i + 1);
            if (k < n && tp(&v[k], '(')) {
                int q = paren_fwd(v, n, k);
                for (int z = skip_l(v, q, k + 1); z < q; z = skip_l(v, q, z + 1)) {
                    int j = go_struct(x, v, q, z);
                    if (j >= 0) z = j;
                }
                i = q;
            } else if (k < n) {
                int j = go_struct(x, v, n, k);
                if (j >= 0) i = j;
            }
            continue;
        }
        if (!tis(&v[i], "func")) continue;
        int k = skip_l(v, n, i + 1);
        char recv[96] = "";
        if (k < n && tp(&v[k], '(')) {
            int q = paren_fwd(v, n, k);
            for (int z = k + 1; z < q; z++) if (v[z].k == 'i') snprintf(recv, sizeof(recv), "%.*s.", PAP_MIN(v[z].n, 80), v[z].s);
            k = skip_l(v, n, q + 1);
        }
        if (k + 1 >= n || v[k].k != 'i' || !tp(&v[k + 1], '(')) continue;
        int nm = k, o = k + 1, q = paren_fwd(v, n, o), r = q + 1;
        while (r < n && !tp(&v[r], '{') && v[r].k != 'l') r++;
        if (r >= n || !tp(&v[r], '{')) continue;
        px_begin(x);
        go_params(x, v, o, q);
        int j = close_of(v, n, r);
        go_cands(x, v, r + 1, j);
        char nmb[200];
        snprintf(nmb, sizeof(nmb), "%s%.*s", recv, PAP_MIN(v[nm].n, 150), v[nm].s);
        CmFn *f = px_fn(x, px_lit(x, nmb), px_join(x, v, q + 1, r, -1), v[nm].line, islower((unsigned char)v[nm].s[0]));
        if (f) f->key = px_tok(x, &v[nm]);
        i = j;
    }
}
static int stmt_end(const Tk *v, int n, int a) {
    while (a < n && v[a].k != 'l' && !tp(&v[a], ';')) a++;
    return a;
}
static int f_type(const Tk *t) {
    static const char *const K[] = { "integer", "real", "double", "complex", "logical", "character", "type", "class" };
    for (size_t i = 0; i < PAP_COUNTOF(K); i++) if (tci(t, K[i])) return 1;
    return 0;
}
static void f_decl(Px *x, const Tk *v, int a, int b, CmVar **out, int *n, int *cap) {
    int cc = -1;
    for (int k = a; k + 1 < b; k++) if (tp(&v[k], ':') && tp(&v[k + 1], ':')) { cc = k; break; }
    int te = cc >= 0 ? cc : a + 1;
    if (cc < 0 && a + 1 < b && tp(&v[a + 1], '(')) te = paren_fwd(v, b, a + 1) + 1;
    if (cc < 0 && a + 2 < b && tp(&v[a + 1], '*')) te = a + 3;
    if (cc < 0 && tci(&v[a], "double") && a + 1 < b && tci(&v[a + 1], "precision")) te = a + 2;
    char *ty = px_join(x, v, a, te, -1);
    int first = cc >= 0 ? cc + 2 : te;
    for (int k = first, d = 0; k < b; k++) {
        if (tp(&v[k], '(')) d++;
        else if (tp(&v[k], ')')) d--;
        else if (d == 0 && v[k].k == 'i' && (k == first || tp(&v[k - 1], ','))) add_field(out, n, cap, px_tok(x, &v[k]), ty);
    }
}
static void p_fortran(Px *x, const Tk *v, int n) {
    int in = 0, nest = 0, ist = 0, fnline = 0, cap = 0, nd = 0, scap = 0, nsf = 0, stline = 0;
    char *fname = NULL, *ret = NULL, *res = NULL, *sname = NULL;
    CmVar *dl = NULL, *sf = NULL;
    for (int a = 0; a < n;) {
        a = skip_l(v, n, a);
        while (a < n && tp(&v[a], ';')) a++;
        if (a >= n) break;
        int b = stmt_end(v, n, a);
        int isend = tci(&v[a], "end") || tci(&v[a], "endsubroutine") || tci(&v[a], "endfunction") || tci(&v[a], "endprogram") || tci(&v[a], "endtype");
        if (ist) {
            if (isend && (b - a == 1 || tci(&v[a + 1], "type") || tci(&v[a], "endtype"))) { px_st(x, sname, NULL, stline, sf, nsf); ist = 0; nsf = 0; }
            else if (f_type(&v[a])) f_decl(x, v, a, b, &sf, &nsf, &scap);
            a = b + 1;
            continue;
        }
        int kw = -1;
        for (int k = a; k < b; k++) {
            if (tci(&v[k], "subroutine") || tci(&v[k], "function") || tci(&v[k], "program")) { kw = k; break; }
            if (tp(&v[k], '(')) { k = paren_fwd(v, b, k); continue; }
            if (!(v[k].k == 'i' || v[k].k == 'n' || tp(&v[k], '*') || tp(&v[k], ','))) break;
        }
        int def = !isend && kw >= 0 && kw + 1 < b && v[kw + 1].k == 'i';
        if (in) {
            if (def) nest++;
            else if (isend && nest > 0) nest--;
            else if (isend) {
                for (int p = 0; p < x->ntv; p++)
                    for (int q = 0; q < nd; q++) if (!strcasecmp(x->tv[p].name, dl[q].name)) x->tv[p].type = dl[q].type;
                for (int q = 0; q < nd; q++) if (!strcasecmp(dl[q].name, res ? res : fname)) ret = dl[q].type;
                px_fn(x, fname, ret, fnline, 0);
                in = nd = 0;
            } else {
                if (f_type(&v[a]) && !(b > a + 1 && tp(&v[a + 1], '='))) f_decl(x, v, a, b, &dl, &nd, &cap);
                for (int z = a; z < b; z++) {
                    if (tci(&v[z], "call") && z + 1 < b && v[z + 1].k == 'i') px_cand(x, v[z + 1].s, (size_t)v[z + 1].n, 0);
                    else if (v[z].k == 'i' && z + 1 < b && tp(&v[z + 1], '(')) px_cand(x, v[z].s, (size_t)v[z].n, 0);
                }
            }
            a = b + 1;
            continue;
        }
        if (def) {
            px_begin(x);
            fname = px_tok(x, &v[kw + 1]);
            fnline = v[kw + 1].line;
            ret = kw > a ? px_join(x, v, a, kw, -1) : px_lit(x, tci(&v[kw], "subroutine") ? "subroutine" : tci(&v[kw], "program") ? "program" : "");
            res = NULL;
            if (kw + 2 < b && tp(&v[kw + 2], '(')) {
                int q = paren_fwd(v, b, kw + 2);
                for (int z = kw + 3; z < q; z++) if (v[z].k == 'i') px_var(x, px_tok(x, &v[z]), px_empty(x));
                for (int z = q + 1; z + 2 < b; z++) if (tci(&v[z], "result") && tp(&v[z + 1], '(')) res = px_tok(x, &v[z + 2]);
            }
            in = 1;
            nest = nd = 0;
        } else if (tci(&v[a], "type") && a + 1 < b && !tp(&v[a + 1], '(')) {
            sname = px_tok(x, &v[b - 1]);
            stline = v[a].line;
            ist = 1;
            nsf = 0;
        }
        a = b + 1;
    }
    if (in) px_fn(x, fname, ret, fnline, 0);
    free(dl);
    free(sf);
}
static int ada_mode(const Tk *t) { return tci(t, "in") || tci(t, "out") || tci(t, "access") || tci(t, "aliased") || tci(t, "not") || tci(t, "null") || tci(t, "constant"); }
static void ada_vars(Px *x, const Tk *v, int a, int b, CmVar **out, int *n, int *cap) {
    for (int s = a, k = a, d = 0; k <= b; k++) {
        if (k < b && tp(&v[k], '(')) d++;
        else if (k < b && tp(&v[k], ')')) d--;
        else if (k == b || (d == 0 && tp(&v[k], ';'))) {
            int col = -1;
            for (int z = s; z < k; z++) if (tp(&v[z], ':') && !(z + 1 < k && tp(&v[z + 1], '='))) { col = z; break; }
            if (col > s) {
                int ts = col + 1, te = k;
                while (ts < te && ada_mode(&v[ts])) ts++;
                for (int z = ts; z + 1 < te; z++) if (tp(&v[z], ':') && tp(&v[z + 1], '=')) { te = z; break; }
                char *ty = px_join(x, v, ts, te, -1);
                for (int z = s; z < col; z++) if (v[z].k == 'i') add_field(out, n, cap, px_tok(x, &v[z]), ty);
            }
            s = k + 1;
        }
    }
}
static void p_ada(Px *x, const Tk *v, int n) {
    for (int i = 0; i + 1 < n; i++) {
        if (tci(&v[i], "type") && v[i + 1].k == 'i') {
            int rec = -1;
            for (int k = i + 2; k < n && !tp(&v[k], ';'); k++) if (tci(&v[k], "record")) { rec = k; break; }
            if (rec < 0) continue;
            int e = rec + 1, nfl = 0, cap = 0;
            while (e + 1 < n && !(tci(&v[e], "end") && tci(&v[e + 1], "record"))) e++;
            CmVar *fl = NULL;
            ada_vars(x, v, rec + 1, e, &fl, &nfl, &cap);
            px_st(x, px_tok(x, &v[i + 1]), NULL, v[i].line, fl, nfl);
            free(fl);
            i = e;
            continue;
        }
        if (!(tci(&v[i], "procedure") || tci(&v[i], "function")) || v[i + 1].k != 'i') continue;
        int nm = i + 1, k = i + 2;
        while (k + 1 < n && tp(&v[k], '.') && v[k + 1].k == 'i') { nm = k + 1; k += 2; }
        px_begin(x);
        if (k < n && tp(&v[k], '(')) {
            int q = paren_fwd(v, n, k);
            ada_vars(x, v, k + 1, q, &x->tv, &x->ntv, &x->ctv);
            k = q + 1;
        }
        char *ret = NULL;
        if (k < n && tci(&v[k], "return")) {
            int e = k + 1;
            while (e < n && !tci(&v[e], "is") && !tp(&v[e], ';')) e++;
            ret = px_join(x, v, k + 1, e, -1);
            k = e;
        }
        if (k + 1 >= n || !tci(&v[k], "is") || tci(&v[k + 1], "new") || tci(&v[k + 1], "separate") || tci(&v[k + 1], "abstract") || tci(&v[k + 1], "null") || tp(&v[k + 1], '<')) {
            px_begin(x);
            continue;
        }
        int e = k + 1;
        while (e + 2 < n && !(tci(&v[e], "end") && v[e + 1].n == v[nm].n && !strncasecmp(v[e + 1].s, v[nm].s, (size_t)v[nm].n) && tp(&v[e + 2], ';'))) e++;
        for (int z = k + 1; z < e; z++)
            if (v[z].k == 'i' && (tp(&v[z + 1], '(') || tp(&v[z + 1], ';')) && !tci(&v[z], "end") && !tci(&v[z], "null") && !tci(&v[z], "return")) px_cand(x, v[z].s, (size_t)v[z].n, 0);
        px_fn(x, px_tok(x, &v[nm]), ret ? ret : px_lit(x, tci(&v[i], "procedure") ? "procedure" : ""), v[nm].line, 0);
        i = k;
    }
}
static void p_shell(Px *x, const Tk *v, int n) {
    for (int i = 0; i + 3 < n; i++) {
        int nm = -1, k = i;
        if (tis(&v[i], "function") && v[i + 1].k == 'i') { nm = i + 1; k = i + 2; if (k + 1 < n && tp(&v[k], '(') && tp(&v[k + 1], ')')) k += 2; }
        else if (v[i].k == 'i' && tp(&v[i + 1], '(') && tp(&v[i + 2], ')') && (i == 0 || v[i - 1].k == 'l' || tp(&v[i - 1], ';'))) { nm = i; k = i + 3; }
        if (nm < 0) continue;
        k = skip_l(v, n, k);
        if (k >= n || !tp(&v[k], '{')) continue;
        int j = close_of(v, n, k);
        px_begin(x);
        for (int z = k + 1; z < j; z++) {
            if (v[z].k != 'i' || tp(&v[z - 1], '$')) continue;
            const Tk *p = &v[z - 1];
            if (p->k == 'l' || tp(p, ';') || tp(p, '|') || tp(p, '&') || tp(p, '{') || tp(p, '(') || tp(p, '`') || tis(p, "then") || tis(p, "do") || tis(p, "else") || tis(p, "elif") || tp(p, '!'))
                px_cand(x, v[z].s, (size_t)v[z].n, 0);
        }
        px_fn(x, px_tok(x, &v[nm]), px_empty(x), v[nm].line, 0);
        i = j;
    }
}
static void p_asm(Px *x, const Tk *v, int n) {
    static const char *const CALLS[] = { "call", "callq", "calll", "bl", "blx", "bsr", "jsr", "jal", "jmp", "b", "j", "bra", "tail" };
    char *cur = NULL;
    int line = 0;
    for (int a = 0; a < n;) {
        a = skip_l(v, n, a);
        if (a >= n) break;
        int b = stmt_end(v, n, a);
        if (b - a >= 2 && v[a].k == 'i' && tp(&v[a + 1], ':')) {
            const char *s = v[a].s;
            int local = s[0] == '.' || (s[0] == 'L' && v[a].n > 1 && (isupper((unsigned char)s[1]) || isdigit((unsigned char)s[1]) || s[1] == '_')) || (s[0] == 'l' && v[a].n > 1 && s[1] == '_');
            if (!local) {
                if (cur) px_fn(x, cur, px_empty(x), line, 0);
                px_begin(x);
                cur = px_tok(x, &v[a]);
                line = v[a].line;
            }
        } else if (cur && b - a >= 2 && v[a].k == 'i') {
            for (size_t c = 0; c < PAP_COUNTOF(CALLS); c++)
                if (tci(&v[a], CALLS[c]) && v[a + 1].k == 'i') { px_cand(x, v[a + 1].s, (size_t)v[a + 1].n, 0); break; }
        }
        a = b + 1;
    }
    if (cur) px_fn(x, cur, px_empty(x), line, 0);
}
static void p_cmake(Px *x, const Tk *v, int n) {
    for (int i = 0; i + 2 < n; i++) {
        int mac = tci(&v[i], "macro");
        if (!(tci(&v[i], "function") || mac) || !tp(&v[i + 1], '(') || v[i + 2].k != 'i') continue;
        int q = paren_fwd(v, n, i + 1), e = q + 1;
        px_begin(x);
        for (int z = i + 3; z < q; z++) if (v[z].k == 'i') px_var(x, px_tok(x, &v[z]), px_empty(x));
        while (e + 1 < n && !((tci(&v[e], "endfunction") || tci(&v[e], "endmacro")) && tp(&v[e + 1], '('))) e++;
        for (int z = q + 1; z < e; z++) if (v[z].k == 'i' && tp(&v[z + 1], '(')) px_cand(x, v[z].s, (size_t)v[z].n, 0);
        px_fn(x, px_tok(x, &v[i + 2]), px_lit(x, mac ? "macro" : "function"), v[i + 2].line, 0);
        i = e;
    }
}
static void p_make(Px *x, const Tk *v, int n) {
    for (int a = 0; a < n;) {
        a = skip_l(v, n, a);
        if (a >= n) break;
        int b = a;
        while (b < n && v[b].k != 'l') b++;
        if (v[a].bol & 2) { a = b + 1; continue; }
        if (tis(&v[a], "define") && a + 1 < b) {
            int e = b + 1;
            while (e < n && !((v[e].bol & 1) && tis(&v[e], "endef"))) e++;
            px_begin(x);
            for (int z = b; z + 1 < e; z++) if (tis(&v[z], "call") && z > 0 && tp(&v[z - 1], '(') && v[z + 1].k == 'i') px_cand(x, v[z + 1].s, (size_t)v[z + 1].n, 0);
            px_fn(x, px_tok(x, &v[a + 1]), px_lit(x, "define"), v[a].line, 0);
            a = e + 1;
            continue;
        }
        int col = -1;
        for (int z = a; z < b; z++) {
            if (tp(&v[z], '=') || (tp(&v[z], '?') && z + 1 < b && tp(&v[z + 1], '='))) break;
            if (tp(&v[z], ':') && !(z + 1 < b && tp(&v[z + 1], '='))) { col = z; break; }
        }
        for (int t = a; t < col; t++) {
            if (v[t].k != 'i' || v[t].s[0] == '.') continue;
            px_begin(x);
            for (int z = col + 1; z < b && !tp(&v[z], ';'); z++) if (v[z].k == 'i') px_cand(x, v[z].s, (size_t)v[z].n, 0);
            px_fn(x, px_tok(x, &v[t]), px_lit(x, "target"), v[t].line, 0);
        }
        a = b + 1;
    }
}
static int sql_dollar(const Tk *v, int n, int k) { return k + 1 < n && tp(&v[k], '$') && tp(&v[k + 1], '$') && v[k].s + 1 == v[k + 1].s; }
static int sql_name(const Tk *v, int n, int k, int *nm) {
    if (k < n && tci(&v[k], "if")) k += 3;
    *nm = PAP_MIN(k, n - 1);
    while (k + 2 < n && tp(&v[k + 1], '.') && v[k + 2].k == 'i') { k += 2; *nm = k; }
    return k + 1;
}
static void sql_cands(Px *x, const Tk *v, int a, int b) {
    for (int z = a; z < b; z++) {
        if (v[z].k != 'i') continue;
        if (z + 1 < b && tp(&v[z + 1], '(')) px_cand(x, v[z].s, (size_t)v[z].n, 0);
        if ((tci(&v[z], "from") || tci(&v[z], "join") || tci(&v[z], "into") || tci(&v[z], "update") || tci(&v[z], "table") || tci(&v[z], "on")) && z + 1 < b && v[z + 1].k == 'i') {
            int nm;
            sql_name(v, b, z + 1, &nm);
            px_cand(x, v[nm].s, (size_t)v[nm].n, 2);
        }
    }
}
static void p_sql(Px *x, const Tk *v, int n) {
    static const char *const SKIP[] = { "or", "replace", "temp", "temporary", "unlogged", "materialized", "global", "local", "definer", "algorithm", "sql", "security", "recursive" };
    static const char *const CON[] = { "primary", "foreign", "constraint", "unique", "check", "key", "index", "exclude" };
    for (int a = 0; a < n;) {
        int b = a, dol = 0;
        for (; b < n; b++) {
            if (sql_dollar(v, n, b)) { dol = !dol; b++; continue; }
            if (!dol && tp(&v[b], ';')) break;
        }
        if (a < b && tci(&v[a], "create")) {
            int k = a + 1;
            for (int more = 1; more && k < b;) {
                more = tp(&v[k], '=');
                for (size_t q = 0; q < PAP_COUNTOF(SKIP) && !more; q++) more = tci(&v[k], SKIP[q]);
                if (more) k++;
            }
            int nm = 0, kind = k >= b ? 0 : tci(&v[k], "table") ? 1 : tci(&v[k], "function") || tci(&v[k], "procedure") ? 2 : tci(&v[k], "view") ? 3 : tci(&v[k], "trigger") ? 4 : 0;
            int p = kind ? sql_name(v, b, k + 1, &nm) : b;
            if (kind == 1 && p < b && tp(&v[p], '(')) {
                int q = paren_fwd(v, b, p), nfl = 0, cap = 0;
                CmVar *fl = NULL;
                for (int s = p + 1, z = s, d = 0; z <= q; z++) {
                    if (z < q && tp(&v[z], '(')) d++;
                    else if (z < q && tp(&v[z], ')')) d--;
                    else if (z == q || (d == 0 && tp(&v[z], ','))) {
                        if (z > s) {
                            int con = 0, ref = -1;
                            for (size_t c = 0; c < PAP_COUNTOF(CON) && !con; c++) con = tci(&v[s], CON[c]);
                            for (int r = s; r < z; r++) if (tci(&v[r], "references")) ref = r;
                            if (!con) add_field(&fl, &nfl, &cap, px_tok(x, &v[s]), px_join(x, v, s + 1, z, -1));
                            else if (ref >= 0) add_field(&fl, &nfl, &cap, px_lit(x, "foreign key"), px_join(x, v, ref, z, -1));
                        }
                        s = z + 1;
                    }
                }
                px_st(x, px_tok(x, &v[nm]), NULL, v[nm].line, fl, nfl);
                free(fl);
            } else if (kind >= 2) {
                px_begin(x);
                char *ret = px_lit(x, kind == 3 ? "view" : kind == 4 ? "trigger" : "");
                if (kind == 2 && p < b && tp(&v[p], '(')) {
                    int q = paren_fwd(v, b, p);
                    for (int s = p + 1, z = s, d = 0; z <= q; z++) {
                        if (z < q && tp(&v[z], '(')) d++;
                        else if (z < q && tp(&v[z], ')')) d--;
                        else if (z == q || (d == 0 && tp(&v[z], ','))) {
                            int c = s;
                            while (c < z && (tci(&v[c], "in") || tci(&v[c], "out") || tci(&v[c], "inout") || tci(&v[c], "variadic"))) c++;
                            if (z - c >= 2) px_var(x, px_tok(x, &v[c]), px_join(x, v, c + 1, z, -1));
                            else if (z > c) px_var(x, px_empty(x), px_join(x, v, c, z, -1));
                            s = z + 1;
                        }
                    }
                    p = q + 1;
                    for (int z = p; z + 1 < b; z++)
                        if (tci(&v[z], "returns")) {
                            int e = z + 1;
                            while (e < b && !tci(&v[e], "as") && !tci(&v[e], "language") && !tp(&v[e], '$') && !tci(&v[e], "begin")) e++;
                            ret = px_join(x, v, z + 1, e, -1);
                            break;
                        }
                }
                for (int z = p; z + 2 < b && kind == 4; z++) if (tci(&v[z], "execute") && v[z + 2].k == 'i') px_cand(x, v[z + 2].s, (size_t)v[z + 2].n, 0);
                sql_cands(x, v, p, b);
                px_fn(x, px_tok(x, &v[nm]), ret, v[nm].line, 0);
            }
        }
        a = b + 1;
    }
}
static void p_latex(Px *x, const Tk *v, int n) {
    for (int i = 0; i + 1 < n; i++) {
        int def = tis(&v[i], "\\def") || tis(&v[i], "\\gdef") || tis(&v[i], "\\edef"), env = tis(&v[i], "\\newenvironment");
        int nc = env || tis(&v[i], "\\newcommand") || tis(&v[i], "\\renewcommand") || tis(&v[i], "\\providecommand") || tis(&v[i], "\\DeclareRobustCommand");
        if (!def && !nc) continue;
        int k = i + 1, nm = -1;
        if (k < n && tp(&v[k], '*')) k++;
        if (k < n && tp(&v[k], '{')) { if (k + 1 < n && v[k + 1].k == 'i') nm = k + 1; k = close_of(v, n, k) + 1; }
        else if (k < n && v[k].k == 'i') nm = k++;
        if (nm < 0) continue;
        px_begin(x);
        if (k + 2 < n && tp(&v[k], '[') && v[k + 1].k == 'n') {
            int na = atoi(v[k + 1].s);
            for (int a = 1; a <= na && a <= 9; a++) { char b[4]; snprintf(b, sizeof(b), "#%d", a); px_var(x, px_lit(x, b), px_empty(x)); }
            k += 3;
            if (k < n && tp(&v[k], '[')) while (k < n && !tp(&v[k], ']')) k++;
            if (k < n && tp(&v[k], ']')) k++;
        }
        while (def && k < n && !tp(&v[k], '{')) k++;
        int j = k;
        for (int g = 0; g < 2 && j < n && tp(&v[j], '{'); g++) {
            int e = close_of(v, n, j);
            for (int z = j + 1; z < e; z++) if (v[z].k == 'i' && v[z].s[0] == '\\') px_cand(x, v[z].s, (size_t)v[z].n, 0);
            j = e + 1;
            if (!env) break;
        }
        px_fn(x, px_tok(x, &v[nm]), px_lit(x, env ? "environment" : "macro"), v[nm].line, 0);
        i = PAP_MAX(i, j - 1);
    }
}
typedef void (*Parser)(Px *, const Tk *, int);
static Parser parser_for(const Lang *L, TkCfg *c, const char *path, int *ci) {
    static const struct { const char *id; Parser p; int lines, idm; } P[] = { { "c", p_c, 0, 0 }, { "cpp", p_c, 0, 0 }, { "go", p_go, 1, 0 }, { "fortran", p_fortran, 1, 0 },
                                                                              { "ada", p_ada, 0, 0 }, { "shell", p_shell, 1, 1 }, { "asm", p_asm, 1, 4 }, { "cmake", p_cmake, 0, 0 },
                                                                              { "make", p_make, 1, 2 }, { "sql", p_sql, 0, 0 }, { "latex", p_latex, 0, 3 } };
    for (size_t i = 0; L && L->id && i < PAP_COUNTOF(P); i++) {
        if (strcmp(L->id, P[i].id)) continue;
        memset(c, 0, sizeof(*c));
        for (int k = 0; k < 3; k++) c->lc[k] = L->line[k];
        c->bo = L->bopen;
        c->bc = L->bclose;
        c->q = L->quotes;
        c->pre = L->preproc || i < 2;
        c->lines = P[i].lines;
        c->idm = P[i].idm;
        c->tick = !strcmp(L->id, "ada");
        c->amp = !strcmp(L->id, "fortran");
        const char *dot = strrchr(path, '.');
        c->fixed = c->amp && dot && (!strcasecmp(dot, ".f") || !strcasecmp(dot, ".for") || !strcasecmp(dot, ".f77"));
        for (int k = 0; k < 3 && c->idm == 4; k++) if (c->lc[k] && !strcmp(c->lc[k], "#")) c->lc[k] = NULL;
        *ci = L->ci_kw && strcmp(L->id, "asm") && strcmp(L->id, "sql") ? 1 : !strcmp(L->id, "sql");
        return P[i].p;
    }
    return NULL;
}
int cmap_lang_ok(const char *name) {
    int id = lang_from_name(name), ci;
    TkCfg c;
    return id != LANG_NONE && parser_for(lang_get(id), &c, name, &ci) != NULL;
}
static CmFile *parse_file(const char *abs, long long mt, long long sz) {
    int lid = lang_from_name(abs), ci = 0;
    TkCfg cfg;
    Parser p = lid != LANG_NONE ? parser_for(lang_get(lid), &cfg, abs, &ci) : NULL;
    if (!p || sz < 0 || sz > (256ll << 20)) return NULL;
    FILE *fp = fopen(abs, "rb");
    if (!fp) return NULL;
    char *src = xmalloc((size_t)sz + 1);
    size_t got = fread(src, 1, (size_t)sz, fp);
    fclose(fp);
    src[got] = 0;
    if (memchr(src, 0, PAP_MIN(got, (size_t)4096))) { free(src); return NULL; }
    CmFile *f = xcalloc(1, sizeof(CmFile));
    atomic_store(&f->ref, 1);
    f->abs = xstrdup(abs);
    f->mt = mt;
    f->sz = sz;
    Tk *v = NULL;
    int n = tokenize(src, got, &cfg, &v);
    Px x = { .f = f, .ci = ci, .cpp = !strcmp(lang_get(lid)->id, "cpp") };
    p(&x, v, n);
    free(x.tv);
    free(x.tc);
    free(x.lt);
    free(v);
    free(src);
    return f;
}
typedef struct { CmJob *j; CmFile **out; SMap prev; } ApplyCtx;
static void parse_one(void *ctx, size_t i) {
    ApplyCtx *a = ctx;
    if (atomic_load(&GENC) != a->j->gen) return;
    char p[PATH_MAX * 2];
    snprintf(p, sizeof(p), "%s/%s", a->j->root, a->j->rel[i]);
    struct stat sb;
    if (stat(p, &sb) == 0) {
        long long mt = (long long)sb.st_mtimespec.tv_sec * 1000000000ll + sb.st_mtimespec.tv_nsec;
        int k = smap_get(&a->prev, p, strlen(p));
        CmFile *old = k >= 0 ? a->j->prev[a->prev.id[k]] : NULL;
        if (old && old->mt == mt && old->sz == (long long)sb.st_size) { atomic_fetch_add(&old->ref, 1); a->out[i] = old; }
        else a->out[i] = parse_file(p, mt, (long long)sb.st_size);
    }
    atomic_fetch_add(&NDONE, 1);
}
static void add_edge(CmModel *m, int *ecap, int a, int b, int kind, int *stamp, int *eid) {
    if (stamp[b] == a + 1) {
        if (kind < m->e[eid[b]].kind) m->e[eid[b]].kind = kind;
        return;
    }
    stamp[b] = a + 1;
    eid[b] = m->ne;
    PAP_GROW(m->e, *ecap, m->ne + 1);
    m->e[m->ne++] = (CmEdge){ a, b, kind };
}
static void type_links(CmModel *m, int *ecap, int a, const char *t, int *stamp, int *eid) {
    for (const char *p = t; *p;) {
        if (!(isalnum((unsigned char)*p) || *p == '_' || (unsigned char)*p >= 0x80)) { p++; continue; }
        const char *s = p;
        while (*p && (isalnum((unsigned char)*p) || *p == '_' || (unsigned char)*p >= 0x80)) p++;
        size_t l = (size_t)(p - s);
        int k = smap_get(&m->sm, s, l);
        if (k < 0 && l < 200) {
            char low[208];
            for (size_t i = 0; i < l; i++) low[i] = (char)tolower((unsigned char)s[i]);
            k = smap_get(&m->sm, low, l);
        }
        int b = k >= 0 ? m->nfn + m->sm.id[k] : -1;
        if (b >= 0 && b != a) add_edge(m, ecap, a, b, a < m->nfn ? 2 : 3, stamp, eid);
    }
}
static int resolve(const CmModel *m, const char *s, int file) {
    int k = smap_get(&m->fm, s, strlen(s));
    if (k < 0 && s[0] == '_') k = smap_get(&m->fm, s + 1, strlen(s + 1));
    int best = -1, any = k >= 0 ? m->fm.id[k] : -1;
    for (int c = 0; k >= 0 && c < 200000; k = m->fm.next[k], c++) {
        const CmFn *f = &m->fn[m->fm.id[k]];
        if (f->file == file) return m->fm.id[k];
        if (!f->st && best < 0) best = m->fm.id[k];
    }
    return best >= 0 ? best : any;
}
static void csr(int nv, const CmEdge *e, int ne, int side, int **off, int **idx) {
    int *o = xcalloc((size_t)nv + 2, sizeof(int)), *ix = xmalloc(sizeof(int) * (size_t)PAP_MAX(ne, 1)), *fill = xmalloc(sizeof(int) * ((size_t)nv + 1));
    for (int i = 0; i < ne; i++) o[(side ? e[i].b : e[i].a) + 1]++;
    for (int i = 0; i < nv; i++) o[i + 1] += o[i];
    memcpy(fill, o, sizeof(int) * ((size_t)nv + 1));
    for (int i = 0; i < ne; i++) ix[fill[side ? e[i].b : e[i].a]++] = i;
    free(fill);
    *off = o;
    *idx = ix;
}
static void cm_free(CmModel *m) {
    if (!m) return;
    for (int i = 0; i < m->nfile; i++) { free(m->rel[i]); file_unref(m->f[i]); }
    free(m->rel);
    free(m->f);
    free(m->fn);
    free(m->st);
    free(m->e);
    free(m->oo);
    free(m->oe);
    free(m->io);
    free(m->ie);
    free(m->fo);
    free(m->fv);
    free(m->pp);
    free(m->pc);
    smap_free(&m->fm);
    smap_free(&m->sm);
    free(m);
}
static void cm_publish(void *arg);
static void cm_resolve(CmModel *m) {
    int n = m->nfile, a = 0, b = 0, ecap = 0;
    for (int i = 0; i < n; i++) if (m->f[i]) { m->nfn += m->f[i]->nfn; m->nst += m->f[i]->nst; }
    m->fn = xmalloc(sizeof(CmFn) * (size_t)PAP_MAX(m->nfn, 1));
    m->st = xmalloc(sizeof(CmSt) * (size_t)PAP_MAX(m->nst, 1));
    for (int i = 0; i < n; i++) {
        if (!m->f[i]) continue;
        for (int k = 0; k < m->f[i]->nfn; k++) { m->fn[a] = m->f[i]->fn[k]; m->fn[a++].file = i; }
        for (int k = 0; k < m->f[i]->nst; k++) { m->st[b] = m->f[i]->st[k]; m->st[b++].file = i; }
    }
    for (int i = 0; i < m->nfn; i++) smap_add(&m->fm, m->fn[i].key, i);
    for (int i = 0; i < m->nst; i++) {
        smap_add(&m->sm, m->st[i].key, i);
        if (m->st[i].tag && strcmp(m->st[i].tag, m->st[i].name)) smap_add(&m->sm, m->st[i].tag, i);
    }
    int nv = m->nfn + m->nst;
    int *stamp = xcalloc((size_t)PAP_MAX(nv, 1), sizeof(int)), *eid = xcalloc((size_t)PAP_MAX(nv, 1), sizeof(int));
    for (int i = 0; i < m->nfn; i++) {
        const CmFn *f = &m->fn[i];
        for (int k = 0; k < f->nc; k++) {
            int g = -1;
            if (f->c[k].kind == 2) {
                int s = smap_get(&m->sm, f->c[k].name, strlen(f->c[k].name));
                if (s >= 0) g = m->nfn + m->sm.id[s];
            } else g = resolve(m, f->c[k].name, f->file);
            if (g >= 0 && !(g == i && f->c[k].kind)) add_edge(m, &ecap, i, g, f->c[k].kind, stamp, eid);
        }
        type_links(m, &ecap, i, f->ret, stamp, eid);
        for (int k = 0; k < f->nv; k++) type_links(m, &ecap, i, f->v[k].type, stamp, eid);
    }
    for (int i = 0; i < m->nst; i++)
        for (int k = 0; k < m->st[i].nv; k++) type_links(m, &ecap, m->nfn + i, m->st[i].v[k].type, stamp, eid);
    free(stamp);
    free(eid);
    csr(nv, m->e, m->ne, 0, &m->oo, &m->oe);
    csr(nv, m->e, m->ne, 1, &m->io, &m->ie);
    m->fo = xcalloc((size_t)n + 2, sizeof(int));
    m->fv = xmalloc(sizeof(int) * (size_t)PAP_MAX(nv, 1));
    for (int i = 0; i < nv; i++) m->fo[(i < m->nfn ? m->fn[i].file : m->st[i - m->nfn].file) + 1]++;
    for (int i = 0; i < n; i++) m->fo[i + 1] += m->fo[i];
    int *fill = xmalloc(sizeof(int) * ((size_t)n + 1));
    memcpy(fill, m->fo, sizeof(int) * ((size_t)n + 1));
    for (int i = 0; i < nv; i++) m->fv[fill[i < m->nfn ? m->fn[i].file : m->st[i - m->nfn].file]++] = i;
    free(fill);
}
static int ll_cmp(const void *a, const void *b) {
    long long x = *(const long long *)a, y = *(const long long *)b;
    return (x > y) - (x < y);
}
static void project_pairs(CmModel *m) {
    if (m->pp) return;
    m->npp = 0;
    long long *k = xmalloc(sizeof(long long) * (size_t)PAP_MAX(m->ne, 1));
    int n = 0;
    for (int i = 0; i < m->ne; i++) {
        if (m->e[i].kind >= 2) continue;
        int fa = m->fn[m->e[i].a].file, fb = m->fn[m->e[i].b].file;
        if (fa != fb) k[n++] = ((long long)fa << 32) | (unsigned)fb;
    }
    qsort(k, (size_t)n, sizeof(long long), ll_cmp);
    m->pp = xmalloc(sizeof(long long) * (size_t)PAP_MAX(n, 1));
    m->pc = xmalloc(sizeof(int) * (size_t)PAP_MAX(n, 1));
    for (int i = 0; i < n; i++) {
        if (m->npp && m->pp[m->npp - 1] == k[i]) { m->pc[m->npp - 1]++; continue; }
        m->pp[m->npp] = k[i];
        m->pc[m->npp++] = 1;
    }
    for (int i = 0; i < m->npp; i++) k[i] = ((long long)(0x7fffffff - m->pc[i]) << 32) | (unsigned)i;
    qsort(k, (size_t)m->npp, sizeof(long long), ll_cmp);
    long long *np = xmalloc(sizeof(long long) * (size_t)PAP_MAX(m->npp, 1));
    int *nc = xmalloc(sizeof(int) * (size_t)PAP_MAX(m->npp, 1));
    for (int i = 0; i < m->npp; i++) { int o = (int)(k[i] & 0xffffffff); np[i] = m->pp[o]; nc[i] = m->pc[o]; }
    free(m->pp);
    free(m->pc);
    m->pp = np;
    m->pc = nc;
    free(k);
}
static void cm_job(void *arg) {
    CmJob *j = arg;
    CmModel *m = xcalloc(1, sizeof(CmModel));
    m->rel = j->rel;
    m->nfile = j->n;
    m->f = xcalloc((size_t)j->n + 1, sizeof(CmFile *));
    ApplyCtx ac = { j, m->f, { 0 } };
    for (int i = 0; i < j->nprev; i++) smap_add(&ac.prev, j->prevabs[i], i);
    atomic_store(&NDONE, 0);
    atomic_store(&NTOTAL, j->n);
    dispatch_apply_f((size_t)j->n, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &ac, parse_one);
    smap_free(&ac.prev);
    for (int i = 0; i < j->nprev; i++) { file_unref(j->prev[i]); free(j->prevabs[i]); }
    free(j->prev);
    free(j->prevabs);
    int cancelled = atomic_load(&GENC) != j->gen;
    free(j);
    if (cancelled) { cm_free(m); m = NULL; }
    else { cm_resolve(m); project_pairs(m); }
    dispatch_async_f(dispatch_get_main_queue(), m, cm_publish);
}
static void add_rel(CmJob *j, int *cap, const char *r) {
    PAP_GROW(j->rel, *cap, j->n + 1);
    j->rel[j->n++] = xstrdup(r);
}
static void cm_start(void) {
    lang_count();
    if (atomic_load(&BUSY)) { atomic_fetch_add(&GENC, 1); RERUN = 1; return; }
    atomic_store(&BUSY, 1);
    CmJob *j = xcalloc(1, sizeof(CmJob));
    j->gen = atomic_load(&GENC);
    int cap = 0;
    if (G.proj) {
        snprintf(j->root, sizeof(j->root), "%s", G.proj->root);
        for (uint32_t i = 0; i < G.proj->nfiles; i++) {
            const char *r = proj_rel(G.proj, G.proj->files[i]);
            if (cmap_lang_ok(r)) add_rel(j, &cap, r);
        }
    } else if (SRC[0]) {
        snprintf(j->root, sizeof(j->root), "%s", SRC);
        char *sl = strrchr(j->root, '/');
        if (sl) *sl = 0;
        DIR *dir = opendir(j->root);
        for (struct dirent *de = dir ? readdir(dir) : NULL; de; de = readdir(dir))
            if (de->d_name[0] != '.' && cmap_lang_ok(de->d_name)) add_rel(j, &cap, de->d_name);
        if (dir) closedir(dir);
    }
    if (M && !strcmp(ROOT, j->root)) {
        j->prev = xcalloc((size_t)M->nfile + 1, sizeof(CmFile *));
        j->prevabs = xcalloc((size_t)M->nfile + 1, sizeof(char *));
        for (int i = 0; i < M->nfile; i++)
            if (M->f[i]) {
                atomic_fetch_add(&M->f[i]->ref, 1);
                j->prev[j->nprev] = M->f[i];
                j->prevabs[j->nprev++] = xstrdup(M->f[i]->abs);
            }
    }
    snprintf(ROOT, sizeof(ROOT), "%s", j->root);
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), j, cm_job);
}
static int find_vertex(const char *name) {
    if (!M || !name[0]) return -1;
    int k = smap_get(&M->fm, name, strlen(name));
    if (k >= 0) return M->fm.id[k];
    k = smap_get(&M->sm, name, strlen(name));
    return k >= 0 ? M->nfn + M->sm.id[k] : -1;
}
static int file_of(const char *path) {
    for (int i = 0; M && path && i < M->nfile; i++) if (M->f[i] && !strcmp(M->f[i]->abs, path)) return i;
    return -1;
}
static void cm_publish(void *arg) {
    atomic_store(&BUSY, 0);
    if (arg) {
        V.nh = V.nn = V.ne = 0;
        cm_free(M);
        M = arg;
        free(V.exp);
        V.exp = xcalloc((size_t)M->nfile + 1, 1);
        free(V.vmap);
        V.vmap = xcalloc((size_t)(M->nfn + M->nst) + 1, sizeof(int));
        V.rm = NULL;
        if (V.want[0]) {
            int c = find_vertex(V.want);
            if (c >= 0) { V.center = c; V.scope = 0; }
            V.want[0] = 0;
        }
        if (V.center >= M->nfn + M->nst) V.center = -1;
        if (V.file < 0 || V.file >= M->nfile) V.file = file_of(SRC);
        if (V.scope == 0 && V.center < 0) V.scope = V.file >= 0 ? 1 : 2;
        if (V.scope == 1 && V.file < 0) V.scope = 2;
        V.dirty = V.fit = 1;
    }
    if (RERUN) { RERUN = 0; cm_start(); }
    plat_redraw();
}
static const char *vname(int vx) { return vx < M->nfn ? M->fn[vx].name : M->st[vx - M->nfn].name; }
static int vfile(int vx) { return vx < M->nfn ? M->fn[vx].file : M->st[vx - M->nfn].file; }
static int frows(int f) { return M->fo[f + 1] - M->fo[f]; }
static int file_item(int f, int row) { return row >= 0 && row < frows(f) ? M->fv[M->fo[f] + row] : -1; }
static int vx_kind(int vx) { return vx < M->nfn ? 0 : 1; }
static int vx_id(int vx) { return vx < M->nfn ? vx : vx - M->nfn; }
static int vx_of(const CmNode *nd) { return nd->kind == 2 ? -1 : nd->kind == 1 ? M->nfn + nd->id : nd->id; }
static int add_node(int kind, int id, int col) {
    if (V.nn >= CM_MAXNODES) return -1;
    PAP_GROW(V.n, V.capn, V.nn + 1);
    V.n[V.nn] = (CmNode){ kind, id, col, 0, 0, 0, 0 };
    if (kind != 2) V.vmap[kind == 1 ? M->nfn + id : id] = V.nn + 1;
    return V.nn++;
}
static int vnode(int vx) { return V.vmap[vx] - 1; }
static int edge_on(const CmEdge *e) { return (e->kind != 1 || (V.opt & 4)) && (e->kind < 2 || (V.opt & 8)); }
static void add_vedge(int a, int b, int kind, int cnt) {
    PAP_GROW(V.e, V.cape, V.ne + 1);
    V.e[V.ne++] = (CmVEdge){ a, b, kind, cnt };
}
static void build_fn(void) {
    add_node(vx_kind(V.center), vx_id(V.center), 0);
    for (int dir = -1; dir <= 1; dir += 2) {
        if ((dir < 0 && !(V.opt & 1)) || (dir > 0 && !(V.opt & 2))) continue;
        int lo = 0, hi = 1;
        const int *off = dir > 0 ? M->oo : M->io, *ix = dir > 0 ? M->oe : M->ie;
        for (int lv = 1; lv <= V.depth; lv++) {
            int start = V.nn;
            for (int u = lo; u < hi; u++) {
                if (lv > 1 && V.n[u].col != dir * (lv - 1)) continue;
                int vx = vx_of(&V.n[u]);
                for (int k = off[vx]; k < off[vx + 1]; k++) {
                    const CmEdge *e = &M->e[ix[k]];
                    int to = dir > 0 ? e->b : e->a;
                    if (edge_on(e) && vnode(to) < 0) add_node(vx_kind(to), vx_id(to), dir * lv);
                }
            }
            lo = start;
            hi = V.nn;
        }
    }
}
static void build_file(void) {
    int f = V.file;
    for (int k = M->fo[f]; k < M->fo[f + 1]; k++) {
        int vx = M->fv[k];
        if (vx < M->nfn || (V.opt & 8)) add_node(vx_kind(vx), vx_id(vx), 0);
    }
    int base = V.nn;
    for (int it = 0, ch = 1; it < 10 && ch; it++) {
        ch = 0;
        for (int u = 0; u < base; u++) {
            int vx = vx_of(&V.n[u]);
            for (int k = M->oo[vx]; k < M->oo[vx + 1]; k++) {
                const CmEdge *e = &M->e[M->oe[k]];
                int b = vnode(e->b);
                if (b >= 0 && b != u && edge_on(e) && V.n[b].col < V.n[u].col + 1 && V.n[u].col < 10) { V.n[b].col = V.n[u].col + 1; ch = 1; }
            }
        }
    }
    int mx = 0;
    for (int i = 0; i < V.nn; i++) mx = PAP_MAX(mx, V.n[i].col);
    for (int u = 0; u < base; u++) {
        int vx = vx_of(&V.n[u]);
        for (int k = M->oo[vx]; k < M->oo[vx + 1] && (V.opt & 2) && vx < M->nfn; k++) {
            const CmEdge *e = &M->e[M->oe[k]];
            if (edge_on(e) && vfile(e->b) != f && vnode(e->b) < 0) add_node(e->b < M->nfn ? 3 : 1, vx_id(e->b), mx + 1);
        }
        for (int k = M->io[vx]; k < M->io[vx + 1] && (V.opt & 1); k++) {
            const CmEdge *e = &M->e[M->ie[k]];
            if (edge_on(e) && e->a < M->nfn && vfile(e->a) != f && vnode(e->a) < 0) add_node(3, e->a, -1);
        }
    }
}
static void build_project(void) {
    int *fn = xcalloc((size_t)M->nfile + 1, sizeof(int));
    for (int f = 0; f < M->nfile; f++) if (frows(f)) fn[f] = add_node(2, f, 0) + 1;
    for (int i = 0; i < M->npp; i++) {
        int a = fn[(int)(M->pp[i] >> 32)] - 1, b = fn[(int)(M->pp[i] & 0xffffffff)] - 1;
        if (a >= 0 && b >= 0) add_vedge(a, b, 0, M->pc[i]);
    }
    free(fn);
}
static int node_rows(const CmNode *nd) {
    if (nd->kind == 3) return 0;
    if (nd->kind == 2) return V.exp[nd->id] ? PAP_MIN(frows(nd->id), CM_FILEROWS) : 1;
    if (!(V.opt & 16)) return 0;
    int nv = nd->kind == 0 ? M->fn[nd->id].nv : M->st[nd->id].nv;
    return PAP_MAX(1, PAP_MIN(nv, CM_MAXROWS));
}
static void build_adj(void) {
    free(V.eo);
    free(V.eadj);
    free(V.emark);
    V.emark = xcalloc((size_t)V.ne + 1, 1);
    V.eo = xcalloc((size_t)V.nn + 2, sizeof(int));
    V.eadj = xmalloc(sizeof(int) * (size_t)PAP_MAX(V.ne * 2, 1));
    for (int i = 0; i < V.ne; i++) { V.eo[V.e[i].a + 1]++; V.eo[V.e[i].b + 1]++; }
    for (int i = 0; i < V.nn; i++) V.eo[i + 1] += V.eo[i];
    int *fill = xmalloc(sizeof(int) * ((size_t)V.nn + 1));
    memcpy(fill, V.eo, sizeof(int) * ((size_t)V.nn + 1));
    for (int i = 0; i < V.ne; i++) { V.eadj[fill[V.e[i].a]++] = i; V.eadj[fill[V.e[i].b]++] = i; }
    free(fill);
}
static double *KEY;
static int key_sort(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    if (KEY[x] != KEY[y]) return KEY[x] < KEY[y] ? -1 : 1;
    return (x > y) - (x < y);
}
static int y_sort(const void *a, const void *b) {
    double x = V.n[*(const int *)a].y, y = V.n[*(const int *)b].y;
    return (x > y) - (x < y);
}
static int slot_of(const CmNode *nd) { return (int)floor((nd->x + 1) / CM_STRIDE); }
static void index_nodes(void) {
    int lo = 0, hi = 0;
    for (int i = 0; i < V.nn; i++) {
        int s = slot_of(&V.n[i]);
        lo = i ? PAP_MIN(lo, s) : s;
        hi = i ? PAP_MAX(hi, s) : s;
    }
    V.ncol = V.nn ? hi - lo + 1 : 0;
    V.col0 = lo;
    free(V.colof);
    free(V.colix);
    V.colof = xcalloc((size_t)V.ncol + 2, sizeof(int));
    V.colix = xmalloc(sizeof(int) * (size_t)PAP_MAX(V.nn, 1));
    for (int i = 0; i < V.nn; i++) V.colof[slot_of(&V.n[i]) - lo + 1]++;
    for (int c = 0; c < V.ncol; c++) V.colof[c + 1] += V.colof[c];
    int *fill = xmalloc(sizeof(int) * ((size_t)V.ncol + 1));
    memcpy(fill, V.colof, sizeof(int) * ((size_t)V.ncol + 1));
    for (int i = 0; i < V.nn; i++) V.colix[fill[slot_of(&V.n[i]) - lo]++] = i;
    free(fill);
    for (int c = 0; c < V.ncol; c++) qsort(V.colix + V.colof[c], (size_t)(V.colof[c + 1] - V.colof[c]), sizeof(int), y_sort);
    free(V.vis);
    free(V.visl);
    free(V.act);
    V.act = xmalloc(sizeof(int) * (size_t)PAP_MAX(V.nn, 1));
    V.vis = xcalloc((size_t)V.nn + 1, 1);
    V.visl = xmalloc(sizeof(int) * (size_t)PAP_MAX(V.nn, 1));
}
static void cm_layout(void) {
    for (int i = 0; i < V.nn; i++) {
        CmNode *nd = &V.n[i];
        int r = node_rows(nd);
        nd->w = nd->kind == 3 ? CM_EXTW : CM_BOXW;
        nd->h = nd->kind == 3 ? 26 : 26 + r * 18 + (r ? 4 : 0);
    }
    build_adj();
    if (V.scope == 2) {
        int cols = 1;
        while ((long long)cols * cols < V.nn) cols++;
        double y = 0;
        for (int r = 0; (long long)r * cols < V.nn; r++) {
            double h = 0;
            for (int k = 0; k < cols && r * cols + k < V.nn; k++) {
                CmNode *nd = &V.n[r * cols + k];
                nd->x = k * (double)CM_STRIDE;
                nd->y = y;
                h = PAP_MAX(h, nd->h);
            }
            y += h + 60;
        }
        index_nodes();
        return;
    }
    int lo = 0, hi = 0;
    for (int i = 0; i < V.nn; i++) { lo = PAP_MIN(lo, V.n[i].col); hi = PAP_MAX(hi, V.n[i].col); }
    int nc = hi - lo + 1;
    int *off = xcalloc((size_t)nc + 2, sizeof(int)), *ord = xmalloc(sizeof(int) * (size_t)PAP_MAX(V.nn, 1)), *fill = xmalloc(sizeof(int) * ((size_t)nc + 1));
    for (int i = 0; i < V.nn; i++) off[V.n[i].col - lo + 1]++;
    for (int c = 0; c < nc; c++) off[c + 1] += off[c];
    memcpy(fill, off, sizeof(int) * ((size_t)nc + 1));
    for (int i = 0; i < V.nn; i++) ord[fill[V.n[i].col - lo]++] = i;
    free(fill);
    KEY = xcalloc((size_t)V.nn + 1, sizeof(double));
    double *pos = xcalloc((size_t)V.nn + 1, sizeof(double));
    int seq[256], ns = 0;
    seq[ns++] = 0;
    for (int c = 1; c <= hi && ns < 256; c++) seq[ns++] = c;
    for (int c = -1; c >= lo && ns < 256; c--) seq[ns++] = c;
    for (int s = 0; s < ns; s++) {
        int c = seq[s], ref = c > 0 ? c - 1 : c + 1, a = off[c - lo], b = off[c - lo + 1];
        for (int k = a; k < b; k++) {
            int u = ord[k], cnt = 0;
            double sum = 0;
            for (int q = V.eo[u]; q < V.eo[u + 1] && c; q++) {
                const CmVEdge *e = &V.e[V.eadj[q]];
                int o = e->a == u ? e->b : e->a;
                if (V.n[o].col == ref) { sum += pos[o]; cnt++; }
            }
            KEY[u] = cnt ? sum / cnt : 1e15;
        }
        qsort(ord + a, (size_t)(b - a), sizeof(int), key_sort);
        double tot = 0;
        for (int k = a; k < b; k++) tot += V.n[ord[k]].h + 24;
        double y = -tot / 2;
        for (int k = a; k < b; k++) {
            CmNode *nd = &V.n[ord[k]];
            nd->x = (double)(c - lo) * CM_STRIDE;
            nd->y = y;
            pos[ord[k]] = k - a;
            y += nd->h + 24;
        }
    }
    free(off);
    free(ord);
    free(KEY);
    free(pos);
    KEY = NULL;
    index_nodes();
}
static void cm_fit(void) {
    if (!V.nn || V.cv.w <= 0) return;
    double ax = 1e18, ay = 1e18, bx = -1e18, by = -1e18;
    for (int i = 0; i < V.nn; i++) {
        ax = PAP_MIN(ax, V.n[i].x);
        ay = PAP_MIN(ay, V.n[i].y);
        bx = PAP_MAX(bx, V.n[i].x + V.n[i].w);
        by = PAP_MAX(by, V.n[i].y + V.n[i].h);
    }
    V.zoom = PAP_CLAMP(PAP_MIN((V.cv.w - 60) / PAP_MAX(bx - ax, 1.0), (V.cv.h - 60) / PAP_MAX(by - ay, 1.0)), 1e-5, 1.0);
    V.ox = V.cv.w / 2 - (ax + bx) / 2 * V.zoom;
    V.oy = V.cv.h / 2 - (ay + by) / 2 * V.zoom;
}
static void cm_build(void) {
    for (int i = 0; i < V.nn; i++) if (V.n[i].kind != 2) V.vmap[vx_of(&V.n[i])] = 0;
    V.nn = V.ne = 0;
    V.hov = V.sel = -1;
    if (V.scope == 0 && V.center >= 0) build_fn();
    else if (V.scope == 1 && V.file >= 0) build_file();
    else if (V.scope == 2) build_project();
    for (int u = 0; u < V.nn && V.scope != 2; u++) {
        int vx = vx_of(&V.n[u]);
        for (int k = M->oo[vx]; k < M->oo[vx + 1]; k++) {
            const CmEdge *e = &M->e[M->oe[k]];
            int b = vnode(e->b);
            if (b < 0 || !edge_on(e) || (V.n[u].kind == 3 && V.n[b].kind == 3) || (V.scope == 0 && V.n[b].col != V.n[u].col + 1)) continue;
            add_vedge(u, b, e->kind, 1);
        }
    }
    cm_layout();
}
static int cull(double wx0, double wy0, double wx1, double wy1, int *out, int cap) {
    int n = 0, s0 = PAP_MAX(0, (int)floor((wx0 - CM_BOXW) / CM_STRIDE) - V.col0), s1 = PAP_MIN(V.ncol - 1, (int)floor((wx1 + 1) / CM_STRIDE) - V.col0);
    for (int s = s0; s <= s1; s++) {
        int a = V.colof[s], b = V.colof[s + 1], lo = a, hi = b;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            const CmNode *nd = &V.n[V.colix[mid]];
            if (nd->y + nd->h < wy0) lo = mid + 1;
            else hi = mid;
        }
        for (int k = PAP_MAX(a, lo - 32); k < b; k++) {
            const CmNode *nd = &V.n[V.colix[k]];
            if (nd->y > wy1 && k >= lo) break;
            if (nd->x > wx1 || nd->x + nd->w < wx0 || nd->y > wy1 || nd->y + nd->h < wy0) continue;
            if (n < cap) out[n] = V.colix[k];
            n++;
        }
    }
    return n;
}
static void sig_of(int fi, char *out, size_t cap) {
    const CmFn *f = &M->fn[fi];
    size_t k = (size_t)snprintf(out, cap, "%s%s%s(", f->ret, f->ret[0] ? " " : "", f->name);
    for (int i = 0; i < f->nv && k + 4 < cap; i++) {
        const char *t = f->v[i].type;
        int star = t[0] && t[strlen(t) - 1] == '*';
        k += (size_t)snprintf(out + k, cap - k, "%s%s%s%s", i ? ", " : "", t, star || !f->v[i].name[0] || !t[0] ? "" : " ", f->v[i].name);
    }
    if (k + 2 < cap) snprintf(out + k, cap - k, ")");
}
static int deg(int vx, int out, int structs) {
    const int *off = out ? M->oo : M->io, *ix = out ? M->oe : M->ie;
    int n = 0;
    for (int k = off[vx]; k < off[vx + 1]; k++) n += structs ? M->e[ix[k]].kind == 2 : M->e[ix[k]].kind < 2;
    return n;
}
static void card_text(int ni, char *o, size_t cap) {
    const CmNode *nd = &V.n[ni];
    size_t k = 0;
    o[0] = 0;
    if (nd->kind == 2) {
        int nf = 0, out = 0, in = 0;
        for (int q = M->fo[nd->id]; q < M->fo[nd->id + 1]; q++) nf += M->fv[q] < M->nfn;
        for (int q = V.eo[ni]; q < V.eo[ni + 1]; q++) {
            const CmVEdge *e = &V.e[V.eadj[q]];
            if (e->a == ni) out += e->cnt;
            else in += e->cnt;
        }
        snprintf(o, cap, "%s\n%d functions · %d structs\nCalls out: %d · calls in: %d\nClick to open or close · double-click opens the file", M->rel[nd->id], nf, frows(nd->id) - nf, out, in);
        return;
    }
    if (nd->kind == 1) {
        const CmSt *s = &M->st[nd->id];
        k = (size_t)snprintf(o, cap, "struct %s\n%s:%d\n", s->name, M->rel[s->file], s->line);
        for (int i = 0; i < s->nv && i < 14 && k + 8 < cap; i++) k += (size_t)snprintf(o + k, cap - k, "  %s — %s\n", s->v[i].name, s->v[i].type);
        if (s->nv > 14 && k + 8 < cap) k += (size_t)snprintf(o + k, cap - k, "  …and %d more\n", s->nv - 14);
        if (k + 8 < cap) snprintf(o + k, cap - k, "Used by %d functions", deg(M->nfn + nd->id, 0, 1));
        return;
    }
    const CmFn *f = &M->fn[nd->id];
    char sig[600];
    sig_of(nd->id, sig, sizeof(sig));
    k = (size_t)snprintf(o, cap, "%s\nInputs:%s\n", sig, f->nv ? "" : " none");
    for (int i = 0; i < f->nv && i < 14 && k + 8 < cap; i++) k += (size_t)snprintf(o + k, cap - k, "  %s — %s\n", f->v[i].name[0] ? f->v[i].name : "(unnamed)", f->v[i].type[0] ? f->v[i].type : "—");
    if (k + 8 < cap) snprintf(o + k, cap - k, "Output: %s\n%s:%d · %d callers · %d callees%s", f->ret[0] ? f->ret : "—", M->rel[f->file], f->line, deg(nd->id, 0, 0), deg(nd->id, 1, 0), f->st ? " · static" : "");
}
static int node_hit(double x, double y, int *row) {
    *row = -1;
    if (!M || !in_rect(V.cv, x, y) || !V.nn) return -1;
    double wx = (x - V.cv.x - V.ox) / V.zoom, wy = (y - V.cv.y - V.oy) / V.zoom;
    int hit[64], n = PAP_MIN(cull(wx, wy, wx, wy, hit, 64), 64);
    for (int i = n - 1; i >= 0; i--) {
        const CmNode *nd = &V.n[hit[i]];
        if (wx < nd->x || wx > nd->x + nd->w || wy < nd->y || wy > nd->y + nd->h) continue;
        if (wy > nd->y + 26) *row = (int)((wy - nd->y - 26) / 18);
        return hit[i];
    }
    return -1;
}
static void arrow_head(CGContextRef c, double x, double y, double dx, double dy, uint32_t col, double a) {
    double l = hypot(dx, dy);
    if (l < 1e-6) return;
    dx /= l;
    dy /= l;
    fillc(c, col, a);
    CGContextMoveToPoint(c, x, y);
    CGContextAddLineToPoint(c, x - dx * 9 - dy * 4, y - dy * 9 + dx * 4);
    CGContextAddLineToPoint(c, x - dx * 9 + dy * 4, y - dy * 9 - dx * 4);
    CGContextClosePath(c);
    CGContextFillPath(c);
}
static void edge_pts(const CmVEdge *e, double *p) {
    const CmNode *a = &V.n[e->a], *b = &V.n[e->b];
    p[1] = V.scope == 2 ? a->y + a->h / 2 : a->y + 13;
    p[5] = V.scope == 2 ? b->y + b->h / 2 : b->y + 13;
    if (b->x > a->x + a->w) { p[0] = a->x + a->w; p[4] = b->x; p[2] = p[0] + PAP_MAX(40.0, (p[4] - p[0]) / 2); p[3] = p[4] - PAP_MAX(40.0, (p[4] - p[0]) / 2); }
    else if (b->x + b->w < a->x) { p[0] = a->x; p[4] = b->x + b->w; p[2] = p[0] - PAP_MAX(40.0, (p[0] - p[4]) / 2); p[3] = p[4] + PAP_MAX(40.0, (p[0] - p[4]) / 2); }
    else { p[0] = a->x + a->w; p[4] = b->x + b->w; p[2] = p[0] + 70; p[3] = p[4] + 70; }
}
static void draw_edge(CGContextRef c, const CmVEdge *e, int label) {
    int hot = V.hov >= 0 && (e->a == V.hov || e->b == V.hov), sel = V.sel >= 0 && (e->a == V.sel || e->b == V.sel);
    double al = V.hov >= 0 || V.sel >= 0 ? (hot || sel ? 1.0 : 0.18) : V.scope == 2 ? 0.45 : 0.8, p[6];
    edge_pts(e, p);
    uint32_t col = e->kind >= 2 ? 0x2a9d8f : 0x3b74dc;
    CGContextSaveGState(c);
    strokec(c, col, al);
    CGContextSetLineWidth(c, V.scope == 2 ? 1 + log2((double)e->cnt) * 0.8 : hot || sel ? 2 : 1.2);
    if (e->kind > 0) { const CGFloat dash[2] = { 5, 4 }; CGContextSetLineDash(c, 0, dash, 2); }
    CGContextMoveToPoint(c, p[0], p[1]);
    CGContextAddCurveToPoint(c, p[2], p[1], p[3], p[5], p[4], p[5]);
    CGContextStrokePath(c);
    CGContextRestoreGState(c);
    arrow_head(c, p[4], p[5], p[4] - p[3], 0, col, al);
    if (V.scope != 2 || !label) return;
    char nb[16];
    snprintf(nb, sizeof(nb), "%d", e->cnt);
    double mx = (p[0] + p[4]) / 2, my = (p[1] + p[5]) / 2, tw = ui_text_width(FONT_SMALL, nb) + 10;
    CGPathRef r = rrect(rect(mx - tw / 2, my - 8, tw, 16), 4);
    CGContextAddPath(c, r);
    fillc(c, 0xffffff, al);
    CGContextFillPath(c);
    CGContextAddPath(c, r);
    strokec(c, 0xb5bcc6, al);
    CGContextSetLineWidth(c, 0.5);
    CGContextStrokePath(c);
    CGPathRelease(r);
    text(c, FONT_SMALL, nb, mx - tw / 2 + 5, my + 4, 0x445064, al);
}
static int clip_seg(const double *vr, double *p) {
    double t0 = 0, t1 = 1, dx = p[2] - p[0], dy = p[3] - p[1];
    const double pq[4][2] = { { -dx, p[0] - vr[0] }, { dx, vr[2] - p[0] }, { -dy, p[1] - vr[1] }, { dy, vr[3] - p[1] } };
    for (int z = 0; z < 4; z++) {
        if (pq[z][0] == 0) { if (pq[z][1] < 0) return 0; continue; }
        double t = pq[z][1] / pq[z][0];
        if (pq[z][0] < 0) t0 = PAP_MAX(t0, t);
        else t1 = PAP_MIN(t1, t);
        if (t0 > t1) return 0;
    }
    double x0 = p[0], y0 = p[1];
    p[0] = x0 + dx * t0;
    p[1] = y0 + dy * t0;
    p[2] = x0 + dx * t1;
    p[3] = y0 + dy * t1;
    return 1;
}
static int edge_one(CGContextRef c, const CmVEdge *e, int detail, const double *vr, int drawn) {
    if (detail && V.vis[e->a] && V.vis[e->b]) { draw_edge(c, e, drawn < 400); return 1; }
    double p[6], s[4];
    edge_pts(e, p);
    s[0] = p[0];
    s[1] = p[1];
    s[2] = p[4];
    s[3] = p[5];
    if ((!V.vis[e->a] || !V.vis[e->b]) && !clip_seg(vr, s)) return 0;
    if (!detail) {
        CGContextMoveToPoint(c, s[0], s[1]);
        CGContextAddLineToPoint(c, s[2], s[3]);
        return 1;
    }
    uint32_t col = e->kind >= 2 ? 0x2a9d8f : 0x3b74dc;
    strokec(c, col, 0.5);
    CGContextSetLineWidth(c, 1.2);
    CGContextMoveToPoint(c, s[0], s[1]);
    CGContextAddLineToPoint(c, s[2], s[3]);
    CGContextStrokePath(c);
    if (V.vis[e->b]) arrow_head(c, s[2], s[3], s[2] - s[0], s[3] - s[1], col, 0.5);
    return 1;
}
static void edge_pass(CGContextRef c, int nv, int detail, const double *vr) {
    enum { BUDGET = 3000 };
    int list[BUDGET], budget = detail ? BUDGET : 2000, step = nv > budget ? (nv + budget - 1) / budget : 1, drawn = 0, na = 0;
    for (int i = 0; i < nv; i += step) V.act[na++] = V.visl[i];
    for (int r = 0; na && drawn < budget; r++) {
        int keep = 0;
        for (int i = 0; i < na && drawn < budget; i++) {
            int u = V.act[i], q = V.eo[u] + r;
            if (q >= V.eo[u + 1]) continue;
            V.act[keep++] = u;
            int ei = V.eadj[q];
            if (V.emark[ei] || !edge_one(c, &V.e[ei], detail, vr, drawn)) continue;
            V.emark[ei] = 1;
            list[drawn++] = ei;
        }
        na = keep;
    }
    for (int i = 0; i < drawn; i++) V.emark[list[i]] = 0;
}
static uint32_t node_col(const CmNode *nd, uint32_t *hd) {
    *hd = nd->kind == 1 ? 0xe3f5ef : nd->kind == 2 ? 0xeef1f5 : nd->kind == 3 ? 0xf4f5f7 : 0xeaf2fd;
    return nd->kind == 1 ? 0x2a9d8f : nd->kind == 2 ? 0x8a94a6 : nd->kind == 3 ? 0xb0b6c0 : 0x6f9be0;
}
static void draw_node(CGContextRef c, int ni) {
    const CmNode *nd = &V.n[ni];
    int vx = vx_of(nd), ctr = V.scope == 0 && nd->kind < 2 && vx == V.center;
    uint32_t hd, brd = node_col(nd, &hd);
    PRect r = rect(nd->x, nd->y, nd->w, nd->h);
    CGPathRef p = rrect(r, 5);
    CGContextAddPath(c, p);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    frect(c, rect(r.x, r.y, r.w, 26), hd, 1);
    CGContextRestoreGState(c);
    CGContextAddPath(c, p);
    strokec(c, ctr || ni == V.sel ? 0x2f66d2 : brd, 1);
    CGContextSetLineWidth(c, ctr || ni == V.hov || ni == V.sel ? 2 : 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    const char *title = nd->kind == 2 ? M->rel[nd->id] : vname(vx), *right = nd->kind == 0 || nd->kind == 3 ? M->fn[nd->id].ret : nd->kind == 1 ? "struct" : "";
    double rw = right[0] ? PAP_MIN(ui_text_width(FONT_SMALL, right), r.w * 0.42) : 0;
    text_trunc(c, FONT_UI_BOLD, title, r.x + 9, r.y + 17, r.w - rw - 24, 0x1d2433, 1);
    if (right[0]) text_trunc(c, FONT_SMALL, right, r.x + r.w - rw - 8, r.y + 17, rw, 0x6b7487, 1);
    if (nd->kind == 2) text(c, FONT_SMALL, V.exp[nd->id] ? "▾" : "▸", r.x + r.w - 16, r.y + 17, 0x6b7487, 1);
    int rows = node_rows(nd);
    if (rows) hline(c, r.x, r.x + r.w, r.y + 26, brd, 0.6);
    for (int k = 0; k < rows; k++) {
        double y = r.y + 26 + k * 18 + 14;
        char a[160] = "", b[160] = "";
        if (nd->kind == 2) {
            int it = file_item(nd->id, k);
            if (!V.exp[nd->id]) snprintf(a, sizeof(a), "%d items", frows(nd->id));
            else if (k == CM_FILEROWS - 1 && frows(nd->id) > CM_FILEROWS) snprintf(a, sizeof(a), "…and %d more", frows(nd->id) - k);
            else if (it >= 0) snprintf(a, sizeof(a), "%s %s", it < M->nfn ? "ƒ" : "S", vname(it));
        } else {
            int nv = nd->kind == 0 ? M->fn[nd->id].nv : M->st[nd->id].nv;
            const CmVar *vv = nd->kind == 0 ? M->fn[nd->id].v : M->st[nd->id].v;
            if (!nv) snprintf(a, sizeof(a), "%s", nd->kind == 0 ? "no parameters" : "no fields");
            else if (k == CM_MAXROWS - 1 && nv > CM_MAXROWS) snprintf(a, sizeof(a), "…and %d more", nv - k);
            else { snprintf(a, sizeof(a), "%s", vv[k].name); snprintf(b, sizeof(b), "%s", vv[k].type); }
        }
        double bw = b[0] ? PAP_MIN(ui_text_width(FONT_SMALL, b), r.w * 0.55) : 0;
        text_trunc(c, FONT_SMALL, a, r.x + 9, y, r.w - bw - 22, 0x2a3140, 1);
        if (b[0]) text_trunc(c, FONT_SMALL, b, r.x + r.w - bw - 8, y, bw, 0x7a8497, 1);
    }
}
static void density(CGContextRef c, double wx0, double wy0, double wx1, double wy1, double scale, int nv) {
    double cs = 3 / scale;
    long long gw = (long long)ceil((wx1 - wx0) / cs) + 1, gh = (long long)ceil((wy1 - wy0) / cs) + 1;
    while (gw * gh > 20000000) { cs *= 2; gw = (long long)ceil((wx1 - wx0) / cs) + 1; gh = (long long)ceil((wy1 - wy0) / cs) + 1; }
    unsigned short *g = xcalloc((size_t)(gw * gh), sizeof(unsigned short));
    for (int i = 0; i < nv; i++) {
        const CmNode *nd = &V.n[V.visl[i]];
        long long gx = (long long)((nd->x + nd->w / 2 - wx0) / cs), gy = (long long)((nd->y + nd->h / 2 - wy0) / cs);
        if (gx >= 0 && gy >= 0 && gx < gw && gy < gh && g[gy * gw + gx] < 65535) g[gy * gw + gx]++;
    }
    static const uint32_t lv[3] = { 0x9fbdf0, 0x5f8fe0, 0x2f66d2 };
    CGRect rc[1024];
    for (int l = 0; l < 3; l++) {
        size_t k = 0;
        fillc(c, lv[l], 1);
        for (long long y = 0; y < gh; y++)
            for (long long x = 0; x < gw; x++) {
                unsigned v = g[y * gw + x];
                if (!v || (l == 0 ? v > 1 : l == 1 ? (v < 2 || v > 8) : v <= 8)) continue;
                rc[k++] = CGRectMake(wx0 + (double)x * cs, wy0 + (double)y * cs, cs * 0.9, cs * 0.9);
                if (k == PAP_COUNTOF(rc)) { CGContextFillRects(c, rc, k); k = 0; }
            }
        if (k) CGContextFillRects(c, rc, k);
    }
    free(g);
}
static void flush_rects(CGContextRef c, const CGRect *rc, size_t *k, int stroke) {
    if (!*k) return;
    if (stroke) { CGContextAddRects(c, rc, *k); CGContextStrokePath(c); }
    else CGContextFillRects(c, rc, *k);
    *k = 0;
}
static void boxes(CGContextRef c, int nv, double scale) {
    CGRect rc[1024];
    CGContextSetLineWidth(c, 1 / scale);
    for (int pass = 0; pass < 9; pass++) {
        CmNode t = { .kind = (pass + 3) % 4 };
        uint32_t hd, brd = node_col(&t, &hd);
        if (pass == 0) fillc(c, 0xffffff, 1);
        else if (pass <= 4) fillc(c, hd, 1);
        else strokec(c, brd, 1);
        size_t k = 0;
        for (int i = 0; i < nv; i++) {
            const CmNode *nd = &V.n[V.visl[i]];
            if (pass && nd->kind != t.kind) continue;
            rc[k++] = CGRectMake(nd->x, nd->y, nd->w, pass && pass <= 4 ? PAP_MIN(26.0, nd->h) : nd->h);
            if (k == PAP_COUNTOF(rc)) flush_rects(c, rc, &k, pass > 4);
        }
        flush_rects(c, rc, &k, pass > 4);
    }
}
static void render(CGContextRef c, double wx0, double wy0, double wx1, double wy1, double scale) {
    if (!M || !V.nn) return;
    int nv = PAP_MIN(cull(wx0, wy0, wx1, wy1, V.visl, V.nn), V.nn);
    V.nvis = nv;
    if (nv > 40000 || CM_BOXW * scale < 6) { density(c, wx0, wy0, wx1, wy1, scale, nv); return; }
    for (int i = 0; i < nv; i++) V.vis[V.visl[i]] = 1;
    int detail = nv <= 2500 && scale >= 0.3;
    const double vr[4] = { wx0, wy0, wx1, wy1 };
    if (!detail) {
        strokec(c, 0x3b74dc, 0.35);
        CGContextSetLineWidth(c, 1 / scale);
    }
    edge_pass(c, nv, detail, vr);
    if (!detail) CGContextStrokePath(c);
    if (detail) for (int i = 0; i < nv; i++) draw_node(c, V.visl[i]);
    else boxes(c, nv, scale);
    for (int i = 0; i < nv; i++) V.vis[V.visl[i]] = 0;
}
static void opt_box(CGContextRef c, double x, double y, const char *lab, int on, int arg) {
    PRect b = rect(x, y, 13, 13);
    CGPathRef p = rrect(b, 3);
    if (on) vgrad_path(c, p, b, GR2(0x6c9ff0, 0x2f66d2));
    else vgrad_path(c, p, b, GR2(0xffffff, 0xe6e6e6));
    CGContextAddPath(c, p);
    strokec(c, on ? 0x2552a8 : 0x8f8f8f, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    if (on) {
        strokec(c, 0xffffff, 1);
        CGContextSetLineWidth(c, 1.8);
        CGContextMoveToPoint(c, x + 3, y + 6.5);
        CGContextAddLineToPoint(c, x + 5.5, y + 9.5);
        CGContextAddLineToPoint(c, x + 10, y + 3.5);
        CGContextStrokePath(c);
    }
    text(c, FONT_UI, lab, x + 20, y + 11, 0x1d1d1d, 1);
    hot_add(rect(x - 2, y - 3, 190, 19), HOT_CMAP, arg, 1);
}
static void query(char *q, size_t cap) {
    Doc *d = app_doc();
    q[0] = 0;
    if (!d || d->tool != 6) return;
    size_t n = (size_t)doc_read(d, 0, PAP_MIN(d->len, (uint64_t)cap - 1), q);
    q[n] = 0;
}
static int list_rows(const char *q) {
    if (V.rm == M && !strcmp(V.rq, q)) return V.nlist;
    free(V.rows);
    V.rows = xmalloc(sizeof(int) * ((size_t)(M->nfn + M->nst) + (size_t)M->nfile + 1));
    int n = 0;
    for (int f = 0; f < M->nfile; f++) {
        int head = 0;
        for (int k = M->fo[f]; k < M->fo[f + 1]; k++) {
            int i = M->fv[k];
            if (q[0] && !strcasestr(vname(i), q)) continue;
            if (!head) { V.rows[n++] = -1 - f; head = 1; }
            V.rows[n++] = i;
        }
    }
    V.rm = M;
    snprintf(V.rq, sizeof(V.rq), "%s", q);
    V.nlist = n;
    return n;
}
static void draw_left(CGContextRef c, PRect L, const void *ctx) {
    vgrad(c, L, GR2(0xf6f7f9, 0xeef0f3));
    double x = L.x + 12, y = L.y + 12;
    text(c, FONT_SMALL_BOLD, "SHOW", x, y + 10, 0x6b7487, 1);
    static const char *const sl[3] = { "Function", "File", "Project" };
    static const int sa[3] = { 1, 2, 3 };
    double sx = x;
    seg_buttons(c, &sx, y + 18, sl, sa, 3, V.scope + 1, HOT_CMAP);
    y += 52;
    static const char *const ol[5] = { "Callers", "Callees", "Callbacks (dashed)", "Structs", "Parameters in boxes" };
    for (int i = 0; i < 5; i++) { opt_box(c, x, y, ol[i], (V.opt >> i) & 1, 10 + i); y += 22; }
    text(c, FONT_UI, "Depth", x, y + 15, 0x1d1d1d, 1);
    static const char *const dl[3] = { "1", "2", "3" };
    static const int da[3] = { 21, 22, 23 };
    double dx = x + 50;
    seg_buttons(c, &dx, y + 2, dl, da, 3, V.depth + 20, HOT_CMAP);
    y += 34;
    char q[128];
    query(q, sizeof(q));
    PRect sf = rect(x, y, L.w - 24, 22);
    CGPathRef sp = rrect(sf, 11);
    CGContextAddPath(c, sp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, sp);
    strokec(c, 0xb9c0ca, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(sp);
    draw_icon(c, IC_SEARCH, sf.x + 12, sf.y + 11, 11, 0x7d8794, 1);
    text_trunc(c, FONT_SMALL, q[0] ? q : "Type to search", sf.x + 24, sf.y + 15, sf.w - 30, q[0] ? 0x1d1d1d : 0x9a9a9a, 1);
    y += 30;
    PRect lr = rect(L.x, y, L.w, L.y + L.h - y);
    V.lr = lr;
    if (!M) return;
    int n = list_rows(q);
    G.tool_sy = PAP_CLAMP(G.tool_sy, 0, PAP_MAX(0.0, n * 20.0 - lr.h + 20));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(lr));
    for (int k = (int)(G.tool_sy / 20); k < n; k++) {
        double ry = lr.y + k * 20 - G.tool_sy;
        if (ry > lr.y + lr.h) break;
        int it = V.rows[k];
        PRect row = rect(lr.x, ry, lr.w, 20);
        if (it < 0) {
            int f = -1 - it;
            if (V.scope == 1 && f == V.file) frect(c, row, 0xdce8fb, 1);
            text_trunc(c, FONT_SMALL_BOLD, M->rel[f], lr.x + 12, ry + 14, lr.w - 20, 0x445064, 1);
            hot_add(row, HOT_CMAP, 200000000 + f, 1);
            continue;
        }
        if (V.scope == 0 && it == V.center) frect(c, row, 0xdce8fb, 1);
        text(c, FONT_SMALL_BOLD, it < M->nfn ? "ƒ" : "S", lr.x + 22, ry + 14, it < M->nfn ? 0x3b74dc : 0x2a9d8f, 1);
        text_trunc(c, FONT_UI, vname(it), lr.x + 36, ry + 14, lr.w - 44, 0x1d1d1d, 1);
        hot_add(row, HOT_CMAP, 1000 + it, 1);
    }
    sbar(c, lr, n * 20.0 + 20, &G.tool_sy);
    CGContextRestoreGState(c);
}
static void draw_card(CGContextRef c, PRect R) {
    if (!M || V.hov < 0 || V.hov >= V.nn || V.mode) return;
    char t[3000];
    card_text(V.hov, t, sizeof(t));
    const char *ln[24];
    int ll[24], nl = 0;
    double w = 0;
    for (const char *p = t; *p && nl < 24;) {
        const char *e = strchr(p, '\n');
        ll[nl] = e ? (int)(e - p) : (int)strlen(p);
        ln[nl] = p;
        char tmp[700];
        snprintf(tmp, sizeof(tmp), "%.*s", ll[nl], p);
        w = PAP_MAX(w, ui_text_width(nl ? FONT_SMALL : FONT_UI_BOLD, tmp));
        nl++;
        p = e ? e + 1 : p + ll[nl - 1];
    }
    w = PAP_MIN(w + 24, 520.0);
    double h = nl * 17 + 12, x = PAP_MIN(V.px + 16, R.x + R.w - w - 8), y = V.py + 18;
    if (y + h > R.y + R.h - 8) y = PAP_MAX(R.y + 8, V.py - h - 8);
    CGContextSaveGState(c);
    CGColorRef sh = CGColorCreateGenericRGB(0, 0, 0, 0.25);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 3), 10, sh);
    CGPathRef p = rrect(rect(x, y, w, h), 6);
    CGContextAddPath(c, p);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(sh);
    CGContextAddPath(c, p);
    strokec(c, 0xb5bcc6, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    for (int i = 0; i < nl; i++) {
        char tmp[700];
        snprintf(tmp, sizeof(tmp), "%.*s", ll[i], ln[i]);
        text_trunc(c, i ? FONT_SMALL : FONT_UI_BOLD, tmp, x + 12, y + 18 + i * 17, w - 24, i ? (tmp[0] == ' ' ? 0x2a3140 : 0x5a6478) : 0x1d2433, 1);
    }
}
static void draw_map(CGContextRef c, PRect r, const void *ctx) {
    V.cv = r;
    frect(c, r, 0xffffff, 1);
    if (M && V.fit) { cm_fit(); V.fit = 0; }
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(V.cv));
    if (!M) {
        char b[160];
        int nt = atomic_load(&NTOTAL), nd = atomic_load(&NDONE);
        if (atomic_load(&BUSY) && nt) snprintf(b, sizeof(b), "Reading the code… %d of %d files", PAP_MIN(nd, nt), nt);
        else snprintf(b, sizeof(b), "%s", atomic_load(&BUSY) ? "Reading the code…" : "Open a folder or a source file, then press Map");
        text(c, FONT_UI, b, V.cv.x + 20, V.cv.y + 30, 0x8f8f8f, 1);
    } else if (!V.nn) text(c, FONT_UI, V.scope == 0 ? "Pick a function or a struct on the left" : "Nothing found here", V.cv.x + 20, V.cv.y + 30, 0x8f8f8f, 1);
    trunc_mute(1);
    CGContextTranslateCTM(c, V.cv.x + V.ox, V.cv.y + V.oy);
    CGContextScaleCTM(c, V.zoom, V.zoom);
    render(c, -V.ox / V.zoom, -V.oy / V.zoom, (V.cv.w - V.ox) / V.zoom, (V.cv.h - V.oy) / V.zoom, V.zoom);
    trunc_mute(0);
    CGContextRestoreGState(c);
}
void cmap_draw(CGContextRef c, PRect R) {
    if (M && V.dirty) { cm_build(); V.dirty = 0; }
    static const Sect S[2] = { { "MAP OPTIONS", draw_left, "◀", HOT_CMAP, 45 }, { "MAP", draw_map, NULL, 0, 0 } };
    V.lr = rect(0, 0, 0, 0);
    if (V.hide) {
        section_header(c, rect(R.x, R.y, R.w, 20), "     MAP");
        text(c, FONT_UI_BOLD, "▶", R.x + 8, R.y + 15, 0x3b74dc, 1);
        hot_add(rect(R.x, R.y, 26, 20), HOT_CMAP, 45, 1);
        draw_map(c, rect(R.x, R.y + 20, R.w, R.h - 20), NULL);
    } else dock_draw(c, R, DOCK_CMAP, S, NULL);
    draw_card(c, R);
}
int cmap_status(char *out, size_t cap) {
    int nt = atomic_load(&NTOTAL), nd = atomic_load(&NDONE), busy = atomic_load(&BUSY);
    if (!M) {
        if (busy && nt) snprintf(out, cap, "Code map · reading %d of %d files…", PAP_MIN(nd, nt), nt);
        else snprintf(out, cap, "%s", busy ? "Code map · reading the code…" : "Code map");
        return 0;
    }
    int calls = 0;
    for (int i = 0; i < M->ne; i++) calls += M->e[i].kind < 2;
    snprintf(out, cap, "Code map · %d files · %d functions · %d structs · %d calls%s", M->nfile, M->nfn, M->nst, calls, busy ? " · updating…" : "");
    return 1;
}
static void zoom_at(double f, double sx, double sy) {
    double z = PAP_CLAMP(V.zoom * f, 1e-5, 4.0), wx = (sx - V.cv.x - V.ox) / V.zoom, wy = (sy - V.cv.y - V.oy) / V.zoom;
    V.zoom = z;
    V.ox = sx - V.cv.x - wx * z;
    V.oy = sy - V.cv.y - wy * z;
}
static void md_esc(FILE *o, const char *s) {
    for (; *s; s++) {
        if (*s == '"') fputs("#quot;", o);
        else if (*s == '|') fputs("\\|", o);
        else fputc(*s, o);
    }
}
static void md_row(FILE *o, const char *a, const char *b) {
    fputs("| ", o);
    md_esc(o, a);
    fputs(" | `", o);
    md_esc(o, b);
    fputs("` |\n", o);
}
static void md_uses(FILE *o, int vx) {
    int first = 1;
    for (int k = M->oo[vx]; k < M->oo[vx + 1]; k++) {
        const CmEdge *e = &M->e[M->oe[k]];
        if (e->kind < 2) continue;
        if (first <= -200) {
            int r = 0;
            for (; k < M->oo[vx + 1]; k++) r += M->e[M->oe[k]].kind >= 2;
            fprintf(o, " …and %d more", r);
            break;
        }
        fprintf(o, "%s `%s`", first > 0 ? "**Uses:**" : ",", vname(e->b));
        first = PAP_MIN(first, 0) - 1;
    }
    if (first <= 0) fputs("\n", o);
}
static void md_fn(FILE *o, int vx) {
    if (vx >= M->nfn) {
        const CmSt *s = &M->st[vx - M->nfn];
        fprintf(o, "\n## `%s` — struct\n\n%s:%d\n\n| Field | Type |\n|---|---|\n", s->name, M->rel[s->file], s->line);
        for (int k = 0; k < s->nv; k++) md_row(o, s->v[k].name, s->v[k].type);
        fputs("\n", o);
        md_uses(o, vx);
        return;
    }
    const CmFn *f = &M->fn[vx];
    char sig[600];
    sig_of(vx, sig, sizeof(sig));
    fprintf(o, "\n## `%s`\n\n`%s`\n\n%s:%d%s\n\n", f->name, sig, M->rel[f->file], f->line, f->st ? " · static" : "");
    if (f->nv) {
        fputs("| Input | Type |\n|---|---|\n", o);
        for (int k = 0; k < f->nv; k++) md_row(o, f->v[k].name[0] ? f->v[k].name : "(unnamed)", f->v[k].type);
        fputs("\n", o);
    } else fputs("Inputs: none\n\n", o);
    fprintf(o, "**Output:** `%s`\n\n", f->ret[0] ? f->ret : "—");
    for (int dir = 0; dir < 2; dir++) {
        int first = 1;
        const int *off = dir ? M->io : M->oo, *ix = dir ? M->ie : M->oe;
        fputs(dir ? "**Called by:**" : "**Calls:**", o);
        for (int k = off[vx]; k < off[vx + 1]; k++) {
            const CmEdge *e = &M->e[ix[k]];
            if (e->kind >= 2) continue;
            if (first <= -200) {
                int r = 0;
                for (; k < off[vx + 1]; k++) r += M->e[ix[k]].kind < 2;
                fprintf(o, " …and %d more", r);
                break;
            }
            fprintf(o, "%s `%s`%s", first > 0 ? "" : ",", vname(dir ? e->a : e->b), e->kind == 1 ? " (callback)" : "");
            first = PAP_MIN(first, 0) - 1;
        }
        fputs(first > 0 ? " none\n\n" : "\n\n", o);
    }
    md_uses(o, vx);
}
static void cm_md(FILE *o, const char *img, int cut) {
    static const char *const sn[3] = { "function", "file", "project" };
    fprintf(o, "# Code map — %s\n\n", V.scope == 0 && V.center >= 0 ? vname(V.center) : V.scope == 1 && V.file >= 0 ? M->rel[V.file] : "whole project");
    if (img) fprintf(o, "![Code map](%s)\n\n%s", img, cut ? "The picture shows the middle part of a very long map.\n\n" : "");
    fprintf(o, "Scope: %s · depth %d · %d boxes\n\n```mermaid\nflowchart LR\n", sn[V.scope], V.depth, V.nn);
    int lim = PAP_MIN(V.nn, 3000);
    for (int i = 0; i < lim; i++) {
        const CmNode *nd = &V.n[i];
        fprintf(o, nd->kind == 1 ? "  n%d[(\"" : nd->kind == 2 ? "  n%d[/\"" : "  n%d[\"", i);
        md_esc(o, nd->kind == 2 ? M->rel[nd->id] : vname(vx_of(nd)));
        fputs(nd->kind == 1 ? "\")]\n" : nd->kind == 2 ? "\"/]\n" : "\"]\n", o);
    }
    for (int i = 0; i < V.ne; i++) {
        const CmVEdge *e = &V.e[i];
        if (e->a >= lim || e->b >= lim) continue;
        if (V.scope == 2) fprintf(o, "  n%d -->|%d| n%d\n", e->a, e->cnt, e->b);
        else fprintf(o, e->kind == 0 ? "  n%d --> n%d\n" : e->kind == 1 ? "  n%d -.->|callback| n%d\n" : "  n%d -.->|uses| n%d\n", e->a, e->b);
    }
    fputs("```\n", o);
    if (V.nn > lim) fprintf(o, "\nThe Mermaid diagram lists the first %d of %d boxes; the picture shows all of them.\n", lim, V.nn);
    int nd = 0, all = V.scope == 2 ? M->nfn + M->nst : V.nn;
    for (int i = 0; i < all && nd < 20000; i++) {
        if (V.scope != 2 && V.n[i].kind == 2) continue;
        md_fn(o, V.scope == 2 ? i : vx_of(&V.n[i]));
        nd++;
    }
    if (nd == 20000) fputs("\nOnly the first 20000 entries are written here. Open the Code Map in the app to browse the rest.\n", o);
}
static int cm_png(const char *path) {
    if (!V.nn) return 0;
    double ax = 1e18, ay = 1e18, bx = -1e18, by = -1e18;
    for (int i = 0; i < V.nn; i++) {
        ax = PAP_MIN(ax, V.n[i].x);
        ay = PAP_MIN(ay, V.n[i].y);
        bx = PAP_MAX(bx, V.n[i].x + V.n[i].w + 80);
        by = PAP_MAX(by, V.n[i].y + V.n[i].h);
    }
    int cut = 0;
    if (by - ay > 4 * (bx - ax)) { double m = (ay + by) / 2, r = 2 * (bx - ax); ay = m - r; by = m + r; cut = 1; }
    if (bx - ax > 4 * (by - ay)) { double m = (ax + bx) / 2, r = 2 * (by - ay); ax = m - r; bx = m + r; cut = 1; }
    double w = bx - ax + 40, h = by - ay + 40, sc = PAP_MIN(2.0, 8000.0 / PAP_MAX(w, h));
    size_t pw = (size_t)PAP_MAX(1.0, ceil(w * sc)), ph = (size_t)PAP_MAX(1.0, ceil(h * sc));
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, pw, ph, 8, 0, cs, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    if (!c) return 0;
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, (CGFloat)pw, (CGFloat)ph));
    CGContextTranslateCTM(c, 0, (CGFloat)ph);
    CGContextScaleCTM(c, sc, -sc);
    CGContextTranslateCTM(c, 20 - ax, 20 - ay);
    CGContextSetTextMatrix(c, CGAffineTransformMakeScale(1, -1));
    int hv = V.hov, sl = V.sel;
    V.hov = V.sel = -1;
    trunc_mute(1);
    render(c, ax - 20, ay - 20, bx + 20, by + 20, sc);
    trunc_mute(0);
    V.hov = hv;
    V.sel = sl;
    CGImageRef img = CGBitmapContextCreateImage(c);
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
    CGImageDestinationRef d = u && img ? CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, NULL) : NULL;
    int ok = 0;
    if (d) {
        CGImageDestinationAddImage(d, img, NULL);
        ok = CGImageDestinationFinalize(d);
        CFRelease(d);
    }
    if (u) CFRelease(u);
    if (img) CGImageRelease(img);
    CGContextRelease(c);
    return ok ? 1 + cut : 0;
}
int cmap_export_to(const char *path) {
    if (!M) return 0;
    char png[PATH_MAX];
    size_t pl = strlen(path);
    snprintf(png, sizeof(png), "%.*s.png", (int)(pl > 3 && !strcasecmp(path + pl - 3, ".md") ? pl - 3 : pl), path);
    const char *bn = strrchr(png, '/');
    int img = cm_png(png);
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    cm_md(f, img ? (bn ? bn + 1 : png) : NULL, img == 2);
    int ok = !ferror(f);
    fclose(f);
    return ok;
}
static void nav_push(void) {
    if (V.nh == 64) { memmove(V.hist, V.hist + 1, sizeof(V.hist[0]) * 63); V.nh--; }
    V.hist[V.nh].scope = V.scope;
    V.hist[V.nh].center = V.center;
    V.hist[V.nh].file = V.file;
    V.nh++;
}
static void cm_act(int arg) {
    if (arg == 45) { V.hide = !V.hide; V.fit = 1; return; }
    if (!M) return;
    if (arg == 44) {
        if (!V.nh) return;
        V.nh--;
        V.scope = V.hist[V.nh].scope;
        V.center = V.hist[V.nh].center;
        V.file = V.hist[V.nh].file;
        V.dirty = V.fit = 1;
        return;
    }
    if ((arg >= 1 && arg <= 3) || arg >= 1000) nav_push();
    if (arg >= 1 && arg <= 3) {
        V.scope = arg - 1;
        if (V.scope == 0 && V.center < 0) V.center = V.file >= 0 ? file_item(V.file, 0) : M->nfn ? 0 : -1;
        if (V.scope == 1 && V.file < 0) V.file = V.center >= 0 ? vfile(V.center) : 0;
    } else if (arg >= 10 && arg <= 14) V.opt ^= 1u << (arg - 10);
    else if (arg >= 21 && arg <= 23) V.depth = arg - 20;
    else if (arg == 43) {
        char *p = plat_save_panel("code-map.md");
        if (p) { msg(cmap_export_to(p) ? "Code map saved to %s" : "Could not write %s", p); free(p); }
        return;
    } else if (arg >= 1000 && arg < 200000000 && arg - 1000 < M->nfn + M->nst) { V.scope = 0; V.center = arg - 1000; V.file = vfile(V.center); }
    else if (arg >= 200000000 && arg - 200000000 < M->nfile) { V.scope = 1; V.file = arg - 200000000; }
    else return;
    V.dirty = V.fit = 1;
}
static void open_vertex(int vx) {
    if (vx < 0) return;
    goto_path_line(M->f[vfile(vx)]->abs, (vx < M->nfn ? M->fn[vx].line : M->st[vx - M->nfn].line) - 1, 0);
}
void cmap_mouse(int type, double x, double y, int clicks) {
    if (type == 0) {
        Hot *h = hot_at(x, y);
        V.mode = V.moved = 0;
        if (h && h->id == HOT_CMAP) { cm_act(h->arg); return; }
        int row, ni = node_hit(x, y, &row);
        if (clicks >= 2 && M && in_rect(V.cv, x, y)) {
            const CmNode *nd = ni >= 0 ? &V.n[ni] : NULL;
            if (nd && nd->kind == 2 && row >= 0 && V.exp[nd->id]) open_vertex(file_item(nd->id, row));
            else if (nd && nd->kind == 2) app_open_path(M->f[nd->id]->abs);
            else if (V.last >= 0) open_vertex(V.last);
            else if (nd) open_vertex(vx_of(nd));
            return;
        }
        V.last = -1;
        V.mode = ni >= 0 ? 1 : in_rect(V.cv, x, y) ? 2 : 0;
        V.sel = ni;
        V.mx = x;
        V.my = y;
        return;
    }
    if (type == 1 && V.mode) {
        double dx = x - V.mx, dy = y - V.my;
        if (fabs(dx) + fabs(dy) > 2) V.moved = 1;
        if (V.mode == 1 && V.sel >= 0) { V.n[V.sel].x += dx / V.zoom; V.n[V.sel].y += dy / V.zoom; }
        else if (V.mode == 2) { V.ox += dx; V.oy += dy; }
        V.mx = x;
        V.my = y;
        return;
    }
    if (type != 2) return;
    int mode = V.mode;
    V.mode = 0;
    if (mode == 1 && V.moved) { index_nodes(); return; }
    if (mode != 1 || V.sel < 0 || !M) return;
    int row, ni = node_hit(x, y, &row);
    if (ni != V.sel) return;
    const CmNode *nd = &V.n[ni];
    V.last = vx_of(nd);
    if (nd->kind == 2 && row >= 0 && V.exp[nd->id]) {
        int it = file_item(nd->id, row);
        if (it >= 0) { nav_push(); V.scope = 0; V.center = it; V.last = it; V.dirty = V.fit = 1; }
        return;
    }
    if (nd->kind == 2) { V.exp[nd->id] ^= 1; V.dirty = 1; return; }
    if (V.scope == 0 || nd->kind == 3) {
        if (V.scope == 0 && V.last == V.center) return;
        nav_push();
        V.scope = 0;
        V.center = V.last;
        V.dirty = V.fit = 1;
    }
}
int cmap_hover(double x, double y) {
    int row, ni = node_hit(x, y, &row), ch = ni != V.hov || (ni >= 0 && (fabs(x - V.px) > 0.5 || fabs(y - V.py) > 0.5));
    V.hov = ni;
    V.px = x;
    V.py = y;
    return ch;
}
void cmap_scroll(double x, double y, double dx, double dy, int precise) {
    if (in_rect(V.lr, x, y)) { G.tool_sy = PAP_MAX(0.0, G.tool_sy - dy * (precise ? 1.0 : 20)); return; }
    if (!in_rect(V.cv, x, y)) return;
    if (G.scroll_mods & (MOD_CMD | MOD_CTRL)) { zoom_at(dy > 0 ? 1.1 : 1 / 1.1, x, y); return; }
    V.ox += dx * (precise ? 1.0 : 20);
    V.oy += dy * (precise ? 1.0 : 20);
}
void cmap_open(const char *word) {
    Doc *from = app_doc();
    if (from && !from->tool && from->path) snprintf(SRC, sizeof(SRC), "%s", from->path);
    int k = -1;
    for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->tool == 6) k = i;
    if (k < 0) {
        Doc *d = doc_new_mem("Code Map", "", 0);
        d->tool = 6;
        d->want_col = -1;
        d->lang = lang_by_id("text");
        PAP_GROW(G.docs, G.capdocs, G.ndocs + 1);
        G.docs[G.ndocs++] = d;
        k = G.ndocs - 1;
    }
    switch_doc(k);
    G.tool_sy = 0;
    snprintf(V.want, sizeof(V.want), "%s", word ? word : "");
    int fresh = !M || strcmp(ROOT, G.proj ? G.proj->root : SRC);
    if (M && !fresh) {
        int c = find_vertex(V.want);
        if (c >= 0) {
            if (V.center != c || V.scope) nav_push();
            V.scope = 0;
            V.center = c;
            V.dirty = V.fit = 1;
        } else if (!V.want[0] && file_of(SRC) >= 0 && V.scope != 2) { V.file = file_of(SRC); V.scope = 1; V.dirty = V.fit = 1; }
        V.want[0] = 0;
    }
    if (fresh) cm_start();
    plat_redraw();
}
void cmap_saved(const char *path) {
    if (!cmap_lang_ok(path ? path : "")) return;
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->tool == 6) { cm_start(); return; }
}
int cmap_ready(void) { return M != NULL && !atomic_load(&BUSY); }
const char *cmap_hover_text(void) {
    static char t[3000];
    t[0] = 0;
    if (M && V.hov >= 0 && V.hov < V.nn) card_text(V.hov, t, sizeof(t));
    return t;
}
int cmap_node_at(const char *name, double *x, double *y) {
    for (int i = 0; M && i < V.nn; i++) {
        const CmNode *nd = &V.n[i];
        if (strcmp(nd->kind == 2 ? M->rel[nd->id] : vname(vx_of(nd)), name)) continue;
        *x = V.cv.x + V.ox + (nd->x + nd->w / 2) * V.zoom;
        *y = V.cv.y + V.oy + (nd->y + 13) * V.zoom;
        return 1;
    }
    return 0;
}
int cmap_scope(void) { return V.scope; }
void cmap_cmd(int arg) {
    cm_act(arg);
    plat_redraw();
}
void cmap_zoom(double f, double x, double y) {
    if (f <= 0) { V.fit = 1; return; }
    if (!in_rect(V.cv, x, y)) { x = V.cv.x + V.cv.w / 2; y = V.cv.y + V.cv.h / 2; }
    zoom_at(f, x, y);
}
double cmap_zoom_level(void) { return V.zoom; }
int cmap_can_back(void) { return V.nh > 0; }
int cmap_hidden(void) { return V.hide; }
int cmap_stats(int *nodes, int *visible) {
    *nodes = V.nn;
    *visible = V.nvis;
    return M ? M->nfn : 0;
}
