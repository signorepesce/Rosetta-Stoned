#pragma once
#include "common.h"
#include "textbuf.h"
#include "project.h"
#include "runner.h"
#include "memx.h"
#include "lexer.h"
#include "lsp.h"
#include "structure.h"
#include "diff.h"
#include "git.h"
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#define PAP_VERSION "0.1.0"
#define TABW 4
#define LINE_CAP 16384
typedef struct { double x, y, w, h; } PRect;
static inline int in_rect(PRect r, double x, double y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}
static inline PRect rect(double x, double y, double w, double h) { PRect r = { x, y, w, h }; return r; }
enum {
    HOT_NONE, HOT_RUN, HOT_DEBUG, HOT_PAUSE, HOT_STOP, HOT_TAB, HOT_TAB_CLOSE,
    HOT_SEG_CONSOLE, HOT_CLEAR, HOT_OV_ROW, HOT_TOGGLE_SIDE, HOT_TOGGLE_PANEL,
    HOT_STEP_OVER, HOT_STEP_INTO, HOT_STEP_OUT, HOT_PANEL_TAB, HOT_FRAME, HOT_VAR_TOGGLE,
    HOT_WATCH_DEL, HOT_WATCH_ADD, HOT_MEM_ADDR, HOT_COMP_ROW, HOT_PROBLEM, HOT_FOLD, HOT_LANG, HOT_RERUN, HOT_CFG, HOT_CFGSEL, HOT_KEYREC, HOT_KEYRESET, HOT_SETBTN,
    HOT_GIT_TOGGLE, HOT_GIT_BTN, HOT_GIT_FILE, HOT_GIT_CHECK, HOT_GIT_COMMIT, HOT_ENC, HOT_PANEL_CLOSE, HOT_STATUS, HOT_PROB_SEV, HOT_PROB_SEARCH, HOT_PROB_ANALYZE, HOT_PROB_ROW, HOT_PROB_FIX, HOT_PROB_TOGGLE, HOT_WATCH_ROW, HOT_WATCH_TOGGLE, HOT_WATCH_WP, HOT_MEM_COLS, HOT_MEM_FOLLOW, HOT_MEM_OWNER, HOT_MEM_GOPTR, HOT_PERF_VIEW, HOT_PROF_SECS, HOT_PROF_START, HOT_LEAK_RUN, HOT_PROF_NODE, HOT_PROF_TOG, HOT_PROF_HOT, HOT_LEAK_ROW, HOT_LEAK_FRAME, HOT_MEM_NAV, HOT_MEM_FIND, HOT_MEM_SNAP, HOT_MEM_HEAP, HOT_MEM_MORE, HOT_MEM_BLOCK, HOT_MEM_ARRX, HOT_HOVER_MEM, HOT_MEM_ADDCOL, HOT_MEM_COLHDR, HOT_TOOL_ROW, HOT_TOOL_BIT, HOT_TOOL_ASCII, HOT_PROB_FIXALL, HOT_PROB_RULES, HOT_COLW, HOT_COLHDR, HOT_PANE_CLOSE, HOT_QF_ROW, HOT_QF_PILL, HOT_REF_ROW, HOT_PROB_CLEAR, HOT_REF_CLEAR, HOT_DIFF, HOT_GIT_CFILE, HOT_THREAD, HOT_GIT_BRANCH, HOT_SECT, HOT_DOCKV, HOT_DOCKH, HOT_PERF_CARD, HOT_CMAP, HOT_MAP
};
typedef struct { PRect r; int id, arg, enabled, owner; } Hot;
typedef struct { PRect r; int owner, off, len; } Trunc;
typedef struct { PRect view, tr; double *v, vmax, frac; int inv, hz, owner; } SBar;
typedef struct { char title[160], why[240]; int kind; } QfRow;
enum { TB_DEBUG, TB_STACK, TB_VARS, TB_WATCH, TB_BLOCKS, TB_PROF, TB_HOT, TB_TREE, TB_LEAK, TB_VM, TB_REGION, TB_HEAPKIND, TB_GITLOG, TB_TOOL, TB_ASCII, TB_REFC, TB_REFF, TB_REFR, TB_COUNT };
#define TB_MAXC 6
typedef struct {
    uint64_t cur, anchor;
    int64_t want_col;
    double sy, sx;
    int wrap, wrap_cols;
    int64_t *wl; int32_t *wx; int nw, capw;
    int64_t *wsum; int capws;
} View;
typedef struct {
    Doc *doc;
    Doc *vdoc;
    View v;
    PRect hdr, r;
    double max_sx;
} Pane;
enum { OV_NONE, OV_FILE, OV_LINE, OV_FIND, OV_ARRAY, OV_WATCH, OV_MEMORY, OV_BPCOND, OV_TOOLS, OV_SYMBOL, OV_PSEARCH, OV_REPLACE, OV_RENAME, OV_LANG, OV_EVAL, OV_SETVAL, OV_RUNCFG, OV_BPLIST, OV_SETTINGS, OV_GITCOMMIT, OV_GITBRANCH, OV_PFILTER, OV_MEMSET, OV_MEMFIND, OV_MEMMARK, OV_REFS, OV_NEWFILE, OV_NEWDIR, OV_FRENAME, OV_GITASK };
enum { FOCUS_EDITOR, FOCUS_CONSOLE };
enum { DRAG_NONE, DRAG_TEXT, DRAG_VSCROLL, DRAG_SIDE_SPLIT, DRAG_PANEL_SPLIT, DRAG_HOT, DRAG_COLUMN, DRAG_EDIT_SPLIT, DRAG_TERM_SEL, DRAG_GUTTER, DRAG_REORDER, DRAG_MEM, DRAG_COLW, DRAG_COLMOVE, DRAG_OVMOVE, DRAG_SBAR, DRAG_DOCK, DRAG_CMAP };
enum { MOD_SHIFT = 1, MOD_CMD = 2, MOD_ALT = 4, MOD_CTRL = 8 };
enum {
    M_OPEN = 1, M_NEW, M_SAVE, M_SAVE_AS, M_CLOSE_TAB, M_UNDO, M_REDO, M_CUT, M_COPY, M_PASTE,
    M_SELECT_ALL, M_FIND, M_FIND_NEXT, M_FIND_PREV, M_GOTO_LINE, M_GOTO_FILE, M_RUN, M_DEBUG,
    M_PAUSE, M_STOP, M_STEP_OVER, M_STEP_INTO, M_STEP_OUT, M_TOGGLE_BP,
    M_TOGGLE_SIDEBAR, M_TOGGLE_CONSOLE, M_NEXT_TAB, M_PREV_TAB, M_CLEAR_CONSOLE,
    M_FONT_BIGGER, M_FONT_SMALLER, M_FONT_RESET, M_TOGGLE_COMMENT, M_INDENT, M_OUTDENT,
    M_USE_SELECTION_FIND, M_RUN_TO_CURSOR, M_ADD_WATCH, M_VIEW_MEMORY, M_EDIT_BP, M_COMPLETE,
    M_GOTO_DEFINITION, M_NEXT_PROBLEM, M_SHOW_PROBLEMS, M_TOOLS, M_GOTO_SYMBOL, M_FOLD, M_UNFOLD_ALL, M_FIND_IN_PROJECT, M_REPLACE_ALL,
    M_NAV_BACK, M_NAV_FORWARD, M_ADD_NEXT, M_SELECT_ALL_OCC, M_SAN_NONE, M_SAN_ASAN, M_SAN_TSAN, M_SOFT_WRAP, M_SPLIT, M_SPLIT_ORIENT, M_FOCUS_OTHER, M_RENAME, M_SAVE_ALL, M_LANG, M_DOCS, M_TERMINAL, M_SIDE_RIGHT, M_PANEL_RIGHT, M_RUNCFG, M_EVAL, M_BPLIST, M_BPMUTE, M_SETTINGS,
    M_CONVERT, M_MANUAL, M_FLAGS, M_ANALYZE, M_ANALYZE_ALL, M_PROFILE, M_LEAKS, M_LEAKRUN, M_VMMAP, M_GIT_SHOW, M_GIT_COMMIT, M_GIT_PUSH, M_GIT_PULL, M_GIT_FETCH, M_GIT_BRANCH, M_GIT_SWITCH, M_GIT_STASH, M_GIT_POP, M_NEW_WINDOW, M_ASM, M_QUICKFIX, M_REF_C, M_REF_RULES,
    M_FORMAT, M_LINE_UP, M_LINE_DOWN, M_DUP_LINE, M_DEL_LINE, M_REOPEN, M_FIND_REFS, M_CALLERS, M_STACK, M_COVERAGE, M_DIFF_CLIP,
    M_GIT_UPDATE, M_GIT_UNSTASH, M_GIT_TAG, M_GIT_BLAME, M_GIT_HISTORY, M_GIT_DIFF, M_GIT_ROLLBACK, M_GIT_REMOTE, M_GIT_REV, M_CODEMAP
};
enum { PS_BUILD, PS_CLANGD, PS_ANALYZER, PS_TIDY, PS_SAN, PS_RUN, PS_MISRA, PS_CERT, PS_NASA };
typedef struct { char path[1024]; int line, col, severity, src, depth, doc, diag, sys, fx, fxl, fxc, fxel, fxec; char msg[512], code[64], fxt[96], fxline[200]; } Problem;
typedef struct { int kind, idx, n; } PRow;
typedef struct { struct DVar *v; int watch, depth; } WRow;
enum { RS_NONE, RS_TABS, RS_TOOL, RS_PHDR, RS_STATUS, RS_GIT, RS_FILES, RS_CARDS };
enum { ST_POS, ST_LANG, ST_ENC, ST_INDENT, ST_WRAP, ST_LSP, ST_SPACER, ST_LINES, ST_SIZE, ST_TIME, ST_GIT, ST_PANEL, ST_COUNT };
enum { TI_STEPS, TI_CFG, TI_RUN, TI_DEBUG, TI_PAUSE, TI_STOP, TI_SIDE, TI_MAP, TI_MAPTOOLS, TI_COUNT };
enum { PT_CONSOLE, PT_DEBUG, PT_LLDB, PT_TERM, PT_WATCH, PT_MEMORY, PT_PROBLEMS, PT_PERF, PT_GIT, PT_COUNT };
enum { K_UP = 1, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN, K_DEL, K_BS, K_RET, K_TAB, K_BACKTAB, K_ESC, K_F1 };
typedef struct RunCfg { char name[64]; char f[7][512]; char std[16]; int release, san, maxproc; } RunCfg;
enum { RC_ARGS, RC_CWD, RC_ENV, RC_INPUT, RC_BUILD, RC_RUN, RC_FLAGS };
typedef struct App {
    double w, h;
    int headless, no_lsp, fresh, rules;
    Doc **docs;
    int ndocs, capdocs, cur;
    Project *proj;
    int proj_announced;
    int show_side, show_panel, panel_tab, focus;
    double side_w, panel_h;
    Pane pane[2];
    int npane, fpane;
    int split_stack;
    double split_frac;
    int pane_inactive;
    PRect r_editors;
    Doc *rename_doc;
    char rename_old[256], rename_new[256];
    uint64_t rename_off, rename_gen;
    int rename_busy;
    double side_sy;
    int64_t side_sel;
    int ov;
    char ov_text[4096];
    int ov_len, ov_sel;
    double ov_sy;
    uint32_t ov_res[256];
    int ov_nres;
    uint64_t ov_origin;
    double term_sy[3];
    int tsel_tab, tsel_on, tsel_c0, tsel_c1;
    int64_t tsel_l0, tsel_l1;
    int rerun, rerun_debug;
    int side_right, panel_right;
    double panel_w;
    struct RunCfg *cfg_list;
    int cfg_n, cfg_sel, cfg_field;
    PRect r_cfgsel;
    double tool_w;
    void *setval_var;
    char crash[256];
    int bp_mute;
    int64_t gut_hover;
    int test_pick, test_pick_next, test_alert, key_rec;
    char test_menu[1024];
    void *va_var;
    int va_count, va_auto;
    char va_hint[200];
    char find[512];
    PRect r_tool, r_tabs, r_side, r_main, r_edit, r_gutter, r_text, r_vbar, r_panel,
         r_panel_hdr, r_con, r_status, r_ov, r_ov_list;
    double gutter_w, gutter_set, rd_x0, rd_y;
    int tab_order[16], tool_order[16], phdr_order[4], status_order[16], git_order[8], rd_kind, rd_item, tab_hide;
    Hot hot[1024];
    SBar sb[32], sbd;
    int nsb;
    Trunc trunc[512];
    int ntrunc, tip_on, colw_tb, colw_k;
    char tip_text[1200];
    double colw[TB_COUNT][TB_MAXC], colb[TB_COUNT][TB_MAXC + 1], colcur[TB_COUNT][TB_MAXC], colfit[TB_COUNT][TB_MAXC], colw_x0, colw_w0, colm_x0, colm_x, colm_off;
    int colord[TB_COUNT][TB_MAXC], colordn[TB_COUNT], colshow[TB_COUNT][TB_MAXC], coln[TB_COUNT], colm_tb, colm_i, colm_to;
    PRect r_qf;
    QfRow qf_row[16];
    char qf_msg[3][320];
    int qf_open, qf_n, qf_sel, qf_nmsg, qf_msev[3], ov_all, find_tot, find_idx, find_more;
    double ov_dx, ov_dy, ovm_x0, ovm_y0;
    double qf_x, qf_y;
    int nhot;
    int hot_owner;
    int pressed, pressed_arg, pressed_inside, press_clicks, scroll_mods;
    int drag, drag_clicks;
    double drag_off;
    uint64_t drag_a, drag_b;
    double font_size, ui_zoom, cw, lh, asc, desc;
    char msg[512];
    double msg_until;
    char marked[256];
    Doc *dbg_doc;
    int64_t dbg_line;
    int dbg_col;
    double max_sx;
    double dbg_sy, stk_sy, watch_sy, mem_sy, phot_sy, vmh_sy;
    void *dbg_rows[2048];
    int dbg_row_depth[2048], ndbg_rows;
    PRect r_vars;
    int pending_dap;
    char pend_prog[1024], pend_cwd[1024];
    uint8_t *mem;
    int64_t mem_len;
    uint64_t mem_addr;
    char mem_expr[256], mem_err[256];
    int mem_unit, mem_kind, mem_cols, mem_follow, mem_loading, mem_topfail, mem_botfail;
    int64_t mem_sel, mem_sel0;
    uint64_t mem_target;
    double mem_gy, mem_pitch, mem_lx, mem_heap_sy, mem_hx, mem_hy;
    int64_t mem_hover;
    int mem_focus;
    int mem_ncol, mem_col_size[8], mem_col_kind[8], mem_hitcol;
    double mem_colx[8], mem_colp[8], mem_colw[8], mem_sx, mem_sxmax, tool_h, tool_sy;
    PRect hover_r;
    double hover_x, hover_y;
    char hover_text[1024], hover_word[256];
    int hover_visible, hover_sticky;
    Doc *temp_bp_doc;
    int64_t temp_bp_line;
    Doc *bp_edit_doc;
    int64_t bp_edit_line;
    int autopair_pending;
    int sanitize;
    PRect dirty[8];
    int ndirty;
    int last_modified;
    int mc_batch;
    int64_t col_l0, col_c0;
    int comp_open;
    CItem *comp, *comp_lsp;
    int ncomp, ncomp_lsp, comp_sel;
    int comp_moved;
    int comp_pending, comp_retry;
    uint64_t comp_req_off;
    Doc *sig_doc;
    char sig_label[512];
    int sig_a, sig_b, sig_open;
    int64_t sig_line;
    uint64_t sig_token;
    double comp_sy;
    uint64_t comp_token, comp_start;
    Doc *comp_doc;
    PRect r_comp;
    char run_cwd[1024];
    char run_cmd[2048];
    uint64_t run_con_start;
    Problem *cprob, *aprob;
    int ncprob, capcprob, naprob, capaprob, prob_cursor, prob_sel, prob_hide[4], analyze_project;
    char prob_filter[128];
    double prob_sy, git_sy, gitf_sy, gitb_sy;
    int git_sel, gitf_sel;
    char git_at[48], git_msg[4096], git_q[128], git_ref[256];
    int git_amend, git_nomsg, git_ask;
    int watch_edit, watch_sel, wsync, perf_view, prof_secs, leak_run, cov_run, bomb;
    double pv_sy[4];
    PRect r_git_files, r_git_log, r_blame, r_git_br;
    int card_order[6];
} App;
int app_problems(const Problem **out);
int app_prob_fixable(const Problem *p);
void app_prob_fix_title(const Problem *p, char *out, size_t cap);
int app_fix_count(void);
void app_va_open(void *v, int direct);
int app_symbols(const Sym **out);
int app_bracket_pair(Doc *d, uint64_t *a, uint64_t *b);
extern App G;
void app_init(void);
void app_open_path(const char *path);
void app_resize(double w, double h);
void app_draw(CGContextRef c);
int headless_main(int argc, char **argv);
void app_dirty_add(double x, double y, double w, double h);
void app_insert_text(const char *utf8);
void app_set_marked(const char *utf8);
void app_command(const char *selector);
void app_mouse(int type, double x, double y, int clicks, int mods);
void app_scroll(double x, double y, double dx, double dy, int precise);
void app_menu(int tag);
int app_should_quit(void);
void app_on_wakeup(void);
void app_post_wakeup(void);
int app_cursor_at(double x, double y);
void app_caret_rect(double *x, double *y, double *h);
void app_mouse_moved(double x, double y);
int app_term_focused(void);
int app_key_recording(void);
void app_key_record(const char *key, int mods);
void app_cfg_label(char *out, size_t cap);
int app_term_key(int key, int ch, int mods);
Term *app_term_of(int tab);
int64_t app_term_first(Term *t, int tab, int *rows);
void app_save_session(void);
int app_restore_session(void);
const char *app_bp_cond(Doc *d, int64_t line);
int app_bp_off(Doc *d, int64_t line);
int app_bplist_row(int i, char *where, size_t wcap, char *code, size_t ccap, const char **cond, int *off);
int app_menu_enabled(int tag);
Doc *app_doc(void);
void app_layout(void);
int64_t cols_in(const char *s, size_t n, int64_t col);
int64_t col_of_off(Doc *d, uint64_t off);
int bp_has(Doc *d, int64_t line);
int app_debug_line_for(Doc *d);
int64_t app_line_to_row(Doc *d, int64_t L);
int app_line_tint(Doc *d, int64_t L, uint32_t *bar, uint32_t *bg);
double app_toolbar_w(void);
void app_issues_begin(Doc *d);
void app_set_active(int on);
const char *draw_trunc_text(int i);
int app_ref_rows(int kind, const char *q, const int **rows, int *total);
void app_ref_get(int kind, int i, char *name, char *group, char *sig, char *doc);
int app_flags_loading(void);
int ref_status(Doc *d, char *out, size_t cap);
int cov_line(Doc *d, int64_t line);
typedef struct { int l, r, h; } DRow;
typedef struct { DText t[2]; char title[2][700]; int edit[2], commit, nh, nr, cols; DHunk *h; DRow *r; double sx; } DiffView;
typedef struct { int on, n, cap, sel; char hash[41], subject[300]; GitFile *f; } CommitView;
const DiffView *diff_view(void);
const CommitView *commit_view(void);
void commit_close(void);
void commit_file(int i);
int diff_sync(void);
int diff_status(char *out, size_t cap);
double *diff_sx(void);
typedef struct { char path[1024]; int line, col; char name[96], text[200]; } RefRow;
int refs_rows(const RefRow **out, int *callers, const char **word);
int app_line_issue(int64_t L, const char **msg);
int app_find_hl(Doc *d, uint64_t *ca, uint64_t *cb);
void app_find_status(char *out, size_t cap);
int64_t app_row_to_line(Doc *d, int64_t row);
int64_t app_row_to_lineseg(Doc *d, int64_t row, int *seg);
void app_off_xy(Doc *d, uint64_t off, double *x, double *y);
int app_snippet_stops(Doc *d, uint64_t *a, uint64_t *b, int *active, int cap);
void app_pane_begin(int p);
void app_pane_end(void);
void hot_close_tab_for_test(int i);
struct LspEditT;
void app_apply_edits_for_test(void *edits, int n);
int64_t app_fold_at(Doc *d, int64_t L);
int64_t app_visual_lines(Doc *d);
int app_vbar(Doc *d, double *ty, double *th);
int sbar_hit(double x, double y);
int sbar_down(double x, double y);
int sbar_wheel(double x, double y, double dx, double dy);
void sbar_drag(double x, double y);
void app_demo_state(void);
void ui_fonts_init(double size);
void draw_all(CGContextRef c);
double ui_text_width(int font, const char *s);
enum { FONT_MONO, FONT_UI, FONT_UI_BOLD, FONT_TITLE, FONT_SMALL, FONT_SMALL_BOLD, FONT_BIG, FONT_GUTTER, FONT_MONO_BOLD, FONT_MONO_ITALIC, FONT_ZUI, FONT_ZUI_BOLD, FONT_ZTITLE, FONT_ZSMALL, FONT_ZSMALL_BOLD, FONT_COUNT };
typedef struct {
    void (*redraw)(void *w);
    void (*redraw_rect)(void *w, double x, double y, double ww, double h);
    void (*set_title)(void *w, const char *t);
    void (*clipboard_set)(void *w, const char *s, size_t n);
    char *(*clipboard_get)(void *w, size_t *n);
    char *(*open_panel)(void *w);
    char *(*save_panel)(void *w, const char *name);
    int (*alert)(void *w, const char *msg, const char *info, const char *b1, const char *b2, const char *b3);
    int (*menu)(void *w, const char *const *items, int n, double x, double y);
    void (*watch)(void *w, const char *root);
    int (*trash)(void *w, const char *path);
    void (*reveal)(void *w, const char *path);
    int (*resource)(void *w, const char *name, char *out, size_t cap);
    void (*set_key)(void *w, int tag, const char *key, int mods);
    void (*new_window)(void *w);
} PlatHost;
void engine_bind(const PlatHost *h, void *w);
int xsel_hit(double x, double y);
int xsel_active(void);
void xsel_clear(void);
void xsel_begin(double x, double y);
void xsel_move(double x, double y);
int xsel_contains(double x, double y);
char *xsel_text(void);
void xsel_draw(CGContextRef c);
int xsel_find(const char *s, PRect *r);
void app_close(void);
enum { DOCK_GIT, DOCK_DEBUG, DOCK_PERF, DOCK_CMAP, DOCK_COUNT };
enum { DOCK_MAXR = 4, DOCK_MAXC = 4 };
typedef struct { int nr, nc[DOCK_MAXR]; signed char id[DOCK_MAXR][DOCK_MAXC]; double rh[DOCK_MAXR], cw[DOCK_MAXR][DOCK_MAXC]; } Dock;
typedef struct { char title[64]; void (*draw)(CGContextRef c, PRect r, const void *ctx); const char *btn; int bhot, barg; } Sect;
void dock_draw(CGContextRef c, PRect r, int k, const Sect *s, const void *ctx);
const Dock *dock_get(int k);
void dock_press(int hot, int arg, double x, double y);
void dock_drag(double x, double y);
int dock_release(void);
void dock_reset(int k);
int dock_menu(int arg, double x, double y);
void cmap_open(const char *word);
void cmap_draw(CGContextRef c, PRect R);
void cmap_mouse(int type, double x, double y, int clicks);
int cmap_hover(double x, double y);
void cmap_scroll(double x, double y, double dx, double dy, int precise);
int cmap_status(char *out, size_t cap);
void cmap_saved(const char *path);
int cmap_ready(void);
int cmap_export_to(const char *path);
const char *cmap_hover_text(void);
int cmap_node_at(const char *name, double *x, double *y);
int cmap_scope(void);
void cmap_cmd(int arg);
void cmap_zoom(double f, double x, double y);
double cmap_zoom_level(void);
int cmap_can_back(void);
int cmap_hidden(void);
int cmap_lang_ok(const char *name);
int cmap_stats(int *nodes, int *visible);
void app_magnify(double x, double y, double m);
void ui_zoom_set(double z);
enum { UI_NZOOM = 5 };
static const double UI_ZOOMS[UI_NZOOM] = { 0.9, 1.0, 1.1, 1.25, 1.5 };
#define UZ (G.ui_zoom > 0 ? G.ui_zoom : 1.0)
void plat_redraw(void);
void plat_new_window(void);
void plat_redraw_rect(double x, double y, double w, double h);
void plat_set_title(const char *t);
void plat_clipboard_set(const char *s, size_t n);
char *plat_clipboard_get(size_t *n);
char *plat_open_panel(void);
char *plat_save_panel(const char *name);
int plat_alert(const char *msg, const char *info, const char *b1, const char *b2, const char *b3);
int plat_menu(const char *const *items, int n, double x, double y);
void plat_reveal(const char *path);
int plat_trash(const char *path);
void plat_watch(const char *root);
void app_files_changed(void);
int app_git_rows(const int **fi, const char **st, int *nst);
void git_commit_go(int push);
enum { GQ_TAG, GQ_RENAME, GQ_REV, GQ_STASH, GQ_REMOTE, GQ_FILTER };
const char *git_ask_text(int hint);
void git_ask(int kind, const char *init);
void compare_head(const char *rel);
int git_rollback_lines(Doc *d, int64_t L);
uint32_t git_path_col(const char *prel, int dir);
const char *git_blame_line(const Doc *d, int64_t L);
int app_reorder_item(const Hot *h, int *kind);
int app_prob_rows(const PRow **rows);
void app_prob_counts(int *ne, int *nw, int *nn);
int app_prob_open(int idx);
int app_watch_rows(const WRow **out);
void app_watch_fmt(const char *v, const char *type, int fmt, char *out, size_t cap);
int app_mem_owner(uint64_t a);
int app_mem_owners(void);
const char *app_mem_owner_info(int i, uint64_t *addr, uint64_t *size);
int app_mem_changed(uint64_t a);
const MemInfo *app_meminfo(void);
void app_mem_where(uint64_t a);
void app_mem_kind(uint64_t a, char *out, size_t cap);
void app_ov_open(int mode);
void app_cfg_preview(char *out, size_t cap);
struct ConvRow;
void app_tool_set(const char *text);
int plat_resource(const char *name, char *out, size_t cap);
