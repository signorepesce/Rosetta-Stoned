#include "rules.h"
#include <ctype.h>
typedef struct { const char *key, *sub, *misra, *cert; int mcat, ccat; const char *what, *nasa; } RMap;
static const RMap WM[] = {
    { "shadow", NULL, "5.3", "DCL01-C", 2, 3, "a name in an inner scope hides one in an outer scope" },
    { "unused-parameter", NULL, "2.7", NULL, 3, 0, "a function parameter is never used" },
    { "unused-variable", NULL, "2.2", "MSC12-C", 2, 3, "a variable is never used (dead code)" },
    { "unused-but-set-variable", NULL, "2.2", "MSC12-C", 2, 3, "a variable is written but never read (dead code)" },
    { "unused-value", NULL, "2.2", "MSC12-C", 2, 3, "an expression's value is thrown away (dead code)" },
    { "unused-function", NULL, "2.1", "MSC12-C", 2, 3, "a static function is never called" },
    { "unused-label", NULL, "2.6", NULL, 3, 0, "a label is never used" },
    { "unused-macros", NULL, "2.5", NULL, 3, 0, "a macro is never used" },
    { "unreachable-code", NULL, "2.1", "MSC12-C", 2, 3, "this code can never run" },
    { "implicit-fallthrough", NULL, "16.3", "MSC17-C", 2, 3, "a switch case falls through into the next one without break" },
    { "switch-default", NULL, "16.4", NULL, 2, 0, "the switch has no default label" },
    { "vla", NULL, "18.8", "ARR32-C", 2, 2, "a variable-length array — its size is only known at run time and can overflow the stack" },
    { "sign-compare", NULL, "10.4", "INT02-C", 2, 3, "a signed and an unsigned value are compared — the signed one is converted" },
    { "float-equal", NULL, NULL, "FLP02-C", 0, 3, "floating-point values compared with == or != — rounding makes this unreliable" },
    { "cast-qual", NULL, "11.8", "EXP05-C", 2, 3, "a cast removes const or volatile" },
    { "cast-align", NULL, "11.3", "EXP36-C", 2, 2, "a cast to a pointer type with stricter alignment" },
    { "cast-function-type", NULL, "11.1", "EXP37-C", 2, 2, "a cast between incompatible function pointer types" },
    { "pointer-arith", NULL, "1.2", NULL, 3, 0, "arithmetic on void * or a function pointer is a compiler extension" },
    { "undef", NULL, "20.9", NULL, 2, 0, "an identifier in #if is not defined as a macro (it counts as 0)" },
    { "strict-prototypes", NULL, "8.2", "DCL20-C", 2, 3, "a function declared without a prototype — write (void) for no parameters" },
    { "missing-prototypes", NULL, "8.4", NULL, 2, 0, "a function with external linkage is defined with no earlier declaration — make it static or declare it in a header" },
    { "missing-variable-declarations", NULL, "8.4", NULL, 2, 0, "a global variable is defined with no earlier declaration — make it static or declare it in a header" },
    { "parentheses", "assignment", "13.4", "EXP45-C", 3, 2, "the result of an assignment is used as a condition" },
    { "parentheses", NULL, "12.1", "EXP00-C", 3, 3, "the precedence of operators should be made explicit with parentheses" },
    { "logical-op-parentheses", NULL, "12.1", "EXP00-C", 3, 3, "&& inside || without parentheses" },
    { "bitwise-op-parentheses", NULL, "12.1", "EXP00-C", 3, 3, "& inside | without parentheses" },
    { "shift-op-parentheses", NULL, "12.1", "EXP00-C", 3, 3, "an arithmetic operator inside a shift without parentheses" },
    { "implicit-function-declaration", NULL, "17.3", "DCL31-C", 1, 2, "a function is called before it is declared" },
    { "implicit-int", NULL, "8.1", "DCL31-C", 2, 2, "a type is missing and defaults to int" },
    { "return-type", NULL, "17.4", "MSC37-C", 1, 2, "a non-void function can end without returning a value" },
    { "uninitialized", NULL, "9.1", "EXP33-C", 1, 2, "a variable is read before it is given a value" },
    { "sometimes-uninitialized", NULL, "9.1", "EXP33-C", 1, 2, "a variable can be read before it is given a value" },
    { "conditional-uninitialized", NULL, "9.1", "EXP33-C", 1, 2, "a variable may be read before it is given a value" },
    { "format-security", NULL, NULL, "FIO30-C", 0, 2, "the format string is not a literal — a % in the data can read or write memory" },
    { "format-nonliteral", NULL, NULL, "FIO30-C", 0, 2, "the format string is not a literal — a % in the data can read or write memory" },
    { "format", NULL, NULL, "FIO47-C", 0, 2, "the format string does not match the arguments" },
    { "array-bounds", NULL, "18.1", "ARR30-C", 2, 2, "an array index is outside the array" },
    { "shift-count-overflow", NULL, "12.2", "INT34-C", 2, 2, "a shift by more bits than the type has" },
    { "shift-count-negative", NULL, "12.2", "INT34-C", 2, 2, "a shift by a negative number of bits" },
    { "shift-negative-value", NULL, "12.2", "INT34-C", 2, 2, "a negative value is shifted left" },
    { "division-by-zero", NULL, NULL, "INT33-C", 0, 2, "division by zero" },
    { "null-dereference", NULL, NULL, "EXP34-C", 0, 2, "a null pointer is dereferenced" },
    { "comma", NULL, "12.3", NULL, 3, 0, "the comma operator is used" },
    { "tautological", NULL, "14.3", NULL, 2, 0, "the condition is always true or always false" },
    { "self-assign", NULL, "2.2", NULL, 2, 0, "a variable is assigned to itself" },
    { "empty-body", NULL, "15.6", "EXP15-C", 2, 3, "an if, for or while has an empty body — a stray semicolon" },
    { "dangling-else", NULL, "15.6", "EXP19-C", 2, 3, "this else belongs to the inner if — add braces" },
    { "misleading-indentation", NULL, "15.6", "EXP19-C", 2, 3, "the indentation suggests a statement belongs to the if, but it does not — add braces" },
    { "incompatible-pointer-types", NULL, "11.3", "EXP39-C", 2, 2, "a pointer is converted to an incompatible pointer type" },
    { "int-conversion", NULL, "11.6", "INT36-C", 2, 2, "a pointer and an integer are converted into each other" },
    { "unused-result", NULL, "17.7", "EXP12-C", 2, 3, "the return value of a function is ignored", "7" },
    { "conversion", NULL, "10.3", "INT31-C", 2, 2, "a value is converted to a narrower or different essential type and can change" },
    { "sign-conversion", NULL, "10.3", "INT31-C", 2, 2, "a signed value is converted to unsigned (or back) and can change" },
    { "implicit-int-conversion", NULL, "10.3", "INT31-C", 2, 2, "an integer is converted to a narrower type and can lose its high bits" },
    { "implicit-float-conversion", NULL, "10.3", "FLP34-C", 2, 2, "a floating-point value is converted to a narrower type and loses precision" },
    { "float-conversion", NULL, "10.3", "FLP34-C", 2, 2, "a floating-point value is converted to an integer and loses its fraction" },
    { "implicit-int-float-conversion", NULL, "10.3", "FLP36-C", 2, 2, "an integer is converted to floating point and can lose precision" },
    { "implicit-const-int-float-conversion", NULL, "10.3", "FLP36-C", 2, 2, "an integer constant cannot be represented exactly in floating point" },
    { "enum-conversion", NULL, "10.3", NULL, 2, 0, "a value of one enum type is converted to another" },
    { "shorten-64-to-32", NULL, "10.3", "INT31-C", 2, 2, "a 64-bit value is narrowed to 32 bits" },
    { "pedantic", NULL, "1.2", NULL, 3, 0, "a compiler extension, not standard C" },
    { "extension", NULL, "1.2", NULL, 3, 0, "a compiler extension, not standard C" },
};
static const RMap AM[] = {
    { "unix.Malloc", "released", NULL, "MEM30-C", 0, 2, "memory is used after it was freed" },
    { "unix.Malloc", "twice", NULL, "MEM30-C", 0, 2, "memory is freed twice" },
    { "unix.Malloc", "leak", "Dir 4.13", "MEM31-C", 0, 2, "allocated memory is never freed" },
    { "unix.Malloc", "not allocated", NULL, "MEM34-C", 0, 2, "free() is called on memory that malloc did not return" },
    { "unix.Malloc", NULL, NULL, "MEM30-C", 0, 2, "a problem with dynamic memory" },
    { "unix.MismatchedDeallocator", NULL, NULL, "MEM34-C", 0, 2, "memory is freed with the wrong function" },
    { "core.NullDereference", NULL, NULL, "EXP34-C", 0, 2, "a null pointer is dereferenced" },
    { "core.DivideZero", NULL, NULL, "INT33-C", 0, 2, "division by zero" },
    { "core.uninitialized", NULL, "9.1", "EXP33-C", 1, 2, "a value is used before it is initialised" },
    { "core.UndefinedBinaryOperatorResult", NULL, "9.1", "EXP33-C", 1, 2, "an operand is uninitialised" },
    { "core.CallAndMessage", NULL, "9.1", "EXP33-C", 1, 2, "a function is called with an uninitialised or null argument" },
    { "core.StackAddressEscape", NULL, "18.6", "DCL30-C", 1, 2, "the address of a local variable outlives it" },
    { "core.BitwiseShift", NULL, "12.2", "INT34-C", 2, 2, "a shift by too many bits or a negative amount" },
    { "security.FloatLoopCounter", NULL, "14.1", "FLP30-C", 2, 2, "a floating-point loop counter — rounding makes the number of iterations unpredictable" },
    { "security.cert.env.InvalidPtr", NULL, NULL, "ENV34-C", 0, 2, "a pointer returned by getenv/localeconv… is used after a later call made it invalid" },
    { "unix.Stream", NULL, "22.1", "FIO42-C", 1, 2, "a FILE stream is leaked or used after fclose" },
    { "unix.Errno", NULL, "22.10", "ERR30-C", 2, 2, "errno is read when the function did not set it" },
    { "deadcode.DeadStores", NULL, "2.2", "MSC12-C", 2, 3, "a value is stored but never read" },
};
const char *rules_cflags(void) {
    return "-Wshadow -Wunused-parameter -Wunused-variable -Wunused-but-set-variable -Wunused-value -Wunused-function -Wunused-label -Wunused-macros "
           "-Wunreachable-code -Wimplicit-fallthrough -Wswitch-default -Wvla -Wconversion -Wsign-conversion -Wshorten-64-to-32 -Wsign-compare "
           "-Wfloat-equal -Wcast-qual -Wcast-align -Wcast-function-type -Wpointer-arith -Wundef -Wstrict-prototypes -Wmissing-prototypes "
           "-Wmissing-variable-declarations -Wparentheses -Wreturn-type -Wuninitialized -Wsometimes-uninitialized -Wconditional-uninitialized "
           "-Wformat=2 -Wformat-security -Wformat-nonliteral -Warray-bounds -Wshift-count-overflow -Wshift-count-negative -Wshift-negative-value "
           "-Wdivision-by-zero -Wnull-dereference -Wcomma -Wtautological-compare -Wself-assign -Wempty-body -Wdangling-else "
           "-Wmisleading-indentation -Wincompatible-pointer-types -Wint-conversion -Wimplicit-int -Wimplicit-function-declaration -Wunused-result -Wpedantic";
}
const char *rules_checkers(void) { return "security.FloatLoopCounter,security.cert.env.InvalidPtr,unix.Stream,unix.Errno,unix.Malloc,unix.MismatchedDeallocator"; }
static int fill(const RMap *m, int set, RuleHit *h) {
    int um = (set & RU_MISRA) && m->misra, uc = (set & RU_CERT) && m->cert, un = (set & RU_NASA) && m->nasa;
    if (!um && !uc && !un) return 0;
    h->code[0] = 0;
    if (um) snprintf(h->code, sizeof(h->code), "MISRA %s", m->misra);
    if (uc) snprintf(h->code + strlen(h->code), sizeof(h->code) - strlen(h->code), "%sCERT %s", um ? " · " : "", m->cert);
    if (un) snprintf(h->code + strlen(h->code), sizeof(h->code) - strlen(h->code), "%sNASA %s", um || uc ? " · " : "", m->nasa);
    int s1 = um ? m->mcat : 3, s2 = uc ? m->ccat : 3, s3 = un ? 2 : 3;
    h->sev = PAP_MIN(PAP_MIN(s1, s2), s3);
    h->set = um ? RU_MISRA : uc ? RU_CERT : RU_NASA;
    return 1;
}
int rules_map(const char *opt, const char *msg, int set, RuleHit *h) {
    int w = !strncmp(opt, "-W", 2);
    const char *o = w ? opt + 2 : opt;
    const RMap *t = w ? WM : AM;
    size_t nt = w ? PAP_COUNTOF(WM) : PAP_COUNTOF(AM);
    int best = -1, bestlen = 0, exact = -1;
    for (size_t i = 0; i < nt; i++) {
        if (t[i].sub && (!msg || !strcasestr(msg, t[i].sub))) continue;
        int kl = (int)strlen(t[i].key);
        if (w && !strcmp(o, t[i].key)) { exact = (int)i; break; }
        int hit = w ? strstr(o, t[i].key) != NULL : !strncmp(o, t[i].key, (size_t)kl);
        if (hit && kl > bestlen) { best = (int)i; bestlen = kl; }
    }
    int k = exact >= 0 ? exact : best;
    if (k < 0 || !fill(&t[k], set, h)) return 0;
    snprintf(h->msg, sizeof(h->msg), "%s", t[k].what);
    return 1;
}
typedef struct { int kind, line, col; const char *s; int n; } Tok;
enum { RT_ID = 1, RT_NUM, RT_PUNCT, RT_PP };
static int lex(const char *s, size_t n, Tok *t, int max) {
    int nt = 0, line = 1, bol = 1;
    const char *ls = s;
    for (size_t i = 0; i < n && nt < max;) {
        char c = s[i];
        if (c == '\n') { line++; ls = s + i + 1; bol = 1; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') i++; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) { if (s[i] == '\n') { line++; ls = s + i + 1; } i++; }
            i += 2;
            continue;
        }
        int col = (int)(s + i - ls);
        if (c == '#' && bol) {
            size_t e = i;
            while (e < n && s[e] != '\n') { if (s[e] == '\\' && e + 1 < n && s[e + 1] == '\n') { e++; line++; } e++; }
            t[nt++] = (Tok){ RT_PP, line, col, s + i, (int)(e - i) };
            i = e;
            continue;
        }
        bol = 0;
        if (c == '"' || c == '\'') {
            size_t e = i + 1;
            while (e < n && s[e] != c && s[e] != '\n') e += s[e] == '\\' ? 2 : 1;
            i = e + 1;
            continue;
        }
        if (isalpha((unsigned char)c) || c == '_') {
            size_t e = i;
            while (e < n && (isalnum((unsigned char)s[e]) || s[e] == '_')) e++;
            t[nt++] = (Tok){ RT_ID, line, col, s + i, (int)(e - i) };
            i = e;
            continue;
        }
        if (isdigit((unsigned char)c) || (c == '.' && i + 1 < n && isdigit((unsigned char)s[i + 1]))) {
            size_t e = i;
            while (e < n && (isalnum((unsigned char)s[e]) || s[e] == '.' || s[e] == '_' || ((s[e] == '+' || s[e] == '-') && strchr("eEpP", s[e - 1])))) e++;
            t[nt++] = (Tok){ RT_NUM, line, col, s + i, (int)(e - i) };
            i = e;
            continue;
        }
        t[nt++] = (Tok){ RT_PUNCT, line, col, s + i, 1 };
        i++;
    }
    return nt;
}
static int is(const Tok *t, const char *w) { return (int)strlen(w) == t->n && !memcmp(t->s, w, (size_t)t->n); }
static int addn(RuleHit *h, int n, int max, const Tok *at, int set, const char *misra, int mcat, const char *cert, int ccat, const char *nasa, const char *msg) {
    if (n >= max) return n;
    RMap m = { "", NULL, misra, cert, mcat, ccat, msg, nasa };
    if (!fill(&m, set, &h[n])) return n;
    h[n].line = at->line;
    h[n].col = at->col;
    snprintf(h[n].msg, sizeof(h[n].msg), "%s", msg);
    return n + 1;
}
static int add(RuleHit *h, int n, int max, const Tok *at, int set, const char *misra, int mcat, const char *cert, int ccat, const char *msg) { return addn(h, n, max, at, set, misra, mcat, cert, ccat, NULL, msg); }
static int match(const Tok *t, int nt, int i) {
    char o = t[i].s[0], c = o == '(' ? ')' : o == '{' ? '}' : ']';
    int d = 0;
    for (int k = i; k < nt; k++) {
        if (t[k].kind != RT_PUNCT) continue;
        if (t[k].s[0] == o) d++;
        else if (t[k].s[0] == c && --d == 0) return k;
    }
    return nt - 1;
}
static int must_use(const Tok *k) {
    static const char *const MU[] = { "malloc", "calloc", "realloc", "aligned_alloc", "strdup", "strndup", "fopen", "freopen", "tmpfile", "fgets", "fread", "fwrite",
                                      "scanf", "fscanf", "sscanf", "strtol", "strtoul", "strtoll", "strtoull", "strtod", "strtof", "getline", "read", "write" };
    for (size_t i = 0; i < PAP_COUNTOF(MU); i++) if (is(k, MU[i])) return 1;
    return 0;
}
int rules_scan(const char *src, size_t n, int set, RuleHit *h, int max) {
    int cap = (int)PAP_MIN(n / 2 + 16, (size_t)400000);
    Tok *t = xmalloc(sizeof(Tok) * (size_t)cap);
    int nt = lex(src, n, t, cap), nh = 0, depth = 0, fbody = -1, freturns = 0, fasserts = 0;
    const Tok *fname = NULL;
    static const char *const hdr[][4] = { { "stdio.h", "21.6", "2", "the standard I/O functions (printf, scanf, fopen…)" }, { "setjmp.h", "21.4", "2", "setjmp and longjmp" },
                                          { "signal.h", "21.5", "2", "signal handling" }, { "stdarg.h", "17.1", "2", "variable argument lists" },
                                          { "time.h", "21.10", "2", "the time and date functions" }, { "tgmath.h", "21.11", "2", "type-generic math" } };
    for (int i = 0; i < nt; i++) {
        const Tok *k = &t[i];
        if (k->kind == RT_PP) {
            char line[256];
            snprintf(line, sizeof(line), "%.*s", PAP_MIN(k->n, 255), k->s);
            const char *p = line + 1;
            while (*p == ' ' || *p == '\t') p++;
            if (!strncmp(p, "undef", 5)) nh = add(h, nh, max, k, set, "20.5", 3, NULL, 0, "#undef makes it hard to know what a macro means at each point");
            if (!strncmp(p, "define", 6)) {
                const char *q = p + 6;
                while (*q == ' ' || *q == '\t') q++;
                while (isalnum((unsigned char)*q) || *q == '_') q++;
                if (*q == '(') nh = addn(h, nh, max, k, set, NULL, 0, NULL, 0, "8", "a function-like macro — a static inline function is type-checked and can be stepped through");
                if (strstr(q, "##")) nh = addn(h, nh, max, k, set, NULL, 0, NULL, 0, "8", "## token pasting builds names nobody can search for");
            }
            if (!strncmp(p, "include", 7))
                for (size_t q = 0; q < PAP_COUNTOF(hdr); q++) {
                    if (!strstr(p, hdr[q][0])) continue;
                    char m[200];
                    snprintf(m, sizeof(m), "<%s> — %s should not be used in critical code", hdr[q][0], hdr[q][3]);
                    nh = addn(h, nh, max, k, set, hdr[q][1], 2, NULL, 0, !strcmp(hdr[q][0], "setjmp.h") ? "1" : NULL, m);
                }
            continue;
        }
        if (k->kind == RT_PUNCT && k->s[0] == '{') {
            if (depth == 0 && i >= 1 && t[i - 1].kind == RT_PUNCT && t[i - 1].s[0] == ')') {
                int d = 0, j = i - 1;
                for (; j >= 0; j--) {
                    if (t[j].kind != RT_PUNCT) continue;
                    if (t[j].s[0] == ')') d++;
                    else if (t[j].s[0] == '(' && --d == 0) break;
                }
                if (j > 0 && t[j - 1].kind == RT_ID) { fname = &t[j - 1]; fbody = i; freturns = 0; fasserts = 0; }
            }
            depth++;
            continue;
        }
        if (k->kind == RT_PUNCT && k->s[0] == '}') {
            if (--depth <= 0) {
                if (fname && fbody >= 0) {
                    int len = k->line - fname->line + 1, body = k->line - t[fbody].line - 1;
                    char m[200];
                    if (len > 60) {
                        snprintf(m, sizeof(m), "%.*s is %d lines long — keep a function within 60 lines, one printed page", fname->n, fname->s, len);
                        nh = addn(h, nh, max, fname, set, NULL, 0, NULL, 0, "4", m);
                    }
                    if (body >= 5 && fasserts < 2) {
                        snprintf(m, sizeof(m), "%.*s has %d assertion%s — check at least two things that must be true (arguments, results, limits)", fname->n, fname->s, fasserts, fasserts == 1 ? "" : "s");
                        nh = addn(h, nh, max, fname, set, NULL, 0, NULL, 0, "5", m);
                    }
                }
                depth = 0;
                fname = NULL;
                fbody = -1;
            }
            continue;
        }
        if (k->kind == RT_PUNCT && k->s[0] == '*' && i >= 1 && i + 2 < nt) {
            if (t[i + 1].kind == RT_PUNCT && t[i + 1].s[0] == '*' && t[i - 1].kind == RT_ID && t[i + 2].kind == RT_ID && !is(&t[i + 2], "argv"))
                nh = addn(h, nh, max, k, set, NULL, 0, NULL, 0, "9", "a pointer to a pointer — use at most one level of indirection");
            if (t[i - 1].kind == RT_PUNCT && t[i - 1].s[0] == '(' && t[i + 1].kind == RT_ID && t[i + 2].kind == RT_PUNCT && t[i + 2].s[0] == ')' && i + 3 < nt && t[i + 3].kind == RT_PUNCT && t[i + 3].s[0] == '(')
                nh = addn(h, nh, max, k, set, NULL, 0, NULL, 0, "9", "a function pointer — the tools cannot tell which function runs, so stack and timing cannot be checked");
        }
        if (k->kind == RT_NUM) {
            if (k->s[0] == '0' && k->n > 1 && isdigit((unsigned char)k->s[1]) && !memchr(k->s, '.', (size_t)k->n) && !memchr(k->s, 'e', (size_t)k->n))
                nh = add(h, nh, max, k, set, "7.1", 2, "DCL18-C", 3, "an octal constant — 010 is 8, not 10; write the value in decimal or hex");
            if (k->s[k->n - 1] == 'l')
                nh = add(h, nh, max, k, set, "7.3", 2, "DCL16-C", 3, "the lowercase l suffix looks like the digit 1 — use L");
            continue;
        }
        if (k->kind != RT_ID) continue;
        if (fbody >= 0 && k->n >= 6 && k->n < 64) {
            char w[64];
            snprintf(w, sizeof(w), "%.*s", k->n, k->s);
            fasserts += strcasestr(w, "assert") != NULL && i + 1 < nt && t[i + 1].kind == RT_PUNCT && t[i + 1].s[0] == '(';
        }
        int call = i + 1 < nt && t[i + 1].kind == RT_PUNCT && t[i + 1].s[0] == '(';
        if (call && fbody >= 0 && i >= 1 && t[i - 1].kind == RT_PUNCT && strchr(";{}", t[i - 1].s[0]) && must_use(k)) {
            int e = match(t, nt, i + 1);
            if (e + 1 < nt && t[e + 1].kind == RT_PUNCT && t[e + 1].s[0] == ';') {
                char m[160];
                snprintf(m, sizeof(m), "the result of %.*s is thrown away — keep it and check it, or write (void) if that is intended", k->n, k->s);
                nh = addn(h, nh, max, k, set, "17.7", 2, "EXP12-C", 3, "7", m);
            }
        }
        if (is(k, "goto")) nh = addn(h, nh, max, k, set, "15.1", 3, NULL, 0, "1", "goto makes the control flow hard to follow — use a loop, break or a function");
        else if (is(k, "union")) nh = add(h, nh, max, k, set, "19.2", 3, NULL, 0, "a union lets the same bytes be read as different types");
        else if (is(k, "return") && fbody >= 0 && ++freturns == 2) nh = add(h, nh, max, k, set, "15.5", 3, NULL, 0, "a second return — the function should have a single exit at its end");
        else if ((is(k, "if") || is(k, "while") || is(k, "for") || is(k, "switch")) && call) {
            int e = match(t, nt, i + 1);
            int brace = e + 1 < nt && t[e + 1].kind == RT_PUNCT && t[e + 1].s[0] == '{';
            int dowhile = is(k, "while") && e + 1 < nt && t[e + 1].kind == RT_PUNCT && t[e + 1].s[0] == ';';
            if (!brace && !dowhile && !is(k, "switch")) {
                char m[120];
                snprintf(m, sizeof(m), "the body of this %.*s is not inside braces", k->n, k->s);
                nh = add(h, nh, max, k, set, "15.6", 2, "EXP19-C", 3, m);
            }
            if (is(k, "while") && e == i + 3 && (is(&t[i + 2], "1") || is(&t[i + 2], "true")))
                nh = addn(h, nh, max, k, set, NULL, 0, NULL, 0, "2", "a loop with no fixed upper bound — give it a limit the tools can prove, e.g. for (i = 0; i < MAX; i++)");
            if (is(k, "for")) {
                int s1 = -1, s2 = -1, pd = 0;
                for (int q = i + 1; q <= e; q++) {
                    if (t[q].kind != RT_PUNCT) continue;
                    pd += t[q].s[0] == '(' ? 1 : t[q].s[0] == ')' ? -1 : 0;
                    if (pd == 1 && t[q].s[0] == ';') { if (s1 < 0) s1 = q; else if (s2 < 0) s2 = q; }
                }
                if (s1 >= 0 && s2 == s1 + 1)
                    nh = addn(h, nh, max, k, set, NULL, 0, NULL, 0, "2", "a for loop without a condition never ends by itself — give it a fixed upper bound");
            }
            if (is(k, "for") && i + 3 < nt && (is(&t[i + 2], "float") || is(&t[i + 2], "double")))
                nh = add(h, nh, max, k, set, "14.1", 2, "FLP30-C", 2, "a floating-point loop counter — rounding makes the number of iterations unpredictable; count with an integer");
            if (is(k, "if") && brace && i >= 1 && is(&t[i - 1], "else")) {
                int b = match(t, nt, e + 1);
                if (!(b + 1 < nt && is(&t[b + 1], "else"))) nh = add(h, nh, max, &t[i - 1], set, "15.7", 2, NULL, 0, "an if … else if chain should end with a final else");
            }
        } else if (is(k, "else") && i + 1 < nt && !(t[i + 1].kind == RT_PUNCT && t[i + 1].s[0] == '{') && !is(&t[i + 1], "if"))
            nh = add(h, nh, max, k, set, "15.6", 2, "EXP19-C", 3, "the body of this else is not inside braces");
        else if (is(k, "do") && i + 1 < nt && !(t[i + 1].kind == RT_PUNCT && t[i + 1].s[0] == '{'))
            nh = add(h, nh, max, k, set, "15.6", 2, "EXP19-C", 3, "the body of this do is not inside braces");
        else if (call && fname && fbody >= 0 && k != fname && k->n == fname->n && !memcmp(k->s, fname->s, (size_t)k->n) && !(i && t[i - 1].kind == RT_PUNCT && (t[i - 1].s[0] == '.' || t[i - 1].s[0] == '>')))
            nh = addn(h, nh, max, k, set, "17.2", 2, "MEM05-C", 3, "1", "the function calls itself — recursion makes stack use impossible to bound");
        else if (call && (is(k, "malloc") || is(k, "calloc") || is(k, "realloc") || is(k, "free")))
            nh = addn(h, nh, max, k, set, "21.3", 2, NULL, 0, "3", "dynamic memory (malloc, calloc, realloc, free) should not be used in critical code");
        else if (call && (is(k, "atoi") || is(k, "atol") || is(k, "atoll") || is(k, "atof")))
            nh = add(h, nh, max, k, set, "21.7", 2, "ERR34-C", 2, "atoi/atol/atof cannot report errors — use strtol/strtod and check the end pointer and errno");
        else if (call && is(k, "system"))
            nh = add(h, nh, max, k, set, "21.8", 2, "ENV33-C", 2, "system() runs a shell — a crafted string can run any command; use posix_spawn");
        else if (call && (is(k, "abort") || is(k, "exit") || is(k, "getenv")))
            nh = add(h, nh, max, k, set, "21.8", 2, NULL, 0, "abort, exit and getenv should not be used in critical code");
        else if (call && (is(k, "qsort") || is(k, "bsearch")))
            nh = add(h, nh, max, k, set, "21.9", 2, NULL, 0, "qsort and bsearch have unspecified behaviour for equal elements");
        else if (call && is(k, "rand"))
            nh = add(h, nh, max, k, set, NULL, 0, "MSC30-C", 2, "rand() is predictable and has a short period — use arc4random()");
        else if (call && is(k, "gets"))
            nh = add(h, nh, max, k, set, NULL, 0, "MSC24-C", 2, "gets() cannot limit the input and was removed from C11 — use fgets()");
        else if (call && (is(k, "strcpy") || is(k, "strcat") || is(k, "sprintf") || is(k, "vsprintf")))
            nh = add(h, nh, max, k, set, NULL, 0, "STR31-C", 2, "the destination size is not checked — use strlcpy, strlcat or snprintf");
        else if (is(k, "struct") && i + 2 < nt) {
            int b = i + 1;
            if (t[b].kind == RT_ID) b++;
            if (b < nt && t[b].kind == RT_PUNCT && t[b].s[0] == '{') {
                int e = match(t, nt, b);
                for (int q = b + 1; q + 2 <= e; q++)
                    if (t[q].s[0] == '[' && t[q].kind == RT_PUNCT && t[q + 1].kind == RT_PUNCT && t[q + 1].s[0] == ']' && t[q + 2].kind == RT_PUNCT && t[q + 2].s[0] == ';')
                        nh = add(h, nh, max, &t[q], set, "18.7", 2, "MEM33-C", 2, "a flexible array member — the struct's size does not include it");
            }
        }
    }
    free(t);
    return nh;
}
static const RMap SCAN[] = {
    { "", NULL, "15.1", NULL, 3, 0, "goto — use a loop, break or a small function instead", "1" },
    { "", NULL, "15.5", NULL, 3, 0, "a function has more than one return" },
    { "", NULL, "15.6", "EXP19-C", 2, 3, "the body of if, else, for, while or do is not inside braces" },
    { "", NULL, "15.7", NULL, 2, 0, "an if … else if chain does not end with a final else" },
    { "", NULL, "17.2", "MEM05-C", 2, 3, "a function calls itself — recursion makes stack use impossible to bound", "1" },
    { "", NULL, "17.7", "EXP12-C", 2, 3, "the result of malloc, fopen, fgets, strtol… is thrown away", "7" },
    { "", NULL, "14.1", "FLP30-C", 2, 2, "a floating-point loop counter — rounding makes the iteration count unpredictable" },
    { "", NULL, "7.1", "DCL18-C", 2, 3, "an octal constant — 010 is 8, not 10" },
    { "", NULL, "7.3", "DCL16-C", 2, 3, "the lowercase l suffix looks like the digit 1" },
    { "", NULL, "18.7", "MEM33-C", 2, 2, "a flexible array member — the struct's size does not include it" },
    { "", NULL, "19.2", NULL, 3, 0, "a union lets the same bytes be read as different types" },
    { "", NULL, "20.5", NULL, 3, 0, "#undef makes it hard to know what a macro means at each point" },
    { "", NULL, "21.3", NULL, 2, 0, "dynamic memory: malloc, calloc, realloc, free", "3" },
    { "", NULL, "21.4", NULL, 2, 0, "<setjmp.h> — setjmp and longjmp", "1" },
    { "", NULL, "21.5", NULL, 2, 0, "<signal.h> — signal handling" },
    { "", NULL, "17.1", NULL, 2, 0, "<stdarg.h> — variable argument lists" },
    { "", NULL, "21.6", NULL, 2, 0, "<stdio.h> — the standard I/O functions" },
    { "", NULL, "21.10", NULL, 2, 0, "<time.h> — the time and date functions" },
    { "", NULL, "21.11", NULL, 2, 0, "<tgmath.h> — type-generic math" },
    { "", NULL, "21.7", "ERR34-C", 2, 2, "atoi, atol, atof cannot report errors — use strtol or strtod" },
    { "", NULL, "21.8", "ENV33-C", 2, 2, "system, abort, exit and getenv" },
    { "", NULL, "21.9", NULL, 2, 0, "qsort and bsearch" },
    { "", NULL, NULL, "MSC30-C", 0, 2, "rand() is predictable and has a short period — use arc4random()" },
    { "", NULL, NULL, "MSC24-C", 0, 2, "gets() cannot limit the input and was removed from C11 — use fgets()" },
    { "", NULL, NULL, "STR31-C", 0, 2, "strcpy, strcat, sprintf, vsprintf do not check the destination size" },
    { "", NULL, NULL, NULL, 0, 0, "a loop with no fixed upper bound: while (1), for (;;)", "2" },
    { "", NULL, NULL, NULL, 0, 0, "a function longer than 60 lines", "4" },
    { "", NULL, NULL, NULL, 0, 0, "a function with fewer than two assertions", "5" },
    { "", NULL, NULL, NULL, 0, 0, "a function-like macro or ## token pasting", "8" },
    { "", NULL, NULL, NULL, 0, 0, "a pointer to a pointer, or a function pointer", "9" },
};
int rules_count(void) { return (int)(PAP_COUNTOF(WM) + PAP_COUNTOF(AM) + PAP_COUNTOF(SCAN)); }
int rules_row(int i, RuleRow *r) {
    const RMap *m;
    int nw = (int)PAP_COUNTOF(WM), na = (int)PAP_COUNTOF(AM);
    if (i < 0 || i >= rules_count()) return 0;
    if (i < nw) { m = &WM[i]; snprintf(r->how, sizeof(r->how), "compiler warning -W%s", m->key); }
    else if (i < nw + na) { m = &AM[i - nw]; snprintf(r->how, sizeof(r->how), "static analyzer · %s%s%s", m->key, m->sub ? " · " : "", m->sub ? m->sub : ""); }
    else { m = &SCAN[i - nw - na]; snprintf(r->how, sizeof(r->how), "Rosetta Stoned reads the code"); }
    static const char *const mc[4] = { "", "mandatory", "required", "advisory" }, *const cc[4] = { "", "", "rule", "recommendation" };
    r->code[0] = r->sev[0] = 0;
    if (m->misra) snprintf(r->code, sizeof(r->code), "MISRA %s", m->misra);
    if (m->cert) snprintf(r->code + strlen(r->code), sizeof(r->code) - strlen(r->code), "%sCERT %s", m->misra ? " · " : "", m->cert);
    if (m->nasa) snprintf(r->code + strlen(r->code), sizeof(r->code) - strlen(r->code), "%sNASA %s", m->misra || m->cert ? " · " : "", m->nasa);
    if (m->misra) snprintf(r->sev, sizeof(r->sev), "%s", mc[PAP_CLAMP(m->mcat, 0, 3)]);
    if (m->cert) snprintf(r->sev + strlen(r->sev), sizeof(r->sev) - strlen(r->sev), "%s%s", m->misra ? " · " : "", cc[PAP_CLAMP(m->ccat, 0, 3)]);
    if (m->nasa) snprintf(r->sev + strlen(r->sev), sizeof(r->sev) - strlen(r->sev), "%sPower of 10", m->misra || m->cert ? " · " : "");
    snprintf(r->what, sizeof(r->what), "%s", m->what);
    return 1;
}
int rules_find(const char *q, RuleRow *r) {
    if (!q || strlen(q) < 4) return 0;
    for (int i = 0; i < rules_count(); i++)
        if (rules_row(i, r) && strcasestr(r->code, q)) return 1;
    return 0;
}
