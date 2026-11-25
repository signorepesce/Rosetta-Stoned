#pragma once
#include "app.h"
#include "perf.h"
#include "keys.h"
#include <ImageIO/ImageIO.h>
#include "wrap.h"
#include "dap.h"
#include "tools.h"
#include "search.h"
#include "gitdiff.h"
#include "git.h"
#include "analyze.h"
#include "prof.h"
#include "conv.h"
#include "flags.h"
#include "toolkit.h"
#include "lsp.h"
#include "rules.h"
#include <math.h>
#include <ctype.h>
#define SIDE_HDR 26.0
#define SIDE_ROW 20.0
#define OV_ROW 30.0
#define MAXG 4096
enum { IC_NONE, IC_PLAY, IC_PAUSE, IC_STOP, IC_BUG, IC_SIDEBAR, IC_CONSOLE,
       IC_STEP_OVER, IC_STEP_INTO, IC_STEP_OUT, IC_SEARCH, IC_MAP };
enum { BS_NORMAL, BS_BLUE, BS_RED };
enum { PART_EDIT = 1, PART_EDIT2, PART_TABS, PART_SIDE, PART_PANEL, PART_TOOL, PART_STATUS, PART_FLOAT };
static inline void fillc(CGContextRef c, uint32_t hex, double a) {
    CGContextSetRGBFillColor(c, ((hex >> 16) & 255) / 255.0, ((hex >> 8) & 255) / 255.0, (hex & 255) / 255.0, a);
}
static inline void strokec(CGContextRef c, uint32_t hex, double a) {
    CGContextSetRGBStrokeColor(c, ((hex >> 16) & 255) / 255.0, ((hex >> 8) & 255) / 255.0, (hex & 255) / 255.0, a);
}
static inline CGRect cgr(PRect r) { return CGRectMake(r.x, r.y, r.w, r.h); }
typedef struct { uint32_t cols[5]; CGFloat locs[5]; int n; CGGradientRef g; } GradEntry;
#define GR2(a, b) 2, (const uint32_t[]){ (a), (b) }, NULL
#define GR4(a, b, c_, d, m) 4, (const uint32_t[]){ (a), (b), (c_), (d) }, (const CGFloat[]){ 0, (m), (m), 1 }
typedef struct { uint32_t cp; CTFontRef base, f; CGGlyph g; } FallbackEntry;
typedef struct { int tb, n, nmov, id, ord[TB_MAXC]; double b[TB_MAXC + 1], l[TB_MAXC], r[TB_MAXC]; } Cols;
extern double PK;
extern double GCW;
void frect(CGContextRef c, PRect r, uint32_t hex, double a);
void hline(CGContextRef c, double x0, double x1, double y, uint32_t hex, double a);
void vline(CGContextRef c, double x, double y0, double y1, uint32_t hex, double a);
void vgrad(CGContextRef c, PRect r, int n, const uint32_t *cols, const CGFloat *locs);
void vgrad_path(CGContextRef c, CGPathRef p, PRect r, int n, const uint32_t *cols, const CGFloat *locs);
CGPathRef rrect(PRect r, double rad) CF_RETURNS_RETAINED;
double ui_text_width(int font, const char *s);
extern double TT_NAT;
void trunc_mute(int on);
void trunc_retain(const int *redo);
double text_trunc(CGContextRef c, int font, const char *s, double x, double base, double maxw, uint32_t col, double a);
double text(CGContextRef c, int font, const char *s, double x, double base, uint32_t col, double a);
double text_emb(CGContextRef c, int font, const char *s, double x, double base, double maxw,
                       uint32_t col, uint32_t sh, double sha, double dy);
void mono_draw(CGContextRef c, int font, double x0, double base, const char *s, int n,
                      const uint8_t *cls, uint32_t solid, int64_t col0, int64_t ncols, double cw);
void hot_add(PRect r, int id, int arg, int enabled);
int is_pressed(int id, int arg);
void sb_thumb(CGContextRef c, PRect th, int on);
void sbar_core(CGContextRef c, PRect view, PRect tr, double frac, double *v, double vmax, int inv, int hz);
void sbar(CGContextRef c, PRect view, double content, double *sy);
void cols_init(Cols *k, int tb, double x0, double x1, const double *def, int n, int nmov);
double colw_of(const Cols *k, int i);
void col_fit(const Cols *k, int i, double right);
void cols_edges(CGContextRef c, const Cols *k, double y0, double y1, int line);
void cols_header(CGContextRef c, const Cols *k, PRect bar, const char *const *lab);
void split_edge(int tb, double x, double y0, double y1);
double mono_trunc(CGContextRef c, double x, double base, const char *s, uint32_t col, double maxw);
void draw_icon(CGContextRef c, int ic, double cx, double cy, double s, uint32_t col, double a);
double btn_width(int ic, const char *label);
double button(CGContextRef c, double x, double y, double h, int ic, const char *label, int style,
                     int enabled, int id, int arg);
void draw_marker(CGContextRef c, PRect r, uint32_t top, uint32_t bot, uint32_t brd);
double text_wrap(CGContextRef c, int font, const char *s, double x, double y, double w, double lh, uint32_t col);
double segmented_tabs(CGContextRef c, double x, double y, double h, const char **labels, const int *ids, int n, int sel, int hot_id, double maxw);
void small_button(CGContextRef c, PRect br, const char *label, int id, int arg);
void section_header(CGContextRef c, PRect r, const char *t);
void seg_buttons(CGContextRef c, double *x, double y, const char *const *labels, const int *args, int n, int sel, int hot);
void sev_icon(CGContextRef c, int sev, double x, double y);
void disclosure(CGContextRef c, double x, double y, int open);
void fmt_bytes(char *o, size_t cap, double b);
void draw_tip(CGContextRef c);
void draw_empty(CGContextRef c, PRect r);
void draw_toolkit(CGContextRef c, Doc *d, PRect R);
void draw_ref(CGContextRef c, Doc *d, PRect R);
void draw_diff(CGContextRef c, PRect R);
void draw_completion(CGContextRef c);
PRect pane_full(int p);
void draw_pane(CGContextRef c, int p);
void draw_signature(CGContextRef c);
void draw_quickfix(CGContextRef c);
int draw_hover_mem(CGContextRef c);
void git_glyph(CGContextRef c, double x, double y, uint32_t col);
void draw_panel(CGContextRef c);
