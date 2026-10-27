#include "json.h"
#include <math.h>
typedef struct JArenaBlock { struct JArenaBlock *next; size_t used, cap; char data[]; } JArenaBlock;
static void *aalloc(JArena *a, size_t n) {
    n = (n + 15) & ~(size_t)15;
    JArenaBlock *b = a->head;
    if (!b || b->used + n > b->cap) {
        size_t cap = n > 65536 ? n : 65536;
        JArenaBlock *nb = xmalloc(sizeof(JArenaBlock) + cap);
        nb->next = b;
        nb->used = 0;
        nb->cap = cap;
        a->head = b = nb;
    }
    void *p = b->data + b->used;
    b->used += n;
    return p;
}
void json_arena_free(JArena *a) {
    JArenaBlock *b = a->head;
    while (b) { JArenaBlock *n = b->next; free(b); b = n; }
    a->head = NULL;
}
typedef struct { const char *s, *e; JArena *a; } P;
static void ws(P *p) { while (p->s < p->e && (*p->s == ' ' || *p->s == '\t' || *p->s == '\n' || *p->s == '\r')) p->s++; }
static JVal *mk(P *p, JType t) {
    JVal *v = aalloc(p->a, sizeof(JVal));
    memset(v, 0, sizeof(*v));
    v->t = t;
    return v;
}
static int hex4(const char *s, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}
static char *str_raw(P *p, size_t *outlen) {
    if (p->s >= p->e || *p->s != '"') return NULL;
    p->s++;
    {
        const char *dq = memchr(p->s, '"', (size_t)(p->e - p->s));
        if (dq && !memchr(p->s, '\\', (size_t)(dq - p->s))) {
            size_t n = (size_t)(dq - p->s);
            char *o = aalloc(p->a, n + 1);
            memcpy(o, p->s, n);
            o[n] = 0;
            p->s = dq + 1;
            *outlen = n;
            return o;
        }
    }
    const char *q = p->s;
    size_t cap = 0;
    while (q < p->e && *q != '"') { if (*q == '\\') q++; q++; cap++; }
    char *o = aalloc(p->a, cap * 3 + 1);
    size_t k = 0;
    while (p->s < p->e && *p->s != '"') {
        char c = *p->s++;
        if (c != '\\') { o[k++] = c; continue; }
        if (p->s >= p->e) return NULL;
        c = *p->s++;
        switch (c) {
        case 'n': o[k++] = '\n'; break;
        case 't': o[k++] = '\t'; break;
        case 'r': o[k++] = '\r'; break;
        case 'b': o[k++] = '\b'; break;
        case 'f': o[k++] = '\f'; break;
        case 'u': {
            unsigned cp;
            if (p->e - p->s < 4 || !hex4(p->s, &cp)) return NULL;
            p->s += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && p->e - p->s >= 6 && p->s[0] == '\\' && p->s[1] == 'u') {
                unsigned lo;
                if (hex4(p->s + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    p->s += 6;
                }
            }
            if (cp < 0x80) o[k++] = (char)cp;
            else if (cp < 0x800) { o[k++] = (char)(0xC0 | (cp >> 6)); o[k++] = (char)(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { o[k++] = (char)(0xE0 | (cp >> 12)); o[k++] = (char)(0x80 | ((cp >> 6) & 63)); o[k++] = (char)(0x80 | (cp & 63)); }
            else { o[k++] = (char)(0xF0 | (cp >> 18)); o[k++] = (char)(0x80 | ((cp >> 12) & 63)); o[k++] = (char)(0x80 | ((cp >> 6) & 63)); o[k++] = (char)(0x80 | (cp & 63)); }
            break;
        }
        default: o[k++] = c; break;
        }
    }
    if (p->s >= p->e) return NULL;
    p->s++;
    o[k] = 0;
    *outlen = k;
    return o;
}
static JVal *scalar(P *p) {
    JVal *v = NULL;
    char c = *p->s;
    if (c == '"') {
        v = mk(p, J_STR);
        v->str = str_raw(p, &v->len);
        if (!v->str) return NULL;
    } else if (c == 't' && p->e - p->s >= 4 && !memcmp(p->s, "true", 4)) { p->s += 4; v = mk(p, J_BOOL); v->b = 1; }
    else if (c == 'f' && p->e - p->s >= 5 && !memcmp(p->s, "false", 5)) { p->s += 5; v = mk(p, J_BOOL); }
    else if (c == 'n' && p->e - p->s >= 4 && !memcmp(p->s, "null", 4)) { p->s += 4; v = mk(p, J_NULL); }
    else if (c == '-' || (c >= '0' && c <= '9')) {
        char tmp[64];
        size_t k = 0;
        while (p->s < p->e && k < 63 && (strchr("+-.eE", *p->s) || (*p->s >= '0' && *p->s <= '9'))) tmp[k++] = *p->s++;
        tmp[k] = 0;
        v = mk(p, J_NUM);
        v->num = strtod(tmp, NULL);
    }
    return v;
}
typedef struct { JVal *v; size_t cap; char *key; } Frame;
static void add_item(P *p, Frame *f, JVal *x) {
    if (f->v->len == f->cap) {
        JVal **ni = aalloc(p->a, f->cap * 2 * sizeof(JVal *));
        memcpy(ni, f->v->items, f->cap * sizeof(JVal *));
        f->v->items = ni;
        if (f->v->t == J_OBJ) {
            char **nk = aalloc(p->a, f->cap * 2 * sizeof(char *));
            memcpy(nk, f->v->keys, f->cap * sizeof(char *));
            f->v->keys = nk;
        }
        f->cap *= 2;
    }
    if (f->v->t == J_OBJ) f->v->keys[f->v->len] = f->key;
    f->v->items[f->v->len++] = x;
}
static JVal *val(P *p) {
    Frame st[512];
    int sp = 0;
    for (;;) {
        ws(p);
        if (p->s >= p->e) return NULL;
        if (sp && st[sp - 1].v->t == J_OBJ) {
            size_t kl;
            st[sp - 1].key = str_raw(p, &kl);
            ws(p);
            if (!st[sp - 1].key || p->s >= p->e || *p->s != ':') return NULL;
            p->s++;
            ws(p);
            if (p->s >= p->e) return NULL;
        }
        JVal *x;
        char c = *p->s;
        if (c == '{' || c == '[') {
            p->s++;
            x = mk(p, c == '{' ? J_OBJ : J_ARR);
            x->items = aalloc(p->a, 8 * sizeof(JVal *));
            if (c == '{') x->keys = aalloc(p->a, 8 * sizeof(char *));
            ws(p);
            if (p->s < p->e && *p->s == (c == '{' ? '}' : ']')) p->s++;
            else {
                if (sp == (int)(sizeof(st) / sizeof(st[0]))) return NULL;
                st[sp++] = (Frame){ x, 8, NULL };
                continue;
            }
        } else if (!(x = scalar(p))) return NULL;
        for (;;) {
            if (!sp) return x;
            Frame *f = &st[sp - 1];
            add_item(p, f, x);
            ws(p);
            if (p->s >= p->e) return NULL;
            if (*p->s == ',') { p->s++; break; }
            if (*p->s != (f->v->t == J_OBJ ? '}' : ']')) return NULL;
            p->s++;
            x = f->v;
            sp--;
        }
    }
}
JVal *json_parse(JArena *a, const char *s, size_t n) {
    P p = { s, s + n, a };
    return val(&p);
}
JVal *jget(const JVal *o, const char *key) {
    if (!o || o->t != J_OBJ) return NULL;
    for (size_t i = 0; i < o->len; i++) if (!strcmp(o->keys[i], key)) return o->items[i];
    return NULL;
}
JVal *jat(const JVal *a, size_t i) {
    if (!a || a->t != J_ARR || i >= a->len) return NULL;
    return a->items[i];
}
const char *jstr(const JVal *o, const char *key, const char *def) {
    JVal *v = jget(o, key);
    return v && v->t == J_STR ? v->str : def;
}
double jnum(const JVal *o, const char *key, double def) {
    JVal *v = jget(o, key);
    return v && v->t == J_NUM ? v->num : def;
}
int jbool(const JVal *o, const char *key, int def) {
    JVal *v = jget(o, key);
    return v && v->t == J_BOOL ? v->b : def;
}
void jb_rawn(JBuf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 512;
        while (nc < b->n + n + 1) nc *= 2;
        b->s = xrealloc(b->s, nc);
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
void jb_raw(JBuf *b, const char *s) { jb_rawn(b, s, strlen(s)); }
void jb_strn(JBuf *b, const char *s, size_t n) {
    jb_raw(b, "\"");
    size_t st = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        const char *esc = NULL;
        char u[8];
        if (c == '"') esc = "\\\"";
        else if (c == '\\') esc = "\\\\";
        else if (c == '\n') esc = "\\n";
        else if (c == '\r') esc = "\\r";
        else if (c == '\t') esc = "\\t";
        else if (c < 0x20) { snprintf(u, sizeof(u), "\\u%04x", c); esc = u; }
        if (esc) {
            jb_rawn(b, s + st, i - st);
            jb_raw(b, esc);
            st = i + 1;
        }
    }
    jb_rawn(b, s + st, n - st);
    jb_raw(b, "\"");
}
void jb_str(JBuf *b, const char *s) { jb_strn(b, s ? s : "", s ? strlen(s) : 0); }
void jb_num(JBuf *b, double v) {
    char t[64];
    if (isfinite(v) && v == floor(v) && fabs(v) < 1e15) snprintf(t, sizeof(t), "%.0f", v);
    else snprintf(t, sizeof(t), "%.17g", v);
    jb_raw(b, t);
}
void jb_int(JBuf *b, long long v) {
    char t[32];
    snprintf(t, sizeof(t), "%lld", v);
    jb_raw(b, t);
}
void jb_free(JBuf *b) { free(b->s); memset(b, 0, sizeof(*b)); }
static int8_t B64[256];
static void b64_init(void) {
    memset(B64, -1, sizeof(B64));
    const char *al = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; i++) B64[(unsigned char)al[i]] = (int8_t)i;
}
int64_t json_b64_decode(const char *s, uint8_t *out, int64_t cap) {
    static int ready;
    if (!ready) { b64_init(); ready = 1; }
    const unsigned char *u = (const unsigned char *)s;
    int64_t k = 0;
    for (;;) {
        int a = B64[u[0]], b = B64[u[1]], c = B64[u[2]], d = B64[u[3]];
        if ((a | b | c | d) < 0 || k + 3 > cap) break;
        uint32_t v = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6) | (uint32_t)d;
        out[k] = (uint8_t)(v >> 16);
        out[k + 1] = (uint8_t)(v >> 8);
        out[k + 2] = (uint8_t)v;
        k += 3;
        u += 4;
    }
    uint32_t acc = 0;
    int bits = 0;
    for (; *u; u++) {
        int v = B64[*u];
        if (v < 0) continue;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (k < cap) out[k] = (uint8_t)(acc >> bits);
            k++;
        }
    }
    return k < cap ? k : cap;
}
