#include "memx.h"
#include "conv.h"
#include <ctype.h>
static const char *mx_file_name(int id);
static const char *skip_sp(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}
static size_t line_len(const char *p) {
    const char *e = strchr(p, '\n');
    return e ? (size_t)(e - p) : strlen(p);
}
int mx_parse_vars(const char *s, MxVar *v, int max) {
    int n = 0, top = -1, kids = 0;
    for (const char *p = s; p && *p && n < max;) {
        size_t ll = line_len(p);
        char ln[512];
        snprintf(ln, sizeof(ln), "%.*s", (int)PAP_MIN(ll, sizeof(ln) - 1), p);
        p = p[ll] ? p + ll + 1 : NULL;
        if (strncmp(ln, "0x", 2)) continue;
        char *e;
        uint64_t a = strtoull(ln, &e, 16);
        if (*e != ':') continue;
        e++;
        int sp = 0;
        while (e[sp] == ' ') sp++;
        int depth = (sp - 1) / 2;
        const char *t = e + sp;
        if (*t != '(' || depth > 1) continue;
        int bal = 0;
        const char *q = t;
        for (; *q; q++) {
            if (*q == '(') bal++;
            else if (*q == ')' && --bal == 0) break;
        }
        if (!*q) continue;
        const char *nm = skip_sp(q + 1), *eq = strstr(nm, " = ");
        size_t nl = eq ? (size_t)(eq - nm) : strlen(nm);
        while (nl && nm[nl - 1] == ' ') nl--;
        if (!nl) continue;
        MxVar *x = &v[n];
        memset(x, 0, sizeof(*x));
        x->addr = a;
        x->depth = depth;
        snprintf(x->type, sizeof(x->type), "%.*s", (int)(q - t - 1), t + 1);
        snprintf(x->value, sizeof(x->value), "%s", eq ? skip_sp(eq + 3) : "");
        if (!depth) {
            snprintf(x->name, sizeof(x->name), "%.*s", (int)nl, nm);
            x->parent = -1;
            top = n;
            kids = 0;
        } else {
            if (top < 0 || ++kids > 48) continue;
            x->parent = top;
            snprintf(x->name, sizeof(x->name), "%s%s%.*s", v[top].name, nm[0] == '[' ? "" : strchr(v[top].type, '*') ? "->" : ".", (int)nl, nm);
        }
        n++;
    }
    return n;
}
int mx_type_size(const char *type) {
    char t[64];
    const char *p = skip_sp(type);
    for (;;) {
        if (!strncmp(p, "const ", 6)) p = skip_sp(p + 6);
        else if (!strncmp(p, "volatile ", 9)) p = skip_sp(p + 9);
        else break;
    }
    snprintf(t, sizeof(t), "%s", p);
    size_t n = strlen(t);
    while (n && t[n - 1] == ' ') t[--n] = 0;
    uint64_t mul = 1;
    char *br = strchr(t, '[');
    if (br) {
        for (char *b = br; b && *b == '['; b = strchr(b + 1, '[')) mul *= strtoull(b + 1, NULL, 10);
        *br = 0;
        n = strlen(t);
        while (n && t[n - 1] == ' ') t[--n] = 0;
    }
    if (!mul || mul > (1u << 24)) return 0;
    int es = 0;
    if (strchr(t, '*')) es = 8;
    static const char *const n1[] = { "char", "signed char", "unsigned char", "_Bool", "bool", "int8_t", "uint8_t" };
    static const char *const n2[] = { "short", "unsigned short", "short int", "unsigned short int", "int16_t", "uint16_t", "char16_t" };
    static const char *const n4[] = { "int", "unsigned int", "unsigned", "float", "int32_t", "uint32_t", "wchar_t", "char32_t" };
    static const char *const n8[] = { "long", "unsigned long", "long long", "unsigned long long", "long int", "unsigned long int", "long long int", "double", "size_t", "ssize_t", "ptrdiff_t", "intptr_t", "uintptr_t", "int64_t", "uint64_t", "off_t" };
    for (size_t i = 0; i < PAP_COUNTOF(n1); i++) if (!strcmp(t, n1[i])) es = 1;
    for (size_t i = 0; i < PAP_COUNTOF(n2); i++) if (!strcmp(t, n2[i])) es = 2;
    for (size_t i = 0; i < PAP_COUNTOF(n4); i++) if (!strcmp(t, n4[i])) es = 4;
    for (size_t i = 0; i < PAP_COUNTOF(n8); i++) if (!strcmp(t, n8[i])) es = 8;
    if (!strcmp(t, "long double")) es = (int)sizeof(long double);
    return es ? (int)(mul * (uint64_t)es) : 0;
}
void mx_fill_sizes(MxVar *v, int n) {
    for (int i = 0; i < n; i++) if (!v[i].size) v[i].size = (uint64_t)mx_type_size(v[i].type);
    for (int i = 0; i < n; i++) {
        if (v[i].size || v[i].depth != 1) continue;
        int p = v[i].parent;
        uint64_t end = p >= 0 && v[p].size ? v[p].addr + v[p].size : 0;
        uint64_t next = i + 1 < n && v[i + 1].depth == 1 && v[i + 1].parent == p ? v[i + 1].addr : end;
        if (next > v[i].addr) v[i].size = next - v[i].addr;
    }
}
int mx_parse_regs(const char *s, uint64_t *sp, uint64_t *fp) {
    const char *a = strstr(s, "sp = 0x"), *b = strstr(s, "fp = 0x");
    if (!a || !b) return 0;
    *sp = strtoull(a + 5, NULL, 16);
    *fp = strtoull(b + 5, NULL, 16);
    return 1;
}
int mx_parse_regions(const char *s, MxRegion *r, int max) {
    int n = 0;
    for (const char *p = strstr(s, "[0x"); p && n < max; p = strstr(p + 1, "\n[0x")) {
        if (*p == '\n') p++;
        char *e;
        uint64_t lo = strtoull(p + 1, &e, 16);
        if (*e != '-') continue;
        uint64_t hi = strtoull(e + 1, &e, 16);
        if (*e != ')' || hi <= lo) continue;
        const char *q = skip_sp(e + 1);
        MxRegion *x = &r[n++];
        memset(x, 0, sizeof(*x));
        x->lo = lo;
        x->hi = hi;
        snprintf(x->perm, sizeof(x->perm), "%.3s", q);
        q = skip_sp(q + PAP_MIN(strlen(q), (size_t)3));
        size_t k = 0;
        while (q[k] && q[k] != '\n' && q[k] != ' ' && k + 1 < sizeof(x->name)) { x->name[k] = q[k]; k++; }
        x->name[k] = 0;
    }
    return n;
}
int mx_region_at(const MxRegion *r, int n, uint64_t a) {
    for (int i = 0; i < n; i++) if (a >= r[i].lo && a < r[i].hi) return i;
    return -1;
}
int mx_is_pointer(const MxRegion *r, int n, uint64_t v) {
    if (v < 0x100000000ull || v > 0x7fffffffffffull) return 0;
    int i = mx_region_at(r, n, v);
    return i >= 0 && r[i].perm[0] == 'r';
}
static void block_where(const char *frames, const char *image, char *out, size_t cap) {
    char tag[80];
    snprintf(tag, sizeof(tag), "(%s) ", image);
    char parts[4][96];
    int np = 0;
    for (const char *p = strstr(frames, tag); p; p = strstr(p + 1, tag)) {
        const char *f = p + strlen(tag), *e = strstr(f, " | ");
        size_t fl = e ? (size_t)(e - f) : line_len(f);
        while (fl && (f[fl - 1] == ' ' || f[fl - 1] == '\r')) fl--;
        char one[96];
        size_t k = 0;
        int sp = 0;
        for (size_t i = 0; i < fl && k + 1 < sizeof(one); i++) {
            if (f[i] == ' ') { if (!sp) one[k++] = ' '; sp = 1; }
            else { one[k++] = f[i]; sp = 0; }
        }
        one[k] = 0;
        if (np < 4) snprintf(parts[np++], sizeof(parts[0]), "%s", one);
        else { memmove(parts[0], parts[1], sizeof(parts[0]) * 3); snprintf(parts[3], sizeof(parts[0]), "%s", one); }
    }
    size_t k = 0;
    out[0] = 0;
    for (int i = np - 1; i >= 0 && k + 8 < cap; i--) k += (size_t)snprintf(out + k, cap - k, "%s%s", i < np - 1 ? " ← " : "", parts[i]);
}
int mx_parse_blocks(const char *s, const char *image, MxBlock *b, int max) {
    int n = 0;
    for (const char *p = s; p && *p;) {
        size_t ll = line_len(p);
        const char *next = p[ll] ? p + ll + 1 : NULL;
        int alloc = !strncmp(p, "ALLOC 0x", 8), fr = !strncmp(p, "FREE ", 5) || !strncmp(p, "FREE\t", 5);
        if (alloc || fr) {
            char *e;
            uint64_t lo = strtoull(p + (alloc ? 6 : 5), &e, 16), hi = lo;
            if (*e == '-') hi = strtoull(e + 1, &e, 16) + 1;
            int at = -1;
            for (int i = 0; i < n; i++) if (b[i].lo == lo) at = i;
            if (fr && at >= 0) { b[at] = b[--n]; }
            else if (alloc && hi > lo) {
                const char *colon = strstr(p, "]:");
                char line[4096];
                snprintf(line, sizeof(line), "%.*s", (int)PAP_MIN(ll, sizeof(line) - 1), p);
                char where[200];
                block_where(colon ? line + (colon - p) : line, image, where, sizeof(where));
                if (where[0]) {
                    if (at < 0 && n < max) at = n++;
                    if (at >= 0) {
                        b[at].lo = lo;
                        b[at].hi = hi;
                        snprintf(b[at].where, sizeof(b[at].where), "%s", where);
                    }
                } else if (at >= 0) b[at] = b[--n];
            }
        }
        p = next;
    }
    return n;
}
int mx_parse_heap(const char *s, uint64_t *addr, int max) {
    int n = 0;
    for (const char *p = s; p && *p && n < max;) {
        size_t ll = line_len(p);
        if (!strncmp(p, "0x", 2)) {
            char *e;
            uint64_t a = strtoull(p, &e, 16);
            if (*e == ':' && a) addr[n++] = a;
        }
        p = p[ll] ? p + ll + 1 : NULL;
    }
    return n;
}
int mx_parse_lookup(const char *s, char *out, size_t cap) {
    const char *ad = strstr(s, "Address: "), *sm = strstr(s, "Summary: ");
    out[0] = 0;
    if (!ad) return 0;
    const char *sec = strchr(ad, '(');
    char secn[96] = "";
    if (sec && sec < ad + line_len(ad)) {
        const char *dot = strchr(sec, '.');
        const char *cl = strchr(sec, ')');
        if (dot && cl && dot < cl) snprintf(secn, sizeof(secn), "%.*s", (int)(cl - dot - 1), dot + 1);
    }
    int code = strstr(secn, "__TEXT") != NULL;
    char sum[160] = "";
    if (sm) {
        const char *v = sm + 9, *tick = strchr(v, '`');
        if (tick && tick < v + line_len(v)) v = tick + 1;
        snprintf(sum, sizeof(sum), "%.*s", (int)PAP_MIN(line_len(v), sizeof(sum) - 1), v);
    }
    if (code) snprintf(out, cap, "Code · %s", sum[0] ? sum : secn);
    else if (strstr(secn, "__const") || strstr(secn, "__cstring") || strstr(secn, "CONST")) snprintf(out, cap, "Constant · %s%s(%s)", sum, sum[0] ? " " : "", secn);
    else snprintf(out, cap, "Global · %s%s(%s)", sum, sum[0] ? " " : "", secn);
    return code ? 1 : 2;
}
static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
int mx_pattern(const char *q, int unit, int be, uint8_t *pat, int cap) {
    q = skip_sp(q);
    int n = 0;
    if (*q == '"') {
        for (const char *p = q + 1; *p && *p != '"' && n < cap; p++) {
            int c = (unsigned char)*p;
            if (c == '\\' && p[1]) {
                p++;
                c = *p == 'n' ? 10 : *p == 't' ? 9 : *p == 'r' ? 13 : *p == '0' ? 0 : (unsigned char)*p;
            }
            pat[n++] = (uint8_t)c;
        }
        return n;
    }
    int toks = 0, allhex = 1;
    for (const char *p = q; *p;) {
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        int k = 0;
        while (p[k] && p[k] != ' ' && p[k] != ',') { if (hexval((unsigned char)p[k]) < 0) allhex = 0; k++; }
        if (k > 2) allhex = 0;
        toks++;
        p += k;
    }
    if (toks >= 2 && allhex) {
        for (const char *p = q; *p && n < cap;) {
            while (*p == ' ' || *p == ',') p++;
            if (!*p) break;
            int v = hexval((unsigned char)*p);
            if (p[1] && p[1] != ' ' && p[1] != ',') { v = v * 16 + hexval((unsigned char)p[1]); p++; }
            pat[n++] = (uint8_t)v;
            p++;
        }
        return n;
    }
    ConvVal v;
    if (toks != 1 || !conv_parse(q, &v)) return 0;
    if (v.is_float) {
        if (unit == 4) { float f = (float)v.d; uint32_t u; memcpy(&u, &f, 4); for (int i = 0; i < 4; i++) pat[i] = (uint8_t)(u >> (8 * (be ? 3 - i : i))); return 4; }
        uint64_t u;
        memcpy(&u, &v.d, 8);
        for (int i = 0; i < 8; i++) pat[i] = (uint8_t)(u >> (8 * (be ? 7 - i : i)));
        return 8;
    }
    int sz = PAP_CLAMP(unit, 1, 8);
    while (sz < 8 && v.bits > sz * 8) sz *= 2;
    for (int i = 0; i < sz && i < cap; i++) pat[i] = (uint8_t)(v.u >> (8 * (be ? sz - 1 - i : i)));
    return PAP_MIN(sz, cap);
}
int64_t mx_find(const uint8_t *buf, int64_t n, const uint8_t *pat, int pn, int64_t from, int dir) {
    if (pn <= 0 || n < pn) return -1;
    int64_t last = n - pn;
    for (int64_t k = 0; k <= last; k++) {
        int64_t i = dir > 0 ? (from + 1 + k) % (last + 1) : ((from - 1 - k) % (last + 1) + (last + 1)) % (last + 1);
        if (i >= 0 && !memcmp(buf + i, pat, (size_t)pn)) return i;
    }
    return -1;
}
int64_t mx_count(const uint8_t *buf, int64_t n, const uint8_t *pat, int pn) {
    int64_t c = 0;
    for (int64_t i = 0; pn > 0 && i + pn <= n; i++) c += !memcmp(buf + i, pat, (size_t)pn);
    return c;
}
int mx_utf8(const uint8_t *b, int64_t avail, uint32_t *cp) {
    uint8_t c = b[0];
    int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (!n || n > avail) return 0;
    uint32_t v = n == 1 ? c : n == 2 ? c & 31u : n == 3 ? c & 15u : c & 7u;
    for (int i = 1; i < n; i++) {
        if ((b[i] >> 6) != 2) return 0;
        v = (v << 6) | (b[i] & 63u);
    }
    if ((n == 2 && v < 0x80) || (n == 3 && v < 0x800) || (n == 4 && (v < 0x10000 || v > 0x10ffff)) || (v >= 0xd800 && v < 0xe000)) return 0;
    *cp = v;
    return n;
}
uint64_t mx_load(const uint8_t *b, int n, int be) {
    uint64_t u = 0;
    for (int i = 0; i < n; i++) u |= (uint64_t)b[i] << (8 * (be ? n - 1 - i : i));
    return u;
}
#define HBITS 16
typedef struct { uint64_t a; MxHist h; } HSlot;
static HSlot HT[1 << HBITS];
static int HN;
void mx_hist_clear(void) {
    memset(HT, 0, sizeof(HT));
    HN = 0;
}
static HSlot *slot(uint64_t a, int add) {
    if (add && HN > (1 << HBITS) * 3 / 4) mx_hist_clear();
    uint32_t i = (uint32_t)((a * 0x9E3779B97F4A7C15ull) >> (64 - HBITS));
    for (int k = 0; k < (1 << HBITS); k++, i = (i + 1) & ((1u << HBITS) - 1)) {
        if (HT[i].a == a) return &HT[i];
        if (!HT[i].a) {
            if (!add) return NULL;
            HT[i].a = a;
            HN++;
            return &HT[i];
        }
    }
    return NULL;
}
void mx_diff(uint64_t a0, const uint8_t *was, int64_t n0, uint64_t b0, const uint8_t *now, int64_t n1, const MxHist *at) {
    if (!was || !now) return;
    uint64_t lo = PAP_MAX(a0, b0), hi = PAP_MIN(a0 + (uint64_t)n0, b0 + (uint64_t)n1);
    for (uint64_t a = lo; a < hi; a++) {
        uint8_t o = was[a - a0], v = now[a - b0];
        if (o == v || !a) continue;
        HSlot *s = slot(a, 1);
        if (!s) continue;
        int cnt = s->h.count + 1;
        s->h = *at;
        s->h.count = cnt;
        s->h.old = o;
        s->h.now = v;
    }
}
void mx_hist_text(const MxHist *h, int step, char *out, size_t cap) {
    int ago = step - h->step;
    const char *fn = mx_file_name(h->file);
    char when[40], where[120], times[32] = "";
    if (ago <= 0) snprintf(when, sizeof(when), "in the last step");
    else snprintf(when, sizeof(when), "%d step%s ago", ago, ago == 1 ? "" : "s");
    if (h->single || h->line == h->to) snprintf(where, sizeof(where), "by line %d", h->line);
    else snprintf(where, sizeof(where), "between line %d and line %d", h->line, h->to);
    if (h->count > 1) snprintf(times, sizeof(times), " · %d changes", h->count);
    snprintf(out, cap, "Changed %s %s%s%s%s: %02x → %02x%s", when, where, fn[0] ? " (" : "", fn, fn[0] ? ")" : "", h->old, h->now, times);
}
const MxHist *mx_hist(uint64_t a) {
    if (!a) return NULL;
    HSlot *s = slot(a, 0);
    return s ? &s->h : NULL;
}
static char FILES[32][256];
static int NFILES;
int mx_file_id(const char *path) {
    if (!path || !*path) return -1;
    for (int i = 0; i < NFILES; i++) if (!strcmp(FILES[i], path)) return i;
    if (NFILES >= 32) return -1;
    snprintf(FILES[NFILES], sizeof(FILES[0]), "%s", path);
    return NFILES++;
}
static const char *mx_file_name(int id) {
    if (id < 0 || id >= NFILES) return "";
    const char *s = strrchr(FILES[id], '/');
    return s ? s + 1 : FILES[id];
}
const MxType MX_TYPES[11] = { { "char", 1, 3 }, { "unsigned char", 1, 0 }, { "short", 2, 1 }, { "unsigned short", 2, 0 }, { "int", 4, 1 }, { "unsigned int", 4, 0 },
                               { "long", 8, 1 }, { "unsigned long", 8, 0 }, { "float", 4, 2 }, { "double", 8, 2 }, { "pointer", 8, 4 } };
