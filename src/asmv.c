#include "asmv.h"
#include <ctype.h>
typedef struct { char *s; size_t n, cap; int *m; size_t nm, capm; } Out;
static void put(Out *o, const char *s, size_t n) {
    if (o->n + n + 2 > o->cap) {
        size_t c = o->cap ? o->cap : 4096;
        while (c < o->n + n + 2) c *= 2;
        o->s = xrealloc(o->s, c);
        o->cap = c;
    }
    memcpy(o->s + o->n, s, n);
    o->n += n;
    o->s[o->n] = 0;
}
static void emit(Out *o, const char *s, size_t n, int src) {
    put(o, s, n);
    put(o, "\n", 1);
    PAP_GROW(o->m, o->capm, o->nm + 1);
    o->m[o->nm++] = src;
}
static int starts(const char *p, const char *e, const char *w) {
    size_t k = strlen(w);
    return (size_t)(e - p) >= k && !memcmp(p, w, k);
}
static int is_word(const char *p, const char *e, const char *w) {
    size_t k = strlen(w);
    return starts(p, e, w) && (p + k == e || p[k] == ' ' || p[k] == '\t');
}
static const char *skip_ws(const char *p, const char *e) {
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    return p;
}
static const char *word_end(const char *p, const char *e) {
    while (p < e && *p != ' ' && *p != '\t') p++;
    return p;
}
static const char *cut_comment(const char *p, const char *e, int x86) {
    int q = 0;
    for (const char *x = p; x < e; x++) {
        if (*x == '"' && (x == p || x[-1] != '\\')) q = !q;
        if (q) continue;
        if (x86 ? *x == '#' : (*x == ';' || (*x == '/' && x + 1 < e && x[1] == '/'))) { e = x; break; }
    }
    while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    return e;
}
static int quoted(const char **pp, const char *e, char *out, size_t cap) {
    const char *p = skip_ws(*pp, e);
    if (p >= e || *p != '"') return 0;
    const char *q = memchr(p + 1, '"', (size_t)(e - p - 1));
    if (!q) return 0;
    snprintf(out, cap, "%.*s", (int)(q - p - 1), p + 1);
    *pp = q + 1;
    return 1;
}
static int file_ours(const char *p, const char *e, const char *base, const char *tok, int *num) {
    p = skip_ws(p + 5, e);
    char *x;
    long n = strtol(p, &x, 10);
    if (x == p || n < 0 || n > 63) return 0;
    *num = (int)n;
    const char *c = x;
    char a[1024], b[1024], full[2100];
    if (!quoted(&c, e, a, sizeof(a))) return 0;
    if (!quoted(&c, e, b, sizeof(b))) snprintf(full, sizeof(full), "%s", a);
    else if (b[0] == '/') snprintf(full, sizeof(full), "%s", b);
    else snprintf(full, sizeof(full), "%s/%s", a, b);
    size_t fl = strlen(full), bl = strlen(base);
    return strstr(full, tok) && fl > bl && full[fl - bl - 1] == '/' && !strcmp(full + fl - bl, base);
}
static int data_dir(const char *p, const char *e) {
    static const char *const K[] = { ".asciz", ".ascii", ".string", ".byte", ".short", ".hword", ".word", ".long", ".quad", ".octa", ".zero", ".space", ".zerofill", ".comm", ".lcomm", ".fill", ".4byte", ".8byte" };
    size_t n = (size_t)(word_end(p, e) - p);
    for (size_t i = 0; i < PAP_COUNTOF(K); i++)
        if (strlen(K[i]) == n && !memcmp(p, K[i], n)) return 1;
    return 0;
}
static int internal_label(const char *p, const char *e) {
    static const char *const K[] = { "Ltmp", "Lfunc_", "Lloh", "Ldebug", "Linfo", "Lset", "Lsec", "Lcu_", "Lline", "Lnames", "Lexception", "Lstr_", "Laddr", "Lrnglists", "Lloclists", "Ltypes", "Lcst_", "Lttbase", "Lcfi", "Lmlt", "Lpub", "Lskel", "Labbrev" };
    for (size_t i = 0; i < PAP_COUNTOF(K); i++)
        if (starts(p, e, K[i])) return 1;
    return 0;
}
static void emit_insn(Out *o, const char *p, const char *e, int x86, int src) {
    char b[600];
    const char *m = word_end(p, e), *r = skip_ws(m, e);
    const char *re = cut_comment(r, e, x86);
    int k = snprintf(b, sizeof(b), "        %-7.*s ", (int)PAP_MIN(m - p, 64), p);
    for (const char *x = r; x < re && k < (int)sizeof(b) - 1; x++) b[k++] = *x == '\t' ? ' ' : *x;
    while (k > 0 && b[k - 1] == ' ') k--;
    emit(o, b, (size_t)k, src);
}
char *asm_parse(const char *s, const char *base, const char *tok, int x86, const char *head, int **map, int *nmap, size_t *outn) {
    Out o = { 0 };
    uint64_t mine = 0;
    int cur = -1, skip = 0;
    if (head) { emit(&o, head, strlen(head), -1); emit(&o, "", 0, -1); }
    const char *end = s + strlen(s);
    for (const char *a = s; a < end;) {
        const char *e = memchr(a, '\n', (size_t)(end - a));
        if (!e) e = end;
        const char *p = skip_ws(a, e), *ln = a;
        a = e + 1;
        if (p >= e || *p == ';' || *p == '#') continue;
        if (*p == '.') {
            int n;
            if (starts(p, e, ".file") && file_ours(p, e, base, tok, &n)) mine |= 1ull << n;
            else if (starts(p, e, ".loc\t") || starts(p, e, ".loc ")) {
                char *x;
                long f = strtol(p + 5, &x, 10), L = strtol(x, NULL, 10);
                cur = f >= 0 && f < 64 && (mine >> f & 1) && L > 0 ? (int)L - 1 : -1;
            } else if (is_word(p, e, ".section") || is_word(p, e, ".text") || is_word(p, e, ".data") || is_word(p, e, ".const") || is_word(p, e, ".cstring")) {
                char sec[200];
                snprintf(sec, sizeof(sec), "%.*s", (int)PAP_MIN(e - p, 199), p);
                skip = strstr(sec, "__DWARF") || strstr(sec, "__LD,") || strstr(sec, "__eh_frame") || strstr(sec, "debug");
                cur = -1;
            } else if (!skip && data_dir(p, e)) emit_insn(&o, p, e, x86, -1);
            continue;
        }
        if (skip) continue;
        if (p == ln) {
            const char *c = memchr(p, ':', (size_t)(e - p));
            if (!c || internal_label(p, e)) continue;
            if (*p != 'L' && *p != 'l') {
                cur = -1;
                if (o.nm && o.n >= 2 && o.s[o.n - 2] != '\n') emit(&o, "", 0, -1);
            }
            emit(&o, p, (size_t)(c - p + 1), -1);
            continue;
        }
        emit_insn(&o, p, e, x86, cur);
    }
    if (!o.s) put(&o, "", 0);
    *map = o.m;
    *nmap = (int)o.nm;
    *outn = o.n;
    return o.s;
}
