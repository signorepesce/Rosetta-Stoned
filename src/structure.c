#include "structure.h"
#include "lang.h"
#include <ctype.h>
#include <strings.h>
#define SCAN_LIMIT (2u << 20)
static int closing_of(int c) { return c == '(' ? ')' : c == '[' ? ']' : c == '{' ? '}' : 0; }
static int opening_of(int c) { return c == ')' ? '(' : c == ']' ? '[' : c == '}' ? '{' : 0; }
static int64_t scan_forward(Doc *d, uint64_t from, int open, int close) {
    char buf[65536];
    int depth = 0;
    uint64_t p = from, end = PAP_MIN(d->len, from + SCAN_LIMIT);
    while (p < end) {
        uint64_t n = doc_read(d, p, PAP_MIN((uint64_t)sizeof(buf), end - p), buf);
        for (uint64_t i = 0; i < n; i++) {
            if (buf[i] == open) depth++;
            else if (buf[i] == close && --depth == 0) return (int64_t)(p + i);
        }
        p += n;
    }
    return -1;
}
static int64_t scan_backward(Doc *d, uint64_t from, int open, int close) {
    char buf[65536];
    int depth = 0;
    uint64_t hi = from + 1, lo_lim = from > SCAN_LIMIT ? from - SCAN_LIMIT : 0;
    while (hi > lo_lim) {
        uint64_t lo = hi - PAP_MIN((uint64_t)sizeof(buf), hi - lo_lim);
        doc_read(d, lo, hi - lo, buf);
        for (uint64_t i = hi - lo; i-- > 0;) {
            if (buf[i] == close) depth++;
            else if (buf[i] == open && --depth == 0) return (int64_t)(lo + i);
        }
        hi = lo;
    }
    return -1;
}
int struct_bracket_pair(Doc *d, uint64_t off, uint64_t *a, uint64_t *b) {
    int c = doc_byte(d, off);
    if (closing_of(c)) {
        int64_t m = scan_forward(d, off, c, closing_of(c));
        if (m >= 0) { *a = off; *b = (uint64_t)m; return 1; }
    }
    int p = off ? doc_byte(d, off - 1) : -1;
    if (opening_of(p)) {
        int64_t m = scan_backward(d, off - 1, opening_of(p), p);
        if (m >= 0) { *a = (uint64_t)m; *b = off - 1; return 1; }
    }
    if (closing_of(p)) {
        int64_t m = scan_forward(d, off - 1, p, closing_of(p));
        if (m >= 0) { *a = off - 1; *b = (uint64_t)m; return 1; }
    }
    return 0;
}
static const struct { const char *kw, *kind; } DEFS[] = {
    { "def", "def" }, { "class", "class" }, { "struct", "struct" }, { "enum", "enum" }, { "union", "union" },
    { "interface", "interface" }, { "trait", "trait" }, { "impl", "impl" }, { "fn", "fn" }, { "func", "func" },
    { "function", "function" }, { "fun", "fun" }, { "sub", "sub" }, { "proc", "proc" }, { "module", "module" },
    { "namespace", "namespace" }, { "object", "object" }, { "record", "record" }, { "protocol", "protocol" },
    { "extension", "extension" }, { "macro", "macro" }, { "type", "type" }, { "typedef", "typedef" },
    { "procedure", "procedure" }, { "program", "program" }, { "package", "package" }, { "defn", "defn" },
    { "defun", "defun" }, { "defmodule", "module" }, { "subroutine", "subroutine" },
};
static const char *NOT_FUNCS[] = { "if", "for", "while", "switch", "return", "sizeof", "else", "do", "case", "catch", "foreach", NULL };
static int ident_at(const char *s, int n, int i, char *out, int cap) {
    int k = 0;
    while (i < n && (isalnum((unsigned char)s[i]) || s[i] == '_' || (unsigned char)s[i] >= 0x80) && k + 1 < cap) out[k++] = s[i++];
    out[k] = 0;
    return k;
}
int struct_symbols(Doc *d, Sym **out) {
    const Lang *L = lang_get(d->lang);
    int md = L->mode == LMODE_MARKDOWN;
    Sym *v = NULL;
    int n = 0, cap = 0;
    uint64_t lines = PAP_MIN(doc_line_count(d), (uint64_t)500000);
    char buf[1024];
    for (uint64_t ln = 0; ln < lines; ln++) {
        uint64_t ls = doc_line_start(d, ln), le = doc_line_end(d, ln);
        int len = (int)doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)sizeof(buf) - 1), buf);
        buf[len] = 0;
        int i = 0;
        while (i < len && (buf[i] == ' ' || buf[i] == '\t')) i++;
        if (i == len) continue;
        Sym s = { "", "", (int64_t)ln };
        if (md) {
            if (buf[i] != '#') continue;
            int h = i;
            while (h < len && buf[h] == '#') h++;
            while (h < len && buf[h] == ' ') h++;
            snprintf(s.name, sizeof(s.name), "%.*s", len - h, buf + h);
            snprintf(s.kind, sizeof(s.kind), "h%d", PAP_MIN(h - i, 6));
        } else {
            char w[128];
            int j = i, found = 0;
            for (int guard = 0; guard < 6 && j < len; guard++) {
                int k = ident_at(buf, len, j, w, sizeof(w));
                if (!k) break;
                int def = -1;
                for (size_t q = 0; q < PAP_COUNTOF(DEFS); q++) if (!strcmp(w, DEFS[q].kw)) { def = (int)q; break; }
                if (def >= 0 && !strcmp(w, "typedef")) {
                    if (buf[len - 1] == ';') {
                        int e = len - 1;
                        while (e > 0 && (buf[e - 1] == ' ' || buf[e - 1] == ')')) e--;
                        int st = e;
                        while (st > 0 && (isalnum((unsigned char)buf[st - 1]) || buf[st - 1] == '_')) st--;
                        if (e > st) { snprintf(s.name, sizeof(s.name), "%.*s", e - st, buf + st); snprintf(s.kind, sizeof(s.kind), "typedef"); found = 1; }
                    }
                    break;
                }
                if (def >= 0) {
                    int t = j + k;
                    while (t < len && (buf[t] == ' ' || buf[t] == '\t' || buf[t] == '*' || buf[t] == '&')) t++;
                    if (ident_at(buf, len, t, s.name, sizeof(s.name)) && strcmp(s.name, "fn")) {
                        snprintf(s.kind, sizeof(s.kind), "%s", DEFS[def].kind);
                        found = 1;
                    }
                    break;
                }
                j += k;
                while (j < len && buf[j] == ' ') j++;
            }
            if (!found && i == 0 && (isalpha((unsigned char)buf[0]) || buf[0] == '_')) {
                char *paren = strchr(buf, '(');
                if (paren && buf[len - 1] != ';' && !strstr(buf, "=") && buf[0] != '#') {
                    int e = (int)(paren - buf);
                    while (e > 0 && buf[e - 1] == ' ') e--;
                    int st = e;
                    while (st > 0 && (isalnum((unsigned char)buf[st - 1]) || buf[st - 1] == '_' || buf[st - 1] == ':' || buf[st - 1] == '~')) st--;
                    if (e > st && st > 0) {
                        snprintf(s.name, sizeof(s.name), "%.*s", e - st, buf + st);
                        int bad = 0;
                        for (const char **q = NOT_FUNCS; *q; q++) if (!strcmp(s.name, *q)) bad = 1;
                        if (!bad) { snprintf(s.kind, sizeof(s.kind), "function"); found = 1; }
                    }
                }
            }
            if (!found) continue;
        }
        PAP_GROW(v, cap, n + 1);
        v[n++] = s;
    }
    *out = v;
    return n;
}
static int indent_of(const char *s, int n) {
    int c = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] == ' ') c++;
        else if (s[i] == '\t') c = (c / 4 + 1) * 4;
        else return c;
    }
    return -1;
}
int struct_fold_range(Doc *d, int64_t L, int64_t *last) {
    if (L < 0 || (uint64_t)L >= d->lf) return 0;
    char buf[4096];
    uint64_t ls = doc_line_start(d, (uint64_t)L), le = doc_line_end(d, (uint64_t)L);
    int n = (int)doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)sizeof(buf)), buf);
    int depth = 0, open_at = -1;
    for (int i = 0; i < n; i++) {
        if (buf[i] == '{' || buf[i] == '[' || buf[i] == '(') { if (depth++ == 0 || open_at < 0) open_at = i; }
        else if ((buf[i] == '}' || buf[i] == ']' || buf[i] == ')') && depth > 0) { if (--depth == 0) open_at = -1; }
    }
    if (depth > 0 && open_at >= 0) {
        uint64_t a, b;
        if (struct_bracket_pair(d, ls + (uint64_t)open_at, &a, &b)) {
            int64_t m = (int64_t)doc_line_of(d, b);
            if (m > L + 1) { *last = m - 1; return 1; }
            if (m == L + 1) return 0;
        }
    }
    int base = indent_of(buf, n);
    if (base < 0) return 0;
    int64_t end = L;
    for (int64_t k = L + 1; (uint64_t)k <= d->lf && k < L + 200000; k++) {
        uint64_t s2 = doc_line_start(d, (uint64_t)k), e2 = doc_line_end(d, (uint64_t)k);
        int m = (int)doc_read(d, s2, PAP_MIN(e2 - s2, (uint64_t)256), buf);
        int ind = indent_of(buf, m);
        if (ind < 0) continue;
        if (ind <= base) break;
        end = k;
    }
    if (end > L) { *last = end; return 1; }
    return 0;
}
