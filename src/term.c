#include "term.h"
#include <pthread.h>
#define SB_MAX_LINES 100000
#define SB_MAX_BYTES ((size_t)32 << 20)
#define MAXPAR 32
typedef struct { TCell *c; int n, cap; uint8_t wrap; } SbLine;
enum { S_GROUND, S_ESC, S_ESC_INTER, S_CSI, S_OSC, S_OSC_ESC, S_STR, S_STR_ESC };
struct Term {
    pthread_mutex_t mu;
    int rows, cols;
    TCell **pri, **alt, **scr;
    uint8_t *pwrap, *awrap, *wrap;
    int altmode;
    int cr, cc, wrapnext;
    uint32_t attr, fg, bg;
    int g[2], gl;
    struct { int cr, cc; uint32_t attr, fg, bg; int g0, g1, gl, origin, wrapnext; } sv[2];
    int top, bot, origin;
    int autowrap, insert, app_cursor, app_keypad, cursor_visible, bracketed, mouse, mouse_sgr;
    uint8_t *tabs;
    int st;
    int par[MAXPAR], npar, have_par;
    char priv, inter;
    char str[1024];
    int strn;
    uint32_t ucp;
    int uneed;
    uint32_t last_cp;
    SbLine *sb;
    int64_t sbcap, sbhead, sbn, dropped;
    size_t sbbytes;
    char title[256];
    uint64_t gen;
    TermReplyFn reply;
    void *rctx;
};
static int cp_width(uint32_t c) {
    if (c < 0x300) return 1;
    if ((c >= 0x300 && c <= 0x36F) || (c >= 0x1AB0 && c <= 0x1AFF) || (c >= 0x1DC0 && c <= 0x1DFF) || (c >= 0x20D0 && c <= 0x20FF) ||
        (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0x200B && c <= 0x200F) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x2060 ||
        (c >= 0xE0100 && c <= 0xE01EF))
        return 0;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) || (c >= 0x3041 && c <= 0x33FF) || (c >= 0x3400 && c <= 0x4DBF) ||
        (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xA000 && c <= 0xA4CF) || (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F300 && c <= 0x1F64F) ||
        (c >= 0x1F680 && c <= 0x1F6FF) || (c >= 0x1F900 && c <= 0x1F9FF) || (c >= 0x1FA70 && c <= 0x1FAFF) ||
        (c >= 0x20000 && c <= 0x2FFFD) || (c >= 0x30000 && c <= 0x3FFFD))
        return 2;
    return 1;
}
static const uint16_t DEC_GFX[31] = {
    0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x23BA,
    0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
};
static TCell blank(const Term *t) { return (TCell){ ' ', 0, t->bg }; }
static void clear_cells(Term *t, TCell *r, int a, int b) {
    TCell bl = blank(t);
    for (int i = PAP_MAX(a, 0); i < b && i < t->cols; i++) r[i] = bl;
}
static TCell **alloc_rows(int rows, int cols) {
    TCell **r = xmalloc(sizeof(TCell *) * (size_t)rows);
    for (int i = 0; i < rows; i++) {
        r[i] = xmalloc(sizeof(TCell) * (size_t)cols);
        for (int k = 0; k < cols; k++) r[i][k] = (TCell){ ' ', 0, 0 };
    }
    return r;
}
static void free_rows(TCell **r, int rows) {
    if (!r) return;
    for (int i = 0; i < rows; i++) free(r[i]);
    free(r);
}
static void sb_drop_oldest(Term *t) {
    SbLine *l = &t->sb[t->sbhead];
    t->sbbytes -= (size_t)l->cap * sizeof(TCell);
    free(l->c);
    l->c = NULL;
    l->n = l->cap = 0;
    t->sbhead = (t->sbhead + 1) % t->sbcap;
    t->sbn--;
    t->dropped++;
}
static int is_blank_cell(const TCell *c) { return (TC_CP(c->ch) == ' ' || TC_CP(c->ch) == 0) && !(c->ch & TA_MASK) && !c->bg; }
static void sb_push(Term *t, const TCell *row, int wrapped) {
    int n = t->cols;
    while (n > 0 && is_blank_cell(&row[n - 1])) n--;
    while (t->sbn > 1 && t->sbbytes + (size_t)n * sizeof(TCell) > SB_MAX_BYTES) sb_drop_oldest(t);
    SbLine *l;
    if (t->sbn == t->sbcap) {
        l = &t->sb[t->sbhead];
        t->sbhead = (t->sbhead + 1) % t->sbcap;
        t->dropped++;
    } else {
        l = &t->sb[(t->sbhead + t->sbn) % t->sbcap];
        t->sbn++;
    }
    if (l->cap < n) {
        int nc = PAP_MAX(n, 16);
        t->sbbytes += (size_t)(nc - l->cap) * sizeof(TCell);
        l->c = xrealloc(l->c, sizeof(TCell) * (size_t)nc);
        l->cap = nc;
    }
    l->n = n;
    l->wrap = (uint8_t)wrapped;
    if (n) memcpy(l->c, row, sizeof(TCell) * (size_t)n);
}
static void scroll_up(Term *t, int top, int bot, int n) {
    if (n <= 0 || top > bot) return;
    if (n > bot - top + 1) n = bot - top + 1;
    for (int k = 0; k < n; k++) {
        TCell *first = t->scr[top];
        if (!t->altmode && top == 0) sb_push(t, first, t->wrap[top]);
        memmove(&t->scr[top], &t->scr[top + 1], sizeof(TCell *) * (size_t)(bot - top));
        memmove(&t->wrap[top], &t->wrap[top + 1], (size_t)(bot - top));
        t->scr[bot] = first;
        t->wrap[bot] = 0;
        clear_cells(t, first, 0, t->cols);
    }
}
static void delete_lines(Term *t, int top, int bot, int n) {
    if (n <= 0 || top > bot) return;
    if (n > bot - top + 1) n = bot - top + 1;
    for (int k = 0; k < n; k++) {
        TCell *first = t->scr[top];
        memmove(&t->scr[top], &t->scr[top + 1], sizeof(TCell *) * (size_t)(bot - top));
        memmove(&t->wrap[top], &t->wrap[top + 1], (size_t)(bot - top));
        t->scr[bot] = first;
        t->wrap[bot] = 0;
        clear_cells(t, first, 0, t->cols);
    }
}
static void scroll_down(Term *t, int top, int bot, int n) {
    if (n <= 0 || top > bot) return;
    if (n > bot - top + 1) n = bot - top + 1;
    for (int k = 0; k < n; k++) {
        TCell *last = t->scr[bot];
        memmove(&t->scr[top + 1], &t->scr[top], sizeof(TCell *) * (size_t)(bot - top));
        memmove(&t->wrap[top + 1], &t->wrap[top], (size_t)(bot - top));
        t->scr[top] = last;
        t->wrap[top] = 0;
        clear_cells(t, last, 0, t->cols);
    }
}
static void line_feed(Term *t) {
    if (t->cr == t->bot) scroll_up(t, t->top, t->bot, 1);
    else if (t->cr < t->rows - 1) t->cr++;
}
static void reverse_index(Term *t) {
    if (t->cr == t->top) scroll_down(t, t->top, t->bot, 1);
    else if (t->cr > 0) t->cr--;
}
static void move_to(Term *t, int r, int c) {
    int lo = t->origin ? t->top : 0, hi = t->origin ? t->bot : t->rows - 1;
    if (t->origin) r += t->top;
    t->cr = PAP_CLAMP(r, lo, hi);
    t->cc = PAP_CLAMP(c, 0, t->cols - 1);
    t->wrapnext = 0;
}
static void put_cp(Term *t, uint32_t cp) {
    if (t->g[t->gl] == 1 && cp >= 0x60 && cp <= 0x7e) cp = DEC_GFX[cp - 0x60];
    int w = cp_width(cp);
    if (w == 0) return;
    if (t->wrapnext && t->autowrap) {
        t->wrap[t->cr] = 1;
        t->cc = 0;
        line_feed(t);
    }
    t->wrapnext = 0;
    if (w == 2 && t->cc == t->cols - 1) {
        if (t->autowrap) { t->scr[t->cr][t->cc] = blank(t); t->wrap[t->cr] = 1; t->cc = 0; line_feed(t); }
        else return;
    }
    TCell *row = t->scr[t->cr];
    if (t->insert) {
        memmove(&row[t->cc + w], &row[t->cc], sizeof(TCell) * (size_t)PAP_MAX(0, t->cols - t->cc - w));
    }
    if (row[t->cc].ch & TA_WIDE2 && t->cc > 0) row[t->cc - 1] = blank(t);
    if (row[t->cc].ch & TA_WIDE && t->cc + 1 < t->cols) row[t->cc + 1] = blank(t);
    row[t->cc] = (TCell){ cp | t->attr | (w == 2 ? TA_WIDE : 0), t->fg, t->bg };
    if (w == 2) row[t->cc + 1] = (TCell){ ' ' | t->attr | TA_WIDE2, t->fg, t->bg };
    t->last_cp = cp;
    if (t->cc + w >= t->cols) { t->cc = t->cols - 1; t->wrapnext = 1; }
    else t->cc += w;
}
static void reply(Term *t, const char *s) {
    if (t->reply) t->reply(t->rctx, s, strlen(s));
}
static void save_cursor(Term *t) {
    int k = t->altmode;
    t->sv[k].cr = t->cr; t->sv[k].cc = t->cc; t->sv[k].attr = t->attr; t->sv[k].fg = t->fg; t->sv[k].bg = t->bg;
    t->sv[k].g0 = t->g[0]; t->sv[k].g1 = t->g[1]; t->sv[k].gl = t->gl; t->sv[k].origin = t->origin; t->sv[k].wrapnext = t->wrapnext;
}
static void restore_cursor(Term *t) {
    int k = t->altmode;
    t->cr = PAP_MIN(t->sv[k].cr, t->rows - 1); t->cc = PAP_MIN(t->sv[k].cc, t->cols - 1);
    t->attr = t->sv[k].attr; t->fg = t->sv[k].fg; t->bg = t->sv[k].bg;
    t->g[0] = t->sv[k].g0; t->g[1] = t->sv[k].g1; t->gl = t->sv[k].gl; t->origin = t->sv[k].origin; t->wrapnext = t->sv[k].wrapnext;
}
static void set_alt(Term *t, int on, int clear) {
    if (on == t->altmode) return;
    t->altmode = on;
    t->scr = on ? t->alt : t->pri;
    t->wrap = on ? t->awrap : t->pwrap;
    if (on && clear) for (int r = 0; r < t->rows; r++) { clear_cells(t, t->alt[r], 0, t->cols); t->awrap[r] = 0; }
    t->top = 0;
    t->bot = t->rows - 1;
}
static void soft_reset(Term *t) {
    t->attr = 0; t->fg = 0; t->bg = 0;
    t->g[0] = t->g[1] = 0; t->gl = 0;
    t->top = 0; t->bot = t->rows - 1; t->origin = 0;
    t->autowrap = 1; t->insert = 0; t->app_cursor = 0; t->app_keypad = 0; t->cursor_visible = 1;
    t->bracketed = 0; t->mouse = 0; t->mouse_sgr = 0;
    t->wrapnext = 0;
    for (int c = 0; c < t->cols; c++) t->tabs[c] = c % 8 == 0;
}
static int P(Term *t, int i, int def) { return i < t->npar && t->par[i] > 0 ? t->par[i] : def; }
static uint32_t sgr_color(Term *t, int *i) {
    int k = *i;
    if (k + 1 < t->npar && t->par[k + 1] == 5 && k + 2 < t->npar) { *i = k + 2; return TCOL_IDX(t->par[k + 2] & 255); }
    if (k + 1 < t->npar && t->par[k + 1] == 2) {
        int r0 = k + 2;
        if (t->npar - r0 >= 4 && t->par[r0] < 0) r0++;
        if (r0 + 2 < t->npar) { *i = r0 + 2; return TCOL_RGB(t->par[r0] & 255, t->par[r0 + 1] & 255, t->par[r0 + 2] & 255); }
    }
    *i = t->npar;
    return 0;
}
static void sgr(Term *t) {
    if (!t->npar) { t->attr = 0; t->fg = t->bg = 0; return; }
    for (int i = 0; i < t->npar; i++) {
        int p = t->par[i] < 0 ? 0 : t->par[i];
        switch (p) {
        case 0: t->attr = 0; t->fg = t->bg = 0; break;
        case 1: t->attr |= TA_BOLD; break;
        case 2: t->attr |= TA_DIM; break;
        case 3: t->attr |= TA_ITALIC; break;
        case 4: t->attr |= TA_UNDER; break;
        case 7: t->attr |= TA_INVERSE; break;
        case 9: t->attr |= TA_STRIKE; break;
        case 21: t->attr |= TA_UNDER; break;
        case 22: t->attr &= ~(TA_BOLD | TA_DIM); break;
        case 23: t->attr &= ~TA_ITALIC; break;
        case 24: t->attr &= ~TA_UNDER; break;
        case 27: t->attr &= ~TA_INVERSE; break;
        case 29: t->attr &= ~TA_STRIKE; break;
        case 38: t->fg = sgr_color(t, &i); break;
        case 39: t->fg = 0; break;
        case 48: t->bg = sgr_color(t, &i); break;
        case 49: t->bg = 0; break;
        default:
            if (p >= 30 && p <= 37) t->fg = TCOL_IDX(p - 30);
            else if (p >= 40 && p <= 47) t->bg = TCOL_IDX(p - 40);
            else if (p >= 90 && p <= 97) t->fg = TCOL_IDX(p - 90 + 8);
            else if (p >= 100 && p <= 107) t->bg = TCOL_IDX(p - 100 + 8);
            break;
        }
    }
}
static void set_mode(Term *t, int on) {
    for (int i = 0; i < PAP_MAX(t->npar, 1); i++) {
        int p = i < t->npar ? t->par[i] : 0;
        if (t->priv == '?') {
            switch (p) {
            case 1: t->app_cursor = on; break;
            case 6: t->origin = on; move_to(t, 0, 0); break;
            case 7: t->autowrap = on; break;
            case 25: t->cursor_visible = on; break;
            case 47: case 1047: set_alt(t, on, on); break;
            case 1049:
                if (on) { save_cursor(t); set_alt(t, 1, 1); }
                else { set_alt(t, 0, 0); restore_cursor(t); }
                break;
            case 1048: if (on) save_cursor(t); else restore_cursor(t); break;
            case 1000: case 1002: case 1003: t->mouse = on ? p : 0; break;
            case 1006: t->mouse_sgr = on; break;
            case 2004: t->bracketed = on; break;
            default: break;
            }
        } else if (p == 4) t->insert = on;
    }
}
static void erase_display(Term *t, int mode) {
    if (mode == 0) {
        clear_cells(t, t->scr[t->cr], t->cc, t->cols);
        for (int r = t->cr + 1; r < t->rows; r++) { clear_cells(t, t->scr[r], 0, t->cols); t->wrap[r] = 0; }
    } else if (mode == 1) {
        for (int r = 0; r < t->cr; r++) { clear_cells(t, t->scr[r], 0, t->cols); t->wrap[r] = 0; }
        clear_cells(t, t->scr[t->cr], 0, t->cc + 1);
    } else if (mode == 2 || mode == 3) {
        if (mode == 2 && !t->altmode) {
            int last = t->rows - 1;
            while (last >= 0) {
                int blank_row = 1;
                for (int c = 0; c < t->cols && blank_row; c++) if (!is_blank_cell(&t->scr[last][c])) blank_row = 0;
                if (!blank_row) break;
                last--;
            }
            for (int r = 0; r <= last; r++) sb_push(t, t->scr[r], t->wrap[r]);
        }
        for (int r = 0; r < t->rows; r++) { clear_cells(t, t->scr[r], 0, t->cols); t->wrap[r] = 0; }
        if (mode == 3) while (t->sbn) sb_drop_oldest(t);
    }
}
static void csi(Term *t, char f) {
    TCell *row = t->scr[t->cr];
    if (t->priv == '>' || t->priv == '=') {
        if (f == 'c' && t->priv == '>') reply(t, "\x1b[>0;95;0c");
        return;
    }
    switch (f) {
    case '@': {
        int n = PAP_MIN(P(t, 0, 1), t->cols - t->cc);
        memmove(&row[t->cc + n], &row[t->cc], sizeof(TCell) * (size_t)(t->cols - t->cc - n));
        clear_cells(t, row, t->cc, t->cc + n);
        break;
    }
    case 'A': t->cr = PAP_MAX(t->cr - P(t, 0, 1), t->cr >= t->top ? t->top : 0); t->wrapnext = 0; break;
    case 'B': case 'e': t->cr = PAP_MIN(t->cr + P(t, 0, 1), t->cr <= t->bot ? t->bot : t->rows - 1); t->wrapnext = 0; break;
    case 'C': case 'a': t->cc = PAP_MIN(t->cc + P(t, 0, 1), t->cols - 1); t->wrapnext = 0; break;
    case 'D': t->cc = PAP_MAX(t->cc - P(t, 0, 1), 0); t->wrapnext = 0; break;
    case 'E': t->cr = PAP_MIN(t->cr + P(t, 0, 1), t->bot); t->cc = 0; t->wrapnext = 0; break;
    case 'F': t->cr = PAP_MAX(t->cr - P(t, 0, 1), t->top); t->cc = 0; t->wrapnext = 0; break;
    case 'G': case '`': t->cc = PAP_CLAMP(P(t, 0, 1) - 1, 0, t->cols - 1); t->wrapnext = 0; break;
    case 'H': case 'f': move_to(t, P(t, 0, 1) - 1, P(t, 1, 1) - 1); break;
    case 'I': for (int k = P(t, 0, 1); k > 0; k--) { do t->cc++; while (t->cc < t->cols - 1 && !t->tabs[t->cc]); } t->cc = PAP_MIN(t->cc, t->cols - 1); break;
    case 'J': erase_display(t, P(t, 0, 0)); break;
    case 'K': {
        int m = P(t, 0, 0);
        if (m == 0) clear_cells(t, row, t->cc, t->cols);
        else if (m == 1) clear_cells(t, row, 0, t->cc + 1);
        else clear_cells(t, row, 0, t->cols);
        break;
    }
    case 'L': if (t->cr >= t->top && t->cr <= t->bot) scroll_down(t, t->cr, t->bot, P(t, 0, 1)); break;
    case 'M': if (t->cr >= t->top && t->cr <= t->bot) delete_lines(t, t->cr, t->bot, P(t, 0, 1)); break;
    case 'P': {
        int n = PAP_MIN(P(t, 0, 1), t->cols - t->cc);
        memmove(&row[t->cc], &row[t->cc + n], sizeof(TCell) * (size_t)(t->cols - t->cc - n));
        clear_cells(t, row, t->cols - n, t->cols);
        break;
    }
    case 'S': scroll_up(t, t->top, t->bot, P(t, 0, 1)); break;
    case 'T': scroll_down(t, t->top, t->bot, P(t, 0, 1)); break;
    case 'X': clear_cells(t, row, t->cc, t->cc + P(t, 0, 1)); break;
    case 'Z': for (int k = P(t, 0, 1); k > 0 && t->cc > 0; k--) { do t->cc--; while (t->cc > 0 && !t->tabs[t->cc]); } break;
    case 'b': for (int k = PAP_MIN(P(t, 0, 1), 65535); k > 0 && t->last_cp; k--) put_cp(t, t->last_cp); break;
    case 'c': reply(t, "\x1b[?1;2c"); break;
    case 'd': t->cr = PAP_CLAMP(P(t, 0, 1) - 1, 0, t->rows - 1); t->wrapnext = 0; break;
    case 'g': if (P(t, 0, 0) == 0) t->tabs[t->cc] = 0; else if (P(t, 0, 0) == 3) memset(t->tabs, 0, (size_t)t->cols); break;
    case 'h': set_mode(t, 1); break;
    case 'l': set_mode(t, 0); break;
    case 'm': sgr(t); break;
    case 'n':
        if (P(t, 0, 0) == 5) reply(t, "\x1b[0n");
        else if (P(t, 0, 0) == 6) {
            char b[48];
            snprintf(b, sizeof(b), "\x1b[%d;%dR", (t->origin ? t->cr - t->top : t->cr) + 1, t->cc + 1);
            reply(t, b);
        }
        break;
    case 'r': {
        int top = P(t, 0, 1) - 1, bot = P(t, 1, t->rows) - 1;
        if (top < bot && bot < t->rows) { t->top = top; t->bot = bot; move_to(t, 0, 0); }
        break;
    }
    case 's': save_cursor(t); break;
    case 'u': restore_cursor(t); break;
    case 't': break;
    default: break;
    }
}
static void esc(Term *t, char c) {
    switch (c) {
    case '7': save_cursor(t); break;
    case '8': restore_cursor(t); break;
    case 'D': line_feed(t); break;
    case 'E': t->cc = 0; line_feed(t); break;
    case 'H': t->tabs[t->cc] = 1; break;
    case 'M': reverse_index(t); break;
    case 'c': {
        set_alt(t, 0, 0);
        soft_reset(t);
        for (int r = 0; r < t->rows; r++) { clear_cells(t, t->pri[r], 0, t->cols); t->pwrap[r] = 0; }
        t->cr = t->cc = 0;
        break;
    }
    case '=': t->app_keypad = 1; break;
    case '>': t->app_keypad = 0; break;
    default: break;
    }
}
static void osc(Term *t) {
    t->str[t->strn] = 0;
    int code = atoi(t->str);
    const char *semi = strchr(t->str, ';');
    if ((code == 0 || code == 2) && semi) snprintf(t->title, sizeof(t->title), "%s", semi + 1);
}
static void control(Term *t, unsigned char c) {
    switch (c) {
    case '\a': break;
    case '\b': if (t->cc > 0) t->cc--; t->wrapnext = 0; break;
    case '\t': {
        int x = t->cc + 1;
        while (x < t->cols - 1 && !t->tabs[x]) x++;
        t->cc = PAP_MIN(x, t->cols - 1);
        t->wrapnext = 0;
        break;
    }
    case '\n': case '\v': case '\f': line_feed(t); t->wrapnext = 0; break;
    case '\r': t->cc = 0; t->wrapnext = 0; break;
    case 0x0e: t->gl = 1; break;
    case 0x0f: t->gl = 0; break;
    default: break;
    }
}
void term_feed(Term *t, const char *s, size_t n) {
    const unsigned char *u = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = u[i];
        if (t->st == S_GROUND) {
            if (t->uneed) {
                if ((c & 0xC0) == 0x80) {
                    t->ucp = (t->ucp << 6) | (c & 0x3F);
                    if (--t->uneed == 0) put_cp(t, t->ucp);
                    continue;
                }
                t->uneed = 0;
                put_cp(t, 0xFFFD);
            }
            if (c >= 0x20 && c < 0x7f) {
                if (t->g[t->gl] == 0 && !t->insert) {
                    size_t j = i;
                    while (j < n && u[j] >= 0x20 && u[j] < 0x7f) {
                        if (t->wrapnext || t->cc >= t->cols - 1) { put_cp(t, u[j]); j++; continue; }
                        TCell *cell = &t->scr[t->cr][t->cc];
                        if (cell->ch & (TA_WIDE | TA_WIDE2)) { put_cp(t, u[j]); j++; continue; }
                        *cell = (TCell){ u[j] | t->attr, t->fg, t->bg };
                        t->cc++;
                        j++;
                    }
                    t->last_cp = u[j - 1];
                    i = j - 1;
                } else put_cp(t, c);
                continue;
            }
            if (c >= 0x80) {
                if (c >= 0xF0 && c < 0xF8) { t->ucp = c & 0x07; t->uneed = 3; }
                else if (c >= 0xE0) { t->ucp = c & 0x0F; t->uneed = 2; }
                else if (c >= 0xC0) { t->ucp = c & 0x1F; t->uneed = 1; }
                else put_cp(t, 0xFFFD);
                continue;
            }
            if (c == 0x1b) { t->st = S_ESC; continue; }
            if (c != 0x7f) control(t, c);
            continue;
        }
        if (c == 0x18 || c == 0x1a) { t->st = S_GROUND; continue; }
        switch (t->st) {
        case S_ESC:
            if (c == '[') { t->st = S_CSI; t->npar = 0; t->have_par = 0; t->priv = 0; t->inter = 0; memset(t->par, 0, sizeof(t->par)); }
            else if (c == ']') { t->st = S_OSC; t->strn = 0; }
            else if (c == 'P' || c == 'X' || c == '^' || c == '_') { t->st = S_STR; }
            else if (c == '(' || c == ')' || c == '*' || c == '+' || c == '#' || c == '%' || c == ' ') { t->inter = (char)c; t->st = S_ESC_INTER; }
            else if (c < 0x20) control(t, c);
            else { esc(t, (char)c); t->st = S_GROUND; }
            break;
        case S_ESC_INTER:
            if (t->inter == '(') t->g[0] = c == '0' ? 1 : 0;
            else if (t->inter == ')') t->g[1] = c == '0' ? 1 : 0;
            t->st = S_GROUND;
            break;
        case S_CSI:
            if (c >= '0' && c <= '9') {
                if (!t->have_par) { t->have_par = 1; if (t->npar < MAXPAR) t->par[t->npar++] = 0; }
                if (t->npar <= MAXPAR) t->par[t->npar - 1] = PAP_MIN(t->par[t->npar - 1] * 10 + (c - '0'), 1000000);
            } else if (c == ';' || c == ':') {
                if (!t->have_par && t->npar < MAXPAR) t->par[t->npar++] = c == ':' ? -1 : 0;
                t->have_par = 0;
            } else if (c >= 0x3c && c <= 0x3f) {
                t->priv = (char)c;
            } else if (c >= 0x20 && c <= 0x2f) {
                t->inter = (char)c;
            } else if (c >= 0x40 && c <= 0x7e) {
                if (!t->inter) csi(t, (char)c);
                else if (t->inter == ' ' && c == 'q') {}
                else if (t->inter == '!' && c == 'p') soft_reset(t);
                t->st = S_GROUND;
            } else if (c < 0x20) control(t, c);
            break;
        case S_OSC:
            if (c == 0x07) { osc(t); t->st = S_GROUND; }
            else if (c == 0x1b) t->st = S_OSC_ESC;
            else if (t->strn < (int)sizeof(t->str) - 1) t->str[t->strn++] = (char)c;
            break;
        case S_OSC_ESC:
            osc(t);
            t->st = S_GROUND;
            if (c != '\\') { t->st = S_ESC; i--; }
            break;
        case S_STR:
            if (c == 0x1b) t->st = S_STR_ESC;
            else if (c == 0x07) t->st = S_GROUND;
            break;
        case S_STR_ESC:
            t->st = c == '\\' ? S_GROUND : S_STR;
            break;
        default: t->st = S_GROUND; break;
        }
    }
    t->gen++;
}
void term_feed_text(Term *t, const char *s, size_t n) {
    size_t a = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '\n') continue;
        term_feed(t, s + a, i - a);
        term_feed(t, "\r\n", 2);
        a = i + 1;
    }
    if (a < n) term_feed(t, s + a, n - a);
}
Term *term_new(int rows, int cols) {
    Term *t = xcalloc(1, sizeof(Term));
    pthread_mutex_init(&t->mu, NULL);
    t->rows = PAP_MAX(rows, 2);
    t->cols = PAP_MAX(cols, 10);
    t->pri = alloc_rows(t->rows, t->cols);
    t->alt = alloc_rows(t->rows, t->cols);
    t->pwrap = xcalloc((size_t)t->rows, 1);
    t->awrap = xcalloc((size_t)t->rows, 1);
    t->scr = t->pri;
    t->wrap = t->pwrap;
    t->tabs = xcalloc((size_t)t->cols, 1);
    t->sbcap = SB_MAX_LINES;
    t->sb = xcalloc((size_t)t->sbcap, sizeof(SbLine));
    soft_reset(t);
    return t;
}
void term_free(Term *t) {
    if (!t) return;
    free_rows(t->pri, t->rows);
    free_rows(t->alt, t->rows);
    free(t->pwrap);
    free(t->awrap);
    free(t->tabs);
    for (int64_t i = 0; i < t->sbn; i++) free(t->sb[(t->sbhead + i) % t->sbcap].c);
    free(t->sb);
    pthread_mutex_destroy(&t->mu);
    free(t);
}
void term_lock(Term *t) { pthread_mutex_lock(&t->mu); }
void term_unlock(Term *t) { pthread_mutex_unlock(&t->mu); }
void term_set_reply(Term *t, TermReplyFn fn, void *ctx) { t->reply = fn; t->rctx = ctx; }
static void resize_screen(Term *t, TCell ***rowsp, uint8_t **wrapp, int rows, int cols, int is_primary) {
    TCell **old = *rowsp;
    uint8_t *ow = *wrapp;
    int shift = 0;
    if (rows < t->rows && is_primary) {
        int used = t->altmode ? t->rows : t->cr + 1;
        shift = PAP_MAX(0, used - rows);
        if (!t->altmode) for (int r = 0; r < shift; r++) sb_push(t, old[r], ow[r]);
    }
    TCell **nr = alloc_rows(rows, cols);
    uint8_t *nw = xcalloc((size_t)rows, 1);
    for (int r = 0; r < rows && r + shift < t->rows; r++) {
        memcpy(nr[r], old[r + shift], sizeof(TCell) * (size_t)PAP_MIN(cols, t->cols));
        if (cols < t->cols && (nr[r][cols - 1].ch & TA_WIDE)) nr[r][cols - 1] = (TCell){ ' ', 0, 0 };
        nw[r] = ow[r + shift];
    }
    free_rows(old, t->rows);
    free(ow);
    *rowsp = nr;
    *wrapp = nw;
    if (is_primary == !t->altmode) t->cr -= shift;
}
void term_resize(Term *t, int rows, int cols) {
    rows = PAP_CLAMP(rows, 2, 1000);
    cols = PAP_CLAMP(cols, 10, 2000);
    if (rows == t->rows && cols == t->cols) return;
    int alt = t->altmode;
    resize_screen(t, &t->pri, &t->pwrap, rows, cols, 1);
    resize_screen(t, &t->alt, &t->awrap, rows, cols, 0);
    t->scr = alt ? t->alt : t->pri;
    t->wrap = alt ? t->awrap : t->pwrap;
    t->rows = rows;
    t->cols = cols;
    t->tabs = xrealloc(t->tabs, (size_t)cols);
    for (int c = 0; c < cols; c++) t->tabs[c] = c % 8 == 0;
    t->top = 0;
    t->bot = rows - 1;
    t->cr = PAP_CLAMP(t->cr, 0, rows - 1);
    t->cc = PAP_CLAMP(t->cc, 0, cols - 1);
    for (int k = 0; k < 2; k++) { t->sv[k].cr = PAP_MIN(t->sv[k].cr, rows - 1); t->sv[k].cc = PAP_MIN(t->sv[k].cc, cols - 1); }
    t->wrapnext = 0;
    t->gen++;
}
void term_reset(Term *t) {
    while (t->sbn) sb_drop_oldest(t);
    set_alt(t, 0, 0);
    soft_reset(t);
    for (int r = 0; r < t->rows; r++) { clear_cells(t, t->pri[r], 0, t->cols); t->pwrap[r] = 0; }
    t->cr = t->cc = 0;
    t->st = S_GROUND;
    t->gen++;
}
int term_rows(const Term *t) { return t->rows; }
int term_cols(const Term *t) { return t->cols; }
int64_t term_lines(const Term *t) { return (t->altmode ? 0 : t->sbn) + t->rows; }
int64_t term_dropped(const Term *t) { return t->altmode ? 0 : t->dropped; }
const char *term_title(const Term *t) { return t->title; }
const TCell *term_line(const Term *t, int64_t i, int *n, int *wrapped) {
    int64_t sbn = t->altmode ? 0 : t->sbn;
    if (i < 0 || i >= sbn + t->rows) { *n = 0; if (wrapped) *wrapped = 0; return NULL; }
    if (i < sbn) {
        const SbLine *l = &t->sb[(t->sbhead + i) % t->sbcap];
        *n = l->n;
        if (wrapped) *wrapped = l->wrap;
        return l->c;
    }
    int r = (int)(i - sbn);
    *n = t->cols;
    if (wrapped) *wrapped = t->wrap[r];
    return t->scr[r];
}
void term_cursor(const Term *t, int *row, int *col, int *visible) {
    *row = t->cr;
    *col = t->cc;
    *visible = t->cursor_visible;
}
int term_mode(const Term *t, int m) {
    switch (m) {
    case TM_APP_CURSOR: return t->app_cursor;
    case TM_BRACKETED: return t->bracketed;
    case TM_ALT: return t->altmode;
    case TM_MOUSE: return t->mouse;
    case TM_MOUSE_SGR: return t->mouse_sgr;
    case TM_APP_KEYPAD: return t->app_keypad;
    default: return 0;
    }
}
size_t term_memory(const Term *t) { return t->sbbytes + (size_t)t->rows * (size_t)t->cols * sizeof(TCell) * 2; }
static int put_utf8(char *o, uint32_t cp) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}
char *term_text(const Term *t, int64_t l0, int c0, int64_t l1, int c1) {
    int64_t base = term_dropped(t);
    if (l1 < l0 || (l1 == l0 && c1 < c0)) { int64_t tl = l0; l0 = l1; l1 = tl; int tc = c0; c0 = c1; c1 = tc; }
    size_t cap = 256, n = 0;
    char *s = xmalloc(cap);
    for (int64_t L = l0; L <= l1; L++) {
        int len = 0, wr = 0;
        const TCell *c = term_line(t, L - base, &len, &wr);
        int a = L == l0 ? c0 : 0, b = L == l1 ? PAP_MIN(c1, len) : len;
        int end = b;
        if (L != l1 || c1 >= len) while (end > a && c && is_blank_cell(&c[end - 1])) end--;
        for (int k = a; k < end && c; k++) {
            if (c[k].ch & TA_WIDE2) continue;
            if (n + 8 > cap) { cap *= 2; s = xrealloc(s, cap); }
            uint32_t cp = TC_CP(c[k].ch);
            n += (size_t)put_utf8(s + n, cp ? cp : ' ');
        }
        if (L != l1 && !wr) { if (n + 2 > cap) { cap *= 2; s = xrealloc(s, cap); } s[n++] = '\n'; }
    }
    s[n] = 0;
    return s;
}
