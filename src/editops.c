#include "appint.h"
static uint64_t sel_a(const Doc *d) { return PAP_MIN(d->cur, d->anchor); }
static uint64_t sel_b(const Doc *d) { return PAP_MAX(d->cur, d->anchor); }
#define ALLMAN_FMT "{BasedOnStyle: LLVM, BreakBeforeBraces: Allman, IndentWidth: %d, TabWidth: %d, UseTab: %s, ColumnLimit: 0, " "AllowShortFunctionsOnASingleLine: None, AllowShortIfStatementsOnASingleLine: Never, AllowShortLoopsOnASingleLine: false, " "AllowShortBlocksOnASingleLine: Never, AllowShortCaseLabelsOnASingleLine: false, AllowShortEnumsOnASingleLine: false, " "IndentCaseLabels: false, PointerAlignment: Right, SortIncludes: Never, MaxEmptyLinesToKeep: 2, KeepEmptyLinesAtTheStartOfBlocks: false}"
static int has_style_file(const char *path) {
    char dir[PATH_MAX], f[PATH_MAX + 32];
    if (!path) return 0;
    snprintf(dir, sizeof(dir), "%s", path);
    for (int depth = 0; depth < 64; depth++) {
        char *sl = strrchr(dir, '/');
        if (!sl) return 0;
        *sl = 0;
        snprintf(f, sizeof(f), "%s/.clang-format", dir);
        if (!access(f, R_OK)) return 1;
        snprintf(f, sizeof(f), "%s/_clang-format", dir);
        if (!access(f, R_OK)) return 1;
        if (!dir[0]) return 0;
    }
    return 0;
}
static void apply_text(Doc *d, const char *t, size_t n) {
    char *o = doc_text(d, 0, d->len);
    size_t on = (size_t)d->len, p = 0, s = 0;
    while (p < on && p < n && o[p] == t[p]) p++;
    while (s < on - p && s < n - p && o[on - 1 - s] == t[n - 1 - s]) s++;
    free(o);
    if (p == on && p == n) { msg("Already formatted"); return; }
    uint64_t L = doc_line_of(d, d->cur), ls = doc_line_start(d, L);
    uint64_t lead = 0;
    for (uint64_t q = ls; q < d->cur; q++) lead += doc_byte(d, q) != ' ' && doc_byte(d, q) != '\t';
    mc_clear(d);
    d->anchor = p;
    d->cur = on - s;
    ed_replace_sel(d, t + p, n - p - s, CO_NONE);
    uint64_t nl = PAP_MIN(L, d->lf), q = doc_line_start(d, nl), e = doc_line_end(d, nl);
    while (q < e && (doc_byte(d, q) == ' ' || doc_byte(d, q) == '\t')) q++;
    for (uint64_t k = 0; q < e && k < lead; q++) k += doc_byte(d, q) != ' ' && doc_byte(d, q) != '\t';
    d->cur = d->anchor = q;
    d->want_col = -1;
    ensure_visible(d);
    update_title();
}
void format_code(Doc *d) {
    if (!d || d->ro || d->tool) return;
    const char *id = lang_get(d->lang)->id;
    if (!asm_lang_ok(d)) { msg("Format Code works on C and C++ files"); return; }
    char cf[PATH_MAX];
    if (!tool_resolve("clang-format", cf, sizeof(cf))) { msg("Format Code needs clang-format — it comes with Xcode and the Command Line Tools"); return; }
    char tmp[] = "/tmp/rosetta-fmt-XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0) { msg("Format Code: cannot write a temporary file"); return; }
    char *txt = doc_text(d, 0, d->len);
    size_t left = (size_t)d->len, off = 0;
    while (left) {
        ssize_t w = write(fd, txt + off, left);
        if (w <= 0) break;
        off += (size_t)w;
        left -= (size_t)w;
    }
    close(fd);
    free(txt);
    char style[1400], lines[64] = "";
    if (has_style_file(d->path)) snprintf(style, sizeof(style), "file");
    else snprintf(style, sizeof(style), ALLMAN_FMT, TABW, TABW, d->use_tabs ? "ForIndentation" : "Never");
    if (has_sel(d)) {
        uint64_t a = doc_line_of(d, sel_a(d)), b = doc_line_of(d, sel_b(d));
        if (b > a && doc_line_start(d, b) == sel_b(d)) b--;
        snprintf(lines, sizeof(lines), " -lines=%llu:%llu", (unsigned long long)a + 1, (unsigned long long)b + 1);
    }
    Str c = { 0 };
    str_q(&c, cf);
    str_cat(&c, " -style=");
    str_q(&c, style);
    str_cat(&c, " -assume-filename=");
    str_q(&c, d->path ? d->path : !strcmp(id, "cpp") ? "main.cpp" : "main.c");
    str_cat(&c, lines);
    str_cat(&c, " < ");
    str_q(&c, tmp);
    str_cat(&c, " 2>&1");
    FILE *f = popen(c.s, "r");
    free(c.s);
    Str out = { 0 };
    char buf[8192];
    size_t got;
    while (f && (got = fread(buf, 1, sizeof(buf), f)) > 0) str_catn(&out, buf, got);
    int rc = f ? pclose(f) : -1;
    unlink(tmp);
    if (rc != 0 || !out.s) {
        char first[200] = "";
        if (out.s) snprintf(first, sizeof(first), "%.*s", (int)strcspn(out.s, "\n"), out.s);
        msg("clang-format failed%s%s", first[0] ? ": " : "", first);
        free(out.s);
        return;
    }
    apply_text(d, out.s, out.n);
    free(out.s);
}
static void sel_lines(Doc *d, uint64_t *l0, uint64_t *l1) {
    *l0 = doc_line_of(d, sel_a(d));
    *l1 = doc_line_of(d, sel_b(d));
    if (*l1 > *l0 && doc_line_start(d, *l1) == sel_b(d)) (*l1)--;
}
void line_move(Doc *d, int down) {
    if (!d || d->ro || d->tool) return;
    mc_clear(d);
    uint64_t l0, l1;
    sel_lines(d, &l0, &l1);
    if (down ? l1 >= d->lf : l0 == 0) return;
    uint64_t a = doc_line_start(d, down ? l0 : l0 - 1), b = doc_line_end(d, down ? l1 + 1 : l1);
    uint64_t bs = doc_line_start(d, l0), be = doc_line_end(d, l1), os = down ? doc_line_start(d, l1 + 1) : a, oe = down ? b : doc_line_end(d, l0 - 1);
    char *blk = doc_text(d, bs, be), *oth = doc_text(d, os, oe);
    size_t bn = (size_t)(be - bs), on = (size_t)(oe - os);
    char *w = xmalloc(bn + on + 2);
    if (down) { memcpy(w, oth, on); w[on] = '\n'; memcpy(w + on + 1, blk, bn); }
    else { memcpy(w, blk, bn); w[bn] = '\n'; memcpy(w + bn + 1, oth, on); }
    int64_t shift = down ? (int64_t)on + 1 : -(int64_t)on - 1;
    uint64_t c = d->cur, an = d->anchor;
    d->anchor = a;
    d->cur = b;
    ed_replace_sel(d, w, bn + on + 1, CO_NONE);
    d->cur = (uint64_t)((int64_t)c + shift);
    d->anchor = (uint64_t)((int64_t)an + shift);
    d->want_col = -1;
    free(blk);
    free(oth);
    free(w);
    ensure_visible(d);
    update_title();
}
void line_duplicate(Doc *d) {
    if (!d || d->ro || d->tool) return;
    mc_clear(d);
    uint64_t a = sel_a(d), b = sel_b(d);
    if (b > a && doc_line_of(d, a) == doc_line_of(d, b)) {
        char *t = doc_text(d, a, b);
        d->anchor = d->cur = b;
        ed_replace_sel(d, t, (size_t)(b - a), CO_NONE);
        d->anchor = b;
        d->cur = b + (b - a);
        free(t);
        update_title();
        return;
    }
    uint64_t l0, l1;
    sel_lines(d, &l0, &l1);
    uint64_t s = doc_line_start(d, l0), e = doc_line_end(d, l1), c = d->cur, an = d->anchor;
    char *t = doc_text(d, s, e);
    size_t n = (size_t)(e - s);
    char *w = xmalloc(n + 2);
    w[0] = '\n';
    memcpy(w + 1, t, n);
    d->anchor = d->cur = e;
    ed_replace_sel(d, w, n + 1, CO_NONE);
    d->cur = c + n + 1;
    d->anchor = an + n + 1;
    d->want_col = -1;
    free(t);
    free(w);
    ensure_visible(d);
    update_title();
}
void line_delete(Doc *d) {
    if (!d || d->ro || d->tool) return;
    mc_clear(d);
    uint64_t l0, l1;
    sel_lines(d, &l0, &l1);
    uint64_t a = doc_line_start(d, l0), b = l1 < d->lf ? doc_line_start(d, l1 + 1) : doc_line_end(d, l1);
    if (l1 >= d->lf && l0 > 0) a = doc_line_end(d, l0 - 1);
    if (a == b) return;
    d->anchor = a;
    d->cur = b;
    ed_replace_sel(d, "", 0, CO_NONE);
    uint64_t L = PAP_MIN(l0, d->lf), q = doc_line_start(d, L), e = doc_line_end(d, L);
    while (q < e && (doc_byte(d, q) == ' ' || doc_byte(d, q) == '\t')) q++;
    d->cur = d->anchor = q;
    d->want_col = -1;
    ensure_visible(d);
    update_title();
}