void mx_format(const uint8_t *b, const MxType *t, int be, char *out, size_t cap) {
    uint64_t u = mx_load(b, t->size, be);
    if (t->kind == 2 && t->size == 4) { uint32_t w = (uint32_t)u; float f; memcpy(&f, &w, 4); snprintf(out, cap, "%.9g", (double)f); }
    else if (t->kind == 2) { double d; memcpy(&d, &u, 8); snprintf(out, cap, "%.17g", d); }
    else if (t->kind == 4) snprintf(out, cap, "0x%016llx", (unsigned long long)u);
    else if (t->kind == 3) snprintf(out, cap, u >= 32 && u < 127 ? "%d '%c'" : "%d", (int)(int8_t)u, (int)u);
    else if (t->kind == 1) {
        int64_t sv = t->size < 8 && (u >> (t->size * 8 - 1)) & 1 ? (int64_t)(u | ~((1ull << (t->size * 8)) - 1)) : (int64_t)u;
        snprintf(out, cap, "%lld", (long long)sv);
    } else snprintf(out, cap, "%llu", (unsigned long long)u);
}
const MxFmt MX_FMTS[17] = {
    { 1, MXK_HEX, "hex", "Hex bytes" }, { 2, MXK_HEX, "hex16", "Hex 16-bit" }, { 4, MXK_HEX, "hex32", "Hex 32-bit" }, { 8, MXK_HEX, "hex64", "Hex 64-bit" },
    { 1, MXK_SIGNED, "int8", "int8_t · signed char" }, { 2, MXK_SIGNED, "int16", "int16_t · short" }, { 4, MXK_SIGNED, "int32", "int32_t · int" }, { 8, MXK_SIGNED, "int64", "int64_t · long long" },
    { 1, MXK_UNSIGNED, "uint8", "uint8_t · unsigned char" }, { 2, MXK_UNSIGNED, "uint16", "uint16_t · unsigned short" }, { 4, MXK_UNSIGNED, "uint32", "uint32_t · unsigned int" }, { 8, MXK_UNSIGNED, "uint64", "uint64_t · unsigned long long" },
    { 4, MXK_FLOAT, "float", "float (32-bit)" }, { 8, MXK_FLOAT, "double", "double (64-bit)" }, { 1, MXK_BINARY, "binary", "Binary — every bit" },
    { 1, MXK_ASCII, "ASCII", "ASCII text" }, { 1, MXK_UTF8, "UTF-8", "UTF-8 text" } };
int mx_fmt_find(int size, int kind) {
    for (int i = 0; i < 17; i++) if (MX_FMTS[i].size == size && MX_FMTS[i].kind == kind) return i;
    return 0;
}
