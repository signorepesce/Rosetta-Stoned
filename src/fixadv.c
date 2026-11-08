#include "fixadv.h"
#include <ctype.h>
typedef struct { const char *msg, *code, *src; size_t n, la, lb; int line, col; FxSug *out; int max, k; } Fx;
static const char *const HDR[][2] = {
    { "printf", "stdio.h" }, { "fprintf", "stdio.h" }, { "sprintf", "stdio.h" }, { "snprintf", "stdio.h" }, { "scanf", "stdio.h" }, { "fscanf", "stdio.h" },
    { "sscanf", "stdio.h" }, { "puts", "stdio.h" }, { "fputs", "stdio.h" }, { "fgets", "stdio.h" }, { "putchar", "stdio.h" }, { "getchar", "stdio.h" },
    { "fopen", "stdio.h" }, { "fclose", "stdio.h" }, { "fread", "stdio.h" }, { "fwrite", "stdio.h" }, { "fseek", "stdio.h" }, { "ftell", "stdio.h" },
    { "perror", "stdio.h" }, { "fflush", "stdio.h" }, { "FILE", "stdio.h" }, { "EOF", "stdio.h" }, { "stdin", "stdio.h" }, { "stdout", "stdio.h" },
    { "stderr", "stdio.h" }, { "remove", "stdio.h" }, { "rename", "stdio.h" }, { "malloc", "stdlib.h" }, { "calloc", "stdlib.h" }, { "realloc", "stdlib.h" },
    { "free", "stdlib.h" }, { "exit", "stdlib.h" }, { "abort", "stdlib.h" }, { "atoi", "stdlib.h" }, { "atol", "stdlib.h" }, { "atof", "stdlib.h" },
    { "strtol", "stdlib.h" }, { "strtoul", "stdlib.h" }, { "strtod", "stdlib.h" }, { "qsort", "stdlib.h" }, { "bsearch", "stdlib.h" }, { "rand", "stdlib.h" },
    { "srand", "stdlib.h" }, { "abs", "stdlib.h" }, { "labs", "stdlib.h" }, { "getenv", "stdlib.h" }, { "system", "stdlib.h" }, { "EXIT_SUCCESS", "stdlib.h" },
    { "EXIT_FAILURE", "stdlib.h" }, { "arc4random", "stdlib.h" }, { "arc4random_uniform", "stdlib.h" }, { "NULL", "stddef.h" }, { "size_t", "stddef.h" },
    { "ptrdiff_t", "stddef.h" }, { "offsetof", "stddef.h" }, { "strlen", "string.h" }, { "strcpy", "string.h" }, { "strncpy", "string.h" },
    { "strcat", "string.h" }, { "strncat", "string.h" }, { "strcmp", "string.h" }, { "strncmp", "string.h" }, { "strchr", "string.h" },
    { "strrchr", "string.h" }, { "strstr", "string.h" }, { "memcpy", "string.h" }, { "memmove", "string.h" }, { "memset", "string.h" },
    { "memcmp", "string.h" }, { "strdup", "string.h" }, { "strndup", "string.h" }, { "strerror", "string.h" }, { "strtok", "string.h" },
    { "sqrt", "math.h" }, { "pow", "math.h" }, { "sin", "math.h" }, { "cos", "math.h" }, { "tan", "math.h" }, { "atan2", "math.h" }, { "exp", "math.h" },
    { "log", "math.h" }, { "log10", "math.h" }, { "floor", "math.h" }, { "ceil", "math.h" }, { "fabs", "math.h" }, { "fmod", "math.h" }, { "round", "math.h" },
    { "uint8_t", "stdint.h" }, { "uint16_t", "stdint.h" }, { "uint32_t", "stdint.h" }, { "uint64_t", "stdint.h" }, { "int8_t", "stdint.h" },
    { "int16_t", "stdint.h" }, { "int32_t", "stdint.h" }, { "int64_t", "stdint.h" }, { "uintptr_t", "stdint.h" }, { "intptr_t", "stdint.h" },
    { "INT32_MAX", "stdint.h" }, { "UINT32_MAX", "stdint.h" }, { "UINT8_MAX", "stdint.h" }, { "bool", "stdbool.h" }, { "true", "stdbool.h" },
    { "false", "stdbool.h" }, { "isalpha", "ctype.h" }, { "isdigit", "ctype.h" }, { "isspace", "ctype.h" }, { "isupper", "ctype.h" },
    { "islower", "ctype.h" }, { "toupper", "ctype.h" }, { "tolower", "ctype.h" }, { "isalnum", "ctype.h" }, { "isxdigit", "ctype.h" },
    { "isprint", "ctype.h" }, { "time", "time.h" }, { "clock", "time.h" }, { "difftime", "time.h" }, { "localtime", "time.h" }, { "strftime", "time.h" },
    { "time_t", "time.h" }, { "clock_t", "time.h" }, { "CLOCKS_PER_SEC", "time.h" }, { "sleep", "unistd.h" }, { "usleep", "unistd.h" },
    { "read", "unistd.h" }, { "write", "unistd.h" }, { "close", "unistd.h" }, { "getpid", "unistd.h" }, { "assert", "assert.h" },
    { "INT_MAX", "limits.h" }, { "INT_MIN", "limits.h" }, { "CHAR_BIT", "limits.h" }, { "UINT_MAX", "limits.h" }, { "LONG_MAX", "limits.h" },
    { "errno", "errno.h" }, { "va_list", "stdarg.h" }, { "va_start", "stdarg.h" }, { "va_end", "stdarg.h" }, { "va_arg", "stdarg.h" }
};
static const char *fx_header(const char *name) {
    for (size_t i = 0; i < PAP_COUNTOF(HDR); i++)
        if (!strcmp(HDR[i][0], name)) return HDR[i][1];
    return NULL;
}
static int has(const char *s, const char *w) { return s && strstr(s, w) != NULL; }
static int is_id(int c) { return isalnum(c) || c == '_'; }
static int quoted(const char *m, int k, char *out, size_t cap) {
    const char *p = m;
    for (int i = 0; i <= k; i++) {
        p = strchr(p, '\'');
        const char *q = p ? strchr(p + 1, '\'') : NULL;
        if (!q) return 0;
        if (i == k) { snprintf(out, cap, "%.*s", (int)(q - p - 1), p + 1); return out[0] != 0; }
        p = q + 1;
    }
    return 0;
}
static void span(const Fx *f, int line, size_t *a, size_t *b) {
    size_t i = 0;
    int L = 0;
    while (i < f->n && L < line) { if (f->src[i] == '\n') L++; i++; }
    *a = i;
    while (i < f->n && f->src[i] != '\n') i++;
    *b = i;
}
static int line_of(const Fx *f, size_t off) {
    int L = 0;
    for (size_t i = 0; i < off && i < f->n; i++) L += f->src[i] == '\n';
    return L;
}
static FxSug *add(Fx *f, const char *title, const char *why) {
    if (f->k >= f->max) return NULL;
    for (int i = 0; i < f->k; i++) if (!strcmp(f->out[i].title, title)) return NULL;
    FxSug *s = &f->out[f->k++];
    memset(s, 0, sizeof(*s));
    snprintf(s->title, sizeof(s->title), "%s", title);
    snprintf(s->why, sizeof(s->why), "%s", why);
    return s;
}
static void edit(FxSug *s, int line, int col, int eline, int ecol, const char *text) {
    if (!s || s->ne >= 2) return;
    FxEdit *e = &s->e[s->ne++];
    e->line = line;
    e->col = col;
    e->eline = eline;
    e->ecol = ecol;
    snprintf(e->text, sizeof(e->text), "%s", text);
}
static void indent(const Fx *f, size_t a, size_t b, char *out, size_t cap) {
    size_t i = a;
    while (i < b && (f->src[i] == ' ' || f->src[i] == '\t')) i++;
    snprintf(out, cap, "%.*s", (int)(i - a), f->src + a);
}
static int find_word(const Fx *f, size_t a, size_t b, const char *w, size_t from) {
    size_t wl = strlen(w);
    for (size_t i = PAP_MAX(a, from); i + wl <= b; i++)
        if (!memcmp(f->src + i, w, wl) && (i == a || !is_id((unsigned char)f->src[i - 1])) && (i + wl >= b || !is_id((unsigned char)f->src[i + wl])))
            return (int)(i - a);
    return -1;
}
static int is_array(const Fx *f, const char *name, size_t nl) {
    for (size_t i = 0; i + nl < f->n && i < (8u << 20); i++) {
        if (memcmp(f->src + i, name, nl) || (i && is_id((unsigned char)f->src[i - 1]))) continue;
        size_t j = i + nl;
        while (j < f->n && f->src[j] == ' ') j++;
        if (j < f->n && f->src[j] == '[' && i > 0 && (f->src[i - 1] == ' ' || f->src[i - 1] == '\t')) return 1;
    }
    return 0;
}
static int call_args(const Fx *f, size_t open, size_t b, size_t *as, size_t *ae, int max, size_t *close) {
    int depth = 0, na = 0, q = 0;
    size_t st = open + 1;
    for (size_t i = open; i < b; i++) {
        char c = f->src[i];
        if (q) { if (c == '\\') i++; else if (c == q) q = 0; continue; }
        if (c == '"' || c == '\'') { q = c; continue; }
        if (c == '(' || c == '[' || c == '{') { depth++; continue; }
        if ((c == ',' && depth == 1) || ((c == ')' || c == ']' || c == '}') && --depth == 0)) {
            if (na < max) { as[na] = st; ae[na] = i; na++; }
            st = i + 1;
            if (depth == 0) { *close = i; return na; }
        }
    }
    return -1;
}
static void trim(const Fx *f, size_t *a, size_t *b) {
    while (*a < *b && isspace((unsigned char)f->src[*a])) (*a)++;
    while (*b > *a && isspace((unsigned char)f->src[*b - 1])) (*b)--;
}
static void fx_include(Fx *f) {
    char name[96], inc[80];
    if (!(has(f->msg, "undeclared function") || has(f->msg, "undeclared library function") || has(f->msg, "implicit declaration of function") || has(f->msg, "undeclared identifier") ||
          has(f->msg, "unknown type name") || has(f->msg, "implicitly declaring library function")) || !quoted(f->msg, 0, name, sizeof(name)))
        return;
    const char *h = fx_header(name);
    if (!h) return;
    snprintf(inc, sizeof(inc), "#include <%s>", h);
    if (strstr(f->src, inc)) return;
    int L = 0, last = -1;
    for (size_t i = 0; i < f->n && L < 4000; i++) {
        size_t j = i;
        while (j < f->n && (f->src[j] == ' ' || f->src[j] == '\t')) j++;
        if (j + 8 <= f->n && !memcmp(f->src + j, "#include", 8)) last = L;
        while (i < f->n && f->src[i] != '\n') i++;
        L++;
    }
    char t[200], why[200], txt[100];
    snprintf(t, sizeof(t), "Add #include <%s>", h);
    snprintf(why, sizeof(why), "‘%s’ is declared in <%s>; C needs the declaration before the use (C11 6.5.1, 6.5.2.2)", name, h);
    snprintf(txt, sizeof(txt), "%s\n", inc);
    edit(add(f, t, why), last + 1, 0, last + 1, 0, txt);
}
static int lev(const char *a, size_t la, const char *b, size_t lb) {
    int row[64], prev[64], pp[64];
    if (la > 62 || lb > 62) return 99;
    for (size_t j = 0; j <= lb; j++) prev[j] = pp[j] = (int)j;
    for (size_t i = 1; i <= la; i++) {
        row[0] = (int)i;
        for (size_t j = 1; j <= lb; j++) {
            int c = prev[j - 1] + (a[i - 1] != b[j - 1]);
            c = PAP_MIN(c, prev[j] + 1);
            c = PAP_MIN(c, row[j - 1] + 1);
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) c = PAP_MIN(c, pp[j - 2] + 1);
            row[j] = c;
        }
        memcpy(pp, prev, sizeof(int) * (lb + 1));
        memcpy(prev, row, sizeof(int) * (lb + 1));
    }
    return prev[lb];
}
static void fx_similar(Fx *f) {
    char name[64], best[2][64] = { "", "" };
    int bd[2] = { 99, 99 };
    if (!has(f->msg, "undeclared identifier") || !quoted(f->msg, 0, name, sizeof(name)) || fx_header(name)) return;
    size_t nl = strlen(name), lim = PAP_MIN(f->n, (size_t)(4u << 20));
    for (size_t i = 0; i < lim; i++) {
        if (!is_id((unsigned char)f->src[i]) || isdigit((unsigned char)f->src[i]) || (i && is_id((unsigned char)f->src[i - 1]))) continue;
        size_t j = i;
        while (j < lim && is_id((unsigned char)f->src[j])) j++;
        size_t l = j - i;
        if (l < 2 || l > 62 || (l == nl && !memcmp(f->src + i, name, nl)) || (l > nl ? l - nl : nl - l) > 2) { i = j; continue; }
        int d = lev(name, nl, f->src + i, l);
        if (d <= 2 && d * 3 <= (int)nl + 1) {
            int dup = 0;
            for (int k = 0; k < 2; k++) dup |= strlen(best[k]) == l && !memcmp(best[k], f->src + i, l);
            if (!dup && d < bd[1]) {
                int s = d < bd[0] ? 0 : 1;
                if (!s) { bd[1] = bd[0]; memcpy(best[1], best[0], 64); }
                bd[s] = d;
                snprintf(best[s], 64, "%.*s", (int)l, f->src + i);
            }
        }
        i = j;
    }
    int at = find_word(f, f->la, f->lb, name, f->la + (size_t)PAP_MAX(0, f->col));
    if (at < 0) at = find_word(f, f->la, f->lb, name, f->la);
    for (int k = 0; k < 2 && at >= 0; k++) {
        if (!best[k][0]) continue;
        char t[160], why[200];
        snprintf(t, sizeof(t), "Change to ‘%s’", best[k]);
        snprintf(why, sizeof(why), "‘%s’ is not declared here; ‘%s’ is, and differs by %d letter%s", name, best[k], bd[k], bd[k] == 1 ? "" : "s");
        edit(add(f, t, why), f->line, at, f->line, at + (int)nl, best[k]);
    }
}
static void fx_unused(Fx *f) {
    char name[96], ind[64], t[200];
    int var = has(f->msg, "unused variable"), par = has(f->msg, "unused parameter");
    if (!(var || par) || !quoted(f->msg, 0, name, sizeof(name))) return;
    if (var) {
        int calls = memchr(f->src + f->la, '(', f->lb - f->la) != NULL, commas = memchr(f->src + f->la, ',', f->lb - f->la) != NULL;
        snprintf(t, sizeof(t), "Delete the unused variable ‘%s’", name);
        if (!calls && !commas) edit(add(f, t, "NASA Power of 10, rule 10: build with every warning on and leave none; rule 6: declare data only where it is used"), f->line, 0, f->line + 1, 0, "");
        indent(f, f->la, f->lb, ind, sizeof(ind));
        char txt[200];
        snprintf(t, sizeof(t), "Keep ‘%s’ and mark it as unused on purpose", name);
        snprintf(txt, sizeof(txt), "%s(void)%s;\n", ind, name);
        edit(add(f, t, "Adds (void)name; — the warning goes away and the intent is visible to the reader"), f->line + 1, 0, f->line + 1, 0, txt);
        return;
    }
    size_t i = f->la + (size_t)PAP_MAX(0, f->col);
    while (i < f->n && f->src[i] != '{' && f->src[i] != ';') i++;
    if (i >= f->n || f->src[i] != '{') return;
    size_t a, b;
    span(f, line_of(f, i), &a, &b);
    indent(f, a, b, ind, sizeof(ind));
    char txt[200];
    snprintf(txt, sizeof(txt), "\n%s    (void)%s;", ind, name);
    snprintf(t, sizeof(t), "Mark the parameter ‘%s’ as unused on purpose", name);
    int L = line_of(f, i);
    edit(add(f, t, "Adds (void)name; at the top of the body — NASA Power of 10, rule 10: no warnings left"), L, (int)(i - a) + 1, L, (int)(i - a) + 1, txt);
}
static void fx_uninit(Fx *f) {
    char name[96];
    if (!has(f->msg, "uninitialized") || !quoted(f->msg, 0, name, sizeof(name))) return;
    size_t nl = strlen(name);
    for (int L = f->line; L >= 0 && L > f->line - 400; L--) {
        size_t a, b;
        span(f, L, &a, &b);
        for (int at = find_word(f, a, b, name, a); at >= 0; at = find_word(f, a, b, name, a + (size_t)at + 1)) {
            size_t p = a + (size_t)at, q = p + nl, k = p;
            while (k > a && f->src[k - 1] == ' ') k--;
            int ptr = k > a && f->src[k - 1] == '*';
            if (!(k > a && (is_id((unsigned char)f->src[k - 1]) || ptr))) continue;
            while (q < b && f->src[q] == ' ') q++;
            int arr = q < b && f->src[q] == '[';
            if (arr) { while (q < b && f->src[q] != ']') q++; q++; }
            if (q >= b || (f->src[q] != ';' && f->src[q] != ',')) continue;
            char t[200];
            snprintf(t, sizeof(t), "Initialise ‘%s’ where it is declared (line %d)", name, L + 1);
            edit(add(f, t, "CERT EXP33-C · MISRA 9.1: never read a variable before it has a value"), L, (int)(q - a), L, (int)(q - a), arr ? " = { 0 }" : ptr ? " = NULL" : " = 0");
            return;
        }
    }
}
static void fx_syntax(Fx *f) {
    char ind[64], txt[200];
    if (has(f->msg, "expected ';'")) edit(add(f, "Insert the missing ‘;’", "Every C statement and declaration ends with a semicolon"), f->line, f->col, f->line, f->col, ";");
    if (has(f->msg, "does not return a value") || has(f->msg, "control reaches end of non-void function") || has(f->msg, "can end without returning")) {
        indent(f, f->la, f->lb, ind, sizeof(ind));
        snprintf(txt, sizeof(txt), "%s    return 0;\n", ind);
        edit(add(f, "Return a value at the end of the function", "C11 6.9.1 · MISRA 17.4: every path out of a non-void function must return a value"), f->line, 0, f->line, 0, txt);
    }
    if (has(f->msg, "did you mean to use '->'")) {
        for (size_t i = f->la + (size_t)PAP_MAX(0, f->col); i < f->lb; i++)
            if (f->src[i] == '.') { edit(add(f, "Use -> (it is a pointer)", "A pointer to a struct reaches its fields with ->; a struct value uses ."), f->line, (int)(i - f->la), f->line, (int)(i - f->la) + 1, "->"); break; }
    }
    if (has(f->msg, "did you mean to use '.'")) {
        for (size_t i = f->la + (size_t)PAP_MAX(0, f->col); i + 1 < f->lb; i++)
            if (f->src[i] == '-' && f->src[i + 1] == '>') { edit(add(f, "Use . (it is not a pointer)", "A struct value reaches its fields with .; a pointer uses ->"), f->line, (int)(i - f->la), f->line, (int)(i - f->la) + 2, "."); break; }
    }
    if (has(f->msg, "using the result of an assignment as a condition")) {
        for (size_t i = f->la + (size_t)PAP_MAX(0, f->col); i < f->lb; i++) {
            if (f->src[i] != '=' || (i + 1 < f->lb && f->src[i + 1] == '=') || (i > f->la && strchr("=!<>+-*/%&|^", f->src[i - 1]))) continue;
            edit(add(f, "Compare with == instead of assigning", "MISRA 13.4 · CERT EXP45-C: no assignments inside conditions"), f->line, (int)(i - f->la), f->line, (int)(i - f->la) + 1, "==");
            break;
        }
    }
    int vm = find_word(f, f->la, f->lb, "void", f->la);
    if (has(f->msg, "'main' must return 'int'") && vm >= 0) edit(add(f, "Make main return int", "C11 5.1.2.2.1: main returns int"), f->line, vm, f->line, vm + 4, "int");
}
static void fx_types(Fx *f) {
    char to[64], t[200];
    if (has(f->msg, "comparison of integers of different signs")) {
        int p = find_word(f, f->la, f->lb, "int", f->la);
        int fo = find_word(f, f->la, f->lb, "for", f->la);
        if (p >= 0 && fo >= 0 && p > fo) edit(add(f, "Count with size_t", "MISRA 10.4 · CERT INT31-C: compare values of the same signedness"), f->line, p, f->line, p + 3, "size_t");
    }
    if ((has(f->msg, "implicit conversion loses") || has(f->msg, "implicit conversion changes signedness") || has(f->msg, "implicit conversion turns")) &&
        quoted(f->msg, 1, to, sizeof(to)) && f->col >= 0) {
        char cast[80];
        snprintf(cast, sizeof(cast), "(%s)", to);
        snprintf(t, sizeof(t), "Make the conversion visible: %s", cast);
        edit(add(f, t, "MISRA 10.3 · CERT INT31-C: check the value fits, then convert on purpose"), f->line, f->col, f->line, f->col, cast);
    }
}
static void fx_rules(Fx *f) {
    const char *c = f->code ? f->code : "";
    if (has(c, "7.1") || has(c, "DCL18-C")) {
        size_t i = f->la + (size_t)PAP_MAX(0, f->col), j = i;
        while (j < f->lb && f->src[j] >= '0' && f->src[j] <= '7') j++;
        if (j > i + 1 && f->src[i] == '0' && j - i < 12) {
            char num[16], dec[24], t[120];
            snprintf(num, sizeof(num), "%.*s", (int)(j - i), f->src + i);
            snprintf(dec, sizeof(dec), "%lld", strtoll(num, NULL, 8));
            snprintf(t, sizeof(t), "Write it in decimal: %s", dec);
            edit(add(f, t, "MISRA 7.1 · CERT DCL18-C: 010 is 8, not 10 — octal constants are easy to misread"), f->line, (int)(i - f->la), f->line, (int)(j - f->la), dec);
        }
    }
    if (has(c, "7.3") || has(c, "DCL16-C"))
        for (size_t i = f->la + (size_t)PAP_MAX(0, f->col); i < f->lb && is_id((unsigned char)f->src[i]); i++)
            if (f->src[i] == 'l') { edit(add(f, "Use an upper-case L", "MISRA 7.3 · CERT DCL16-C: a lower-case l looks like the digit 1"), f->line, (int)(i - f->la), f->line, (int)(i - f->la) + 1, "L"); break; }
    if (has(c, "16.4")) {
        int sw = find_word(f, f->la, f->lb, "switch", f->la);
        size_t i = f->la + (size_t)PAP_MAX(0, sw), lim = PAP_MIN(f->n, i + 200000);
        while (i < lim && f->src[i] != '{') i++;
        int depth = 0;
        for (; i < lim; i++) {
            if (f->src[i] == '{') depth++;
            else if (f->src[i] == '}' && --depth == 0) break;
        }
        if (sw >= 0 && i < lim) {
            char ind[64], txt[200];
            indent(f, f->la, f->lb, ind, sizeof(ind));
            snprintf(txt, sizeof(txt), "%s    default:\n%s        break;\n", ind, ind);
            edit(add(f, "Add a default: case", "MISRA 16.4 · CERT MSC01-C: every switch handles the values nobody expected"), line_of(f, i), 0, line_of(f, i), 0, txt);
        }
    }
    static const char *const adv[][3] = {
        { "15.1", "Replace goto with a loop, break or a small function", "NASA Power of 10, rule 1 · MISRA 15.1: keep control flow simple and visible" },
        { "17.2", "Rewrite the recursion as a loop with a fixed bound", "NASA Power of 10, rules 1 and 2 · MISRA 17.2: stack use and run time must be provable" },
        { "21.3", "Allocate once at start-up or use a static pool", "NASA Power of 10, rule 3 · MISRA 21.3: no malloc or free after initialisation" },
        { "18.8", "Give the array a fixed maximum size", "NASA Power of 10, rule 3 · MISRA 18.8 · CERT ARR32-C: no variable-length arrays" },
        { "15.5", "Keep one exit: store the result and return it at the end", "MISRA 15.5: a single point of exit is easier to check" },
        { "19.2", "Use separate variables, or memcpy to reinterpret bytes", "MISRA 19.2: unions hide which type the bytes really hold" },
        { "14.1", "Count with an integer and compute the float from it", "MISRA 14.1 · CERT FLP30-C: a float counter can skip or repeat iterations" },
        { "21.6", "Report through your own logging layer, not stdio", "MISRA 21.6: the standard I/O functions have unspecified and undefined behaviour" },
        { "15.6", "Put the body in { }", "MISRA 15.6: a later added line silently ends up outside the if or loop" },
        { "15.7", "End the else-if chain with a final else", "MISRA 15.7: say what happens when no condition is true" },
        { "17.7", "Check the value the function returns", "NASA Power of 10, rule 7 · MISRA 17.7: a call that can fail must be checked" }
    };
    for (size_t k = 0; k < PAP_COUNTOF(adv); k++) if (has(c, adv[k][0])) add(f, adv[k][1], adv[k][2]);
    static const char *const san[][3] = {
        { "heap-buffer-overflow", "Check the index against the block size before the access", "CERT ARR30-C: an index or length went past the end of a malloc block" },
        { "stack-buffer-overflow", "Check the index against the array size before the access", "CERT ARR30-C: an index went past the end of a local array" },
        { "use-after-free", "Set the pointer to NULL right after free and check it before use", "CERT MEM30-C: the memory was used after it was freed" },
        { "double-free", "Free each block once; set the pointer to NULL after free", "CERT MEM30-C: the same block was freed twice" },
        { "memory leak", "Free the block on every path, or allocate once at start-up", "NASA Power of 10, rule 3 · CERT MEM31-C: allocated memory is never freed" },
        { "signed integer overflow", "Check the range before the arithmetic", "CERT INT32-C: signed overflow is undefined behaviour" },
        { "division by zero", "Check the divisor before dividing", "CERT INT33-C: division by zero is undefined behaviour" },
        { "null pointer", "Check the pointer for NULL before using it", "NASA Power of 10, rule 7 · CERT EXP34-C" }
    };
    for (size_t k = 0; k < PAP_COUNTOF(san); k++) if (has(f->msg, san[k][0])) add(f, san[k][1], san[k][2]);
}
static void fx_alloc(Fx *f) {
    static const char *const fn[] = { "malloc", "calloc", "realloc", "strdup", "fopen", "aligned_alloc" };
    char ind[64], txt[480], call[300];
    indent(f, f->la, f->lb, ind, sizeof(ind));
    for (size_t k = 0; k < PAP_COUNTOF(fn); k++) {
        int at = find_word(f, f->la, f->lb, fn[k], f->la);
        if (at < 0) continue;
        size_t p = f->la + (size_t)at + strlen(fn[k]), e = f->lb;
        while (p < f->lb && f->src[p] == ' ') p++;
        if (p >= f->lb || f->src[p] != '(') continue;
        while (e > f->la && (f->src[e - 1] == ' ' || f->src[e - 1] == '\t')) e--;
        int fo = k == 4;
        size_t s = f->la + strlen(ind);
        if (s == f->la + (size_t)at && e > s && f->src[e - 1] == ';') {
            snprintf(call, sizeof(call), "%.*s", (int)(e - 1 - s), f->src + s);
            snprintf(txt, sizeof(txt), "%s%s = %s;\n%sif (%s == NULL) {\n%s    return 1;\n%s}", ind, fo ? "FILE *fp" : "void *ptr", call, ind, fo ? "fp" : "ptr", ind, ind);
            edit(add(f, fo ? "Keep the FILE * and check it for NULL" : "Keep the pointer and check it for NULL", "NASA Power of 10, rule 7 · CERT MEM32-C, ERR33-C: the call can fail — check every value it returns"),
                 f->line, 0, f->line, (int)(f->lb - f->la), txt);
            return;
        }
        size_t q = f->la + (size_t)at;
        while (q > f->la && f->src[q - 1] == ' ') q--;
        if (q <= f->la || f->src[q - 1] != '=' || (q - 1 > f->la && strchr("=!<>", f->src[q - 2]))) continue;
        q--;
        while (q > f->la && f->src[q - 1] == ' ') q--;
        size_t ve = q;
        while (q > f->la && is_id((unsigned char)f->src[q - 1])) q--;
        if (ve == q) continue;
        char var[64];
        snprintf(var, sizeof(var), "%.*s", (int)(ve - q), f->src + q);
        size_t a, b;
        int L = f->line + 1, checked = 0;
        for (int g = 0; g < 4 && L < f->line + 6; g++, L++) {
            span(f, L, &a, &b);
            if (a >= f->n) break;
            if (find_word(f, a, b, var, a) >= 0 && (find_word(f, a, b, "if", a) >= 0 || find_word(f, a, b, "assert", a) >= 0)) checked = 1;
        }
        if (checked) return;
        char t[160];
        snprintf(t, sizeof(t), "Check ‘%s’ for NULL right after the call", var);
        snprintf(txt, sizeof(txt), "%sif (%s == NULL) {\n%s    return 1;\n%s}\n", ind, var, ind, ind);
        edit(add(f, t, "NASA Power of 10, rule 7 · CERT MEM32-C, ERR33-C: the call can fail — check every value it returns"), f->line + 1, 0, f->line + 1, 0, txt);
        return;
    }
}
static void fx_scanf(Fx *f) {
    static const char *const fn[] = { "scanf", "fscanf", "sscanf" };
    char ind[64];
    indent(f, f->la, f->lb, ind, sizeof(ind));
    for (size_t k = 0; k < PAP_COUNTOF(fn); k++) {
        int at = find_word(f, f->la, f->lb, fn[k], f->la);
        size_t s = f->la + strlen(ind), e = f->lb;
        while (e > f->la && (f->src[e - 1] == ' ' || f->src[e - 1] == '\t')) e--;
        if (at < 0 || s != f->la + (size_t)at || e <= s || f->src[e - 1] != ';') continue;
        int conv = 0;
        const char *fmt = memchr(f->src + s, '"', e - s);
        for (const char *p = fmt ? fmt + 1 : f->src + e; p < f->src + e && *p != '"'; p++)
            if (*p == '%') { if (p[1] == '%') p++; else if (p[1] != '*') conv++; }
        if (!conv) return;
        char txt[480], t[120];
        snprintf(txt, sizeof(txt), "%sif (%.*s != %d) {\n%s    return 1;\n%s}", ind, (int)(e - 1 - s), f->src + s, conv, ind, ind);
        snprintf(t, sizeof(t), "Check that %s read all %d value%s", fn[k], conv, conv == 1 ? "" : "s");
        edit(add(f, t, "NASA Power of 10, rule 7 · CERT ERR33-C: scanf returns how many values it really read"), f->line, 0, f->line, (int)(f->lb - f->la), txt);
        return;
    }
}
static void fx_unsafe(Fx *f) {
    static const char *const fn[] = { "gets", "strcpy", "strcat", "sprintf", "atoi", "atol", "atof", "rand" };
    for (size_t k = 0; k < PAP_COUNTOF(fn); k++) {
        int at = find_word(f, f->la, f->lb, fn[k], f->la);
        if (at < 0) continue;
        size_t p = f->la + (size_t)at + strlen(fn[k]), as[4], ae[4], close = 0;
        while (p < f->lb && f->src[p] == ' ') p++;
        if (p >= f->lb || f->src[p] != '(') continue;
        int na = call_args(f, p, f->lb, as, ae, 4, &close);
        if (na < 0) continue;
        for (int i = 0; i < na; i++) trim(f, &as[i], &ae[i]);
        if (na == 1 && as[0] == ae[0]) na = 0;
        char a0[128] = "", a1[200] = "", txt[480], t[160];
        if (na > 0) snprintf(a0, sizeof(a0), "%.*s", (int)PAP_MIN(ae[0] - as[0], (size_t)127), f->src + as[0]);
        if (na > 1) snprintf(a1, sizeof(a1), "%.*s", (int)PAP_MIN(ae[na - 1] - as[1], (size_t)199), f->src + as[1]);
        int arr = na > 0 && a0[0] && is_array(f, a0, strlen(a0)), c0 = at, c1 = (int)(close - f->la) + 1;
        const char *why = NULL;
        txt[0] = 0;
        if (k == 0 && na == 1 && arr) { snprintf(txt, sizeof(txt), "fgets(%s, sizeof(%s), stdin)", a0, a0); why = "CERT MSC24-C, STR31-C: gets cannot stop at the end of the buffer (removed in C11)"; }
        else if (k == 1 && na == 2 && arr) { snprintf(txt, sizeof(txt), "snprintf(%s, sizeof(%s), \"%%s\", %s)", a0, a0, a1); why = "CERT STR31-C: strcpy cannot stop at the end of the buffer"; }
        else if (k == 2 && na == 2 && arr) { snprintf(txt, sizeof(txt), "strncat(%s, %s, sizeof(%s) - strlen(%s) - 1)", a0, a1, a0, a0); why = "CERT STR31-C: strcat cannot stop at the end of the buffer"; }
        else if (k == 3 && na >= 2 && arr) { snprintf(txt, sizeof(txt), "snprintf(%s, sizeof(%s), %s)", a0, a0, a1); why = "CERT STR31-C: sprintf cannot stop at the end of the buffer"; }
        else if (k >= 4 && k <= 6 && na == 1) {
            snprintf(txt, sizeof(txt), k == 6 ? "strtod(%s, NULL)" : k == 5 ? "strtol(%s, NULL, 10)" : "(int)strtol(%s, NULL, 10)", a0);
            why = "MISRA 21.7 · CERT ERR34-C: atoi cannot report a bad number; strtol can (check errno and the end pointer)";
        } else if (k == 7 && na == 0) {
            size_t m = close + 1;
            while (m < f->lb && f->src[m] == ' ') m++;
            if (m < f->lb && f->src[m] == '%') {
                size_t s = m + 1, e2;
                while (s < f->lb && f->src[s] == ' ') s++;
                e2 = s;
                while (e2 < f->lb && is_id((unsigned char)f->src[e2])) e2++;
                if (e2 > s) { snprintf(txt, sizeof(txt), "(int)arc4random_uniform(%.*s)", (int)(e2 - s), f->src + s); c1 = (int)(e2 - f->la); }
            }
            if (txt[0]) why = "CERT MSC30-C: rand() is predictable and rand() % n is biased";
        }
        if (!why) continue;
        snprintf(t, sizeof(t), "Use %.60s", txt);
        edit(add(f, t, why), f->line, c0, f->line, c1, txt);
    }
}
int fx_suggest(const char *msg, const char *code, const char *src, size_t n, int line, int col, FxSug *out, int max) {
    Fx f = { msg ? msg : "", code ? code : "", src, n, 0, 0, line, col, out, max, 0 };
    span(&f, line, &f.la, &f.lb);
    if (f.la >= n && line > 0) return 0;
    if (!msg || !msg[0]) {
        fx_alloc(&f);
        fx_scanf(&f);
        fx_unsafe(&f);
        return f.k;
    }
    fx_include(&f);
    fx_similar(&f);
    fx_unused(&f);
    fx_uninit(&f);
    fx_syntax(&f);
    fx_types(&f);
    fx_rules(&f);
    return f.k;
}
