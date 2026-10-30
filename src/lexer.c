#include "lexer.h"
#include <string.h>
#include <strings.h>
#include <ctype.h>
enum { ST_NORMAL = 0, ST_BLOCK = 1, ST_TRIPLE_DQ = 2, ST_TRIPLE_SQ = 3, ST_BACKTICK = 4, ST_FENCE = 5 };
#define LMIN(a, b) ((a) < (b) ? (a) : (b))
#define SET(a, b, t) do { if (cls && (b) > (a)) memset(cls + (a), (t), (size_t)((b) - (a))); } while (0)
static inline int is_id_start(unsigned char c) { return c == '_' || isalpha(c) || c >= 0x80; }
static inline int is_id(unsigned char c) { return c == '_' || isalnum(c) || c >= 0x80; }
static inline int starts(const char *s, int n, const char *w) {
    int k = (int)strlen(w);
    return k <= n && memcmp(s, w, (size_t)k) == 0;
}
static int find_sub(const char *s, int n, int from, const char *w) {
    int k = (int)strlen(w);
    for (int i = from; i + k <= n; i++)
        if (s[i] == w[0] && memcmp(s + i, w, (size_t)k) == 0) return i;
    return -1;
}
static int lex_markdown(const char *s, int n, uint8_t *cls, int state) {
    int i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    if (n - i >= 3 && !memcmp(s + i, "```", 3)) {
        SET(0, n, TK_STRING);
        return state == ST_FENCE ? ST_NORMAL : ST_FENCE;
    }
    if (state == ST_FENCE) { SET(0, n, TK_STRING); return ST_FENCE; }
    SET(0, n, TK_TEXT);
    if (i < n && (s[i] == '#' || s[i] == '=')) { SET(0, n, TK_KEYWORD); return ST_NORMAL; }
    if (i < n && s[i] == '>') { SET(0, n, TK_COMMENT); return ST_NORMAL; }
    if (i + 1 < n && (s[i] == '-' || s[i] == '*' || s[i] == '+') && s[i + 1] == ' ') SET(i, i + 1, TK_KEYWORD);
    for (int j = i; j < n; j++) {
        if (s[j] == '`') {
            int e = j + 1;
            while (e < n && s[e] != '`') e++;
            SET(j, LMIN(e + 1, n), TK_STRING);
            j = e;
        } else if (s[j] == '*' && j + 1 < n && s[j + 1] == '*') {
            int e = find_sub(s, n, j + 2, "**");
            if (e > 0) { SET(j, e + 2, TK_TYPE); j = e + 1; }
        } else if (s[j] == '[') {
            int e = find_sub(s, n, j, "](");
            if (e > 0) {
                int c = find_sub(s, n, e, ")");
                if (c > 0) { SET(j, e + 1, TK_FUNC); SET(e + 1, c + 1, TK_CONST); j = c; }
            }
        }
    }
    return ST_NORMAL;
}
static int lex_chars(const Lang *L, const char *s, int n, uint8_t *cls) {
    if (!cls) return 0;
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        uint8_t k = c < 128 ? L->charcls[c] : 0xFF;
        cls[i] = k == 0xFF ? L->chars_other : k;
    }
    return 0;
}
static int lex_latex(const Lang *L, const char *s, int n, uint8_t *cls) {
    SET(0, n, TK_TEXT);
    for (int i = 0; i < n; i++) {
        if (s[i] == '%' && (i == 0 || s[i - 1] != '\\')) { SET(i, n, TK_COMMENT); break; }
        if (s[i] == '\\') {
            int j = i + 1;
            while (j < n && isalpha((unsigned char)s[j])) j++;
            if (j == i + 1 && j < n) j++;
            SET(i, j, TK_KEYWORD);
            i = j - 1;
        } else if (s[i] == '$') {
            int j = i + 1;
            while (j < n && s[j] != '$') j++;
            SET(i, LMIN(j + 1, n), TK_STRING);
            i = j;
        } else if (s[i] == '{' || s[i] == '}' || s[i] == '[' || s[i] == ']') {
            SET(i, i + 1, TK_TYPE);
        }
    }
    (void)L;
    return 0;
}
static int lex_diff(const char *s, int n, uint8_t *cls) {
    int t = TK_TEXT;
    if (n >= 2 && s[0] == '@' && s[1] == '@') t = TK_TYPE;
    else if (n >= 3 && (!strncmp(s, "+++", 3) || !strncmp(s, "---", 3))) t = TK_PREPROC;
    else if (n && s[0] == '+') t = TK_COMMENT;
    else if (n && s[0] == '-') t = TK_STRING;
    else if (n >= 4 && !strncmp(s, "diff", 4)) t = TK_KEYWORD;
    SET(0, n, t);
    return 0;
}
int lex_line(int lang, const char *s, int n, uint8_t *cls, int state) {
    const Lang *L = lang_get(lang);
    switch (L->mode) {
    case LMODE_MARKDOWN: return lex_markdown(s, n, cls, state);
    case LMODE_CHARS: return lex_chars(L, s, n, cls);
    case LMODE_LATEX: return lex_latex(L, s, n, cls);
    case LMODE_DIFF: return lex_diff(s, n, cls);
    default: break;
    }
    if (lang == LANG_NONE || (!L->nkw && !L->line[0] && !L->bopen && !L->quotes[0])) { SET(0, n, TK_TEXT); return 0; }
    int i = 0;
    if (state == ST_BLOCK) {
        int e = L->bclose ? find_sub(s, n, 0, L->bclose) : -1;
        if (e < 0) { SET(0, n, TK_COMMENT); return ST_BLOCK; }
        i = e + (int)strlen(L->bclose);
        SET(0, i, TK_COMMENT);
        state = ST_NORMAL;
    } else if (state == ST_TRIPLE_DQ || state == ST_TRIPLE_SQ) {
        int e = find_sub(s, n, 0, state == ST_TRIPLE_DQ ? "\"\"\"" : "'''");
        if (e < 0) { SET(0, n, TK_STRING); return state; }
        i = e + 3;
        SET(0, i, TK_STRING);
        state = ST_NORMAL;
    } else if (state == ST_BACKTICK) {
        int j = 0;
        while (j < n && s[j] != '`') { if (s[j] == '\\') j++; j++; }
        if (j >= n) { SET(0, n, TK_STRING); return ST_BACKTICK; }
        i = j + 1;
        SET(0, i, TK_STRING);
        state = ST_NORMAL;
    }
    int seen_code = 0;
    for (int k = 0; k < i; k++) if (s[k] != ' ' && s[k] != '\t') { seen_code = 1; break; }
    if ((L->eq_keys || L->colon_keys) && !seen_code) {
        int j = i;
        while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '-')) j++;
        int k0 = j;
        while (j < n && (is_id((unsigned char)s[j]) || s[j] == '.' || s[j] == '-' || s[j] == '[' || s[j] == ']')) j++;
        int k = j;
        while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
        if (j > k0 && k < n && ((L->eq_keys && s[k] == '=') || (L->colon_keys && s[k] == ':'))) {
            SET(i, k0, TK_TEXT);
            SET(k0, j, TK_KEYWORD);
            i = j;
            seen_code = 1;
        }
    }
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c == ' ' || c == '\t') { SET(i, i + 1, TK_TEXT); i++; continue; }
        if (L->bopen && starts(s + i, n - i, L->bopen)) {
            int ol = (int)strlen(L->bopen);
            int e = find_sub(s, n, i + ol, L->bclose);
            if (e < 0) { SET(i, n, TK_COMMENT); return ST_BLOCK; }
            e += (int)strlen(L->bclose);
            SET(i, e, TK_COMMENT);
            i = e;
            seen_code = 1;
            continue;
        }
        int is_comment = 0;
        for (int k = 0; k < 3 && L->line[k]; k++)
            if (starts(s + i, n - i, L->line[k])) { is_comment = 1; break; }
        if (is_comment && !(L->dollar_var && c == '#' && i > 0 && s[i - 1] == '$')) {
            SET(i, n, TK_COMMENT);
            return ST_NORMAL;
        }
        if (L->preproc && c == '#' && !seen_code) {
            int j = i + 1;
            while (j < n && (s[j] == ' ' || s[j] == '\t')) j++;
            int w0 = j;
            while (j < n && is_id((unsigned char)s[j])) j++;
            SET(i, j, TK_PREPROC);
            if ((j - w0 == 7 && !memcmp(s + w0, "include", 7)) || (j - w0 == 6 && !memcmp(s + w0, "import", 6))) {
                int k = j;
                while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
                if (k < n && s[k] == '<') {
                    int e = k;
                    while (e < n && s[e] != '>') e++;
                    SET(j, LMIN(e + 1, n), TK_STRING);
                    j = LMIN(e + 1, n);
                }
            }
            i = j;
            seen_code = 1;
            continue;
        }
        seen_code = 1;
        if (L->quotes[0] && c && strchr(L->quotes, c)) {
            if (L->triple && i + 2 < n && s[i + 1] == (char)c && s[i + 2] == (char)c && c != '`') {
                const char *close = c == '"' ? "\"\"\"" : "'''";
                int e = find_sub(s, n, i + 3, close);
                if (e < 0) { SET(i, n, TK_STRING); return c == '"' ? ST_TRIPLE_DQ : ST_TRIPLE_SQ; }
                SET(i, e + 3, TK_STRING);
                i = e + 3;
                continue;
            }
            int j = i + 1;
            while (j < n && (unsigned char)s[j] != c) { if (s[j] == '\\') j++; j++; }
            if (j >= n && c == '`' && L->backtick_ml) { SET(i, n, TK_STRING); return ST_BACKTICK; }
            if (j < n) j++;
            if (j > n) j = n;
            int t = TK_STRING;
            if (L->json_keys) {
                int k = j;
                while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
                if (k < n && s[k] == ':') t = TK_KEYWORD;
            }
            SET(i, j, t);
            i = j;
            continue;
        }
        if ((isdigit(c) || (c == '.' && i + 1 < n && isdigit((unsigned char)s[i + 1]))) &&
            (i == 0 || !is_id((unsigned char)s[i - 1]))) {
            int j = i + 1;
            int hex = i + 1 < n && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X');
            while (j < n) {
                unsigned char d = (unsigned char)s[j];
                if (isalnum(d) || d == '.' || d == '_' || d == '\'') { j++; continue; }
                if ((d == '+' || d == '-') && !hex && (s[j - 1] == 'e' || s[j - 1] == 'E' || s[j - 1] == 'p' || s[j - 1] == 'P')) { j++; continue; }
                break;
            }
            SET(i, j, TK_NUMBER);
            i = j;
            continue;
        }
        if (L->tags && c == '<') {
            int j = i + 1;
            if (j < n && (s[j] == '/' || s[j] == '!' || s[j] == '?')) j++;
            int w0 = j;
            while (j < n && (is_id((unsigned char)s[j]) || s[j] == '-' || s[j] == ':')) j++;
            if (j > w0) { SET(i, j, TK_KEYWORD); i = j; continue; }
        }
        if (is_id_start(c) || (c == '@' && L->at_words) || (c == '$' && L->dollar_var)) {
            int j = i + 1;
            if (c == '$' && j < n && (s[j] == '(' || s[j] == '{')) {
                char close = s[j] == '(' ? ')' : '}';
                int e = j;
                while (e < n && s[e] != close) e++;
                SET(i, LMIN(e + 1, n), TK_CONST);
                i = LMIN(e + 1, n);
                continue;
            }
            while (j < n && is_id((unsigned char)s[j])) j++;
            int len = j - i;
            int t = TK_TEXT;
            if (c == '$') t = TK_CONST;
            else if (c == '@') t = L->at_words == AT_DECORATOR ? TK_PREPROC : TK_KEYWORD;
            else {
                int kc = lang_kw_class(L, s + i, len);
                if (kc >= 0) t = kc;
                else {
                    int k = j;
                    while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
                    int caps = len >= 2, alpha = 0;
                    for (int q = i; q < j; q++) {
                        unsigned char d = (unsigned char)s[q];
                        if (islower(d)) { caps = 0; break; }
                        if (isupper(d)) alpha = 1;
                    }
                    if ((L->colon_keys && k < n && s[k] == ':') || (L->eq_keys && k < n && s[k] == '=' && (k + 1 >= n || s[k + 1] != '=')))
                        t = TK_KEYWORD;
                    else if (k < n && s[k] == '(') t = TK_FUNC;
                    else if (caps && alpha) t = TK_CONST;
                    else if (L->caps_types && isupper(c)) t = TK_TYPE;
                    else if (L->c_types && len > 2 && s[j - 2] == '_' && s[j - 1] == 't') t = TK_TYPE;
                    else if (L->macro_bang && k < n && s[k] == '!') t = TK_FUNC;
                }
            }
            SET(i, j, t);
            i = j;
            continue;
        }
        SET(i, i + 1, TK_TEXT);
        i++;
    }
    return state;
}
