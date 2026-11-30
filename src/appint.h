#pragma once
#include "app.h"
#include "reap.h"
#include "memx.h"
#include "toolkit.h"
#include "rules.h"
#include "json.h"
void dock_save(JBuf *b);
void dock_load(const JVal *v);
#include "dap.h"
#include "words.h"
#include "tools.h"
#include "structure.h"
#include "wrap.h"
#include "search.h"
#include "gitdiff.h"
#include "api.h"
#include "rpc.h"
#include "perf.h"
#include "keys.h"
#include "git.h"
#include "analyze.h"
#include "prof.h"
#include "conv.h"
#include "flags.h"
#include "asmv.h"
#include "fixadv.h"
#include <copyfile.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <dispatch/dispatch.h>
enum { CO_NONE, CO_TYPE, CO_BACK, CO_FWD };
typedef struct { int num; uint64_t a, b; } SnipStop;
typedef struct { Doc *d; SnipStop *st; int n, cap; int cur; } SNT;
typedef struct { char key[PATH_MAX]; RunCfg *c; int n, cap, sel; } CfgSet;
enum {
    C_LEFT = 1, C_RIGHT, C_UP, C_DOWN, C_WLEFT, C_WRIGHT, C_BOL, C_EOL, C_BOD, C_EOD, C_PGUP, C_PGDN,
    C_SPGUP, C_SPGDN, C_STOP, C_SEND, C_BS, C_DEL, C_WBS, C_WDEL, C_BOLBS, C_EOLDEL, C_NL, C_TAB,
    C_BACKTAB, C_CANCEL, C_CENTER, C_INTERRUPT, C_SELALL, C_COMPLETE
};
static inline int is_idc(int c) { return c == '_' || (c >= 0 && (isalnum(c) || c >= 0x80)); }
typedef struct { CItem *v; int n, cap; char **seen; int nseen, capseen; } CList;
typedef struct { char name[64]; uint64_t addr, size; } MOwner;
typedef struct { char *s; size_t n, cap; } Str;
static inline int has_sel(Doc *d) { return d->cur != d->anchor; }
typedef struct { const char *label; int tag, on; } MItem;
extern App G;
void msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void str_catn(Str *b, const char *s, size_t n);
void str_cat(Str *b, const char *s);
void str_q(Str *b, const char *s);
Doc *app_doc(void);
void app_off_xy(Doc *d, uint64_t off, double *x, double *y);
void app_layout(void);
void pane_unpark(int p);
void pane_set_doc(int p, Doc *d);
void pane_focus(int p);
void split_toggle(void);
int64_t app_line_to_row(Doc *d, int64_t L);
void switch_doc(int i);
void apply_edits(Doc *d, const uint64_t *ea, const uint64_t *eb, const char *const *txt, int n);
void apply_lsp_edits(LspEdit *e, int n, int utf8, int *files, int *places, int *opened);
void word_under_cursor(Doc *d, char *out, size_t cap);
int pop_menu(const MItem *m, int n, double x, double y);
RunCfg *rc_cur(void);
int doc_alive(Doc *d);
void app_insert_text(const char *s);
void comp_close(void);
extern Problem *PALL, *PTMP;
extern int NPALL, CAPPALL, NPTMP, CAPPTMP;
void prob_collect(void);
const Diag *prob_diag(const Problem *p);
int prob_fresh(const Problem *p);
void app_prob_fix_title(const Problem *p, char *out, size_t cap);
void prob_drop_fixed(const char *path, int all, int line);
void qf_close(void);
int qf_row(const char *title, const char *why, int kind);
void qf_open_at(Doc *d, int64_t L, double x, double y);
void qf_apply(int i);
void quick_fix(void);
void app_menu(int tag);
void open_text_doc(const char *title, const char *text, size_t n);
int asm_lang_ok(Doc *d);
void asm_forget(Doc *d);
void asm_swap(Doc *o, Doc *n);
void asm_poll(void);
void asm_show(Doc *d);
int asm_word(Doc *d, uint64_t off, char *w, size_t cap, uint64_t *at);
int asm_menu(Doc *d, double x, double y);
int flag_token(Doc *d, uint64_t off, char *out, size_t cap, uint64_t *fa);
const ApiEnt *ref_c(int i);
void ref_open(int kind, Doc *from);
void ref_man(const ApiEnt *e);
void ref_query_set(Doc *d, const char *q);
void ref_flag_page(int i);
void man_sdk_init(void);
void compare_clip(Doc *d);
void compare_files(Doc *a, const char *path);
void commit_open(int i);
void compare_refs(const char *a, const char *b);
void git_branch_pick(int bi);
void diff_hot(int arg);
void diff_go(int dir, int from);
const char *build_dir(const char *path);
void build_mkdir(const char *path);
int literal_at(Doc *d, uint64_t p, uint64_t *a, uint64_t *b);
void analyze_on_save(Doc *d);
Doc *page_show(const char *title, const char *text, size_t n);
void page_link(Doc *d, int line, const char *act);
const char *page_link_at(Doc *d, int64_t line);
int page_click(Doc *d, uint64_t off);
void page_forget(Doc *d);
void page_note_doc(void);
void coverage_wrap(Str *cmd);
void coverage_after_run(void);
void refs_find(Doc *d, int callers);
void refs_filter(void);
void refs_go(int i);
void format_code(Doc *d);
void line_move(Doc *d, int down);
void line_duplicate(Doc *d);
void line_delete(Doc *d);
void stack_usage(Doc *d);
void coverage_run(Doc *d);
void ref_rule_page(int i);
extern MemInfo MI;
void msg(const char *fmt, ...);
extern uint64_t PROB_GEN, PROB_SIG;
void ensure_visible(Doc *d);
void ed_replace_sel(Doc *d, const char *s, size_t n, int kind);
const char *indent_unit(Doc *d, int *n);
int semi_lang(Doc *d);
int stmt_start(Doc *d, uint64_t a);
int rest_blank(Doc *d, uint64_t b);
void mc_clear(Doc *d);
void mc_add(Doc *d, uint64_t c, uint64_t a);
extern SNT SN;
void snip_end(void);
void snip_adjust_insert(Doc *d, uint64_t p, uint64_t n);
void snip_adjust_delete(Doc *d, uint64_t a, uint64_t b);
int snip_tab(Doc *d, int back);
void update_title(void);
int find_doc(const char *path);
Doc *open_doc(const char *path, int activate);
int save_doc(Doc *d);
extern CfgSet *CSS;
extern int NCS, CAPCS;
void rc_key(char *out, size_t cap);
CfgSet *cs_find(const char *key, int create);
CfgSet *cs_cur(int create);
void app_cfg_label(char *out, size_t cap);
void runcfg_json(JBuf *b);
void runcfg_load(JVal *o);
void cfg_menu(double x, double y);
void cfg_field_store(void);
void cfg_open(void);
int flag_has(const char *s, const char *f, size_t *at, size_t *len);
void flag_drop(char *s, size_t at, size_t len);
void cfg_act(int arg);
void rc_path(const char *in, char *out, size_t cap, const char *base);
void rc_apply(RunCfg *rc, Str *cmd, char *cwd, size_t cap, int dbg);
void ov_open(int mode);
void ov_changed(void);
void ov_commit(int shift);
uint64_t ident_start(Doc *d, uint64_t off);
int comp_score(const char *cand, const char *pre, int pn);
CItem *clist_add(CList *l, const char *label, const char *insert, const char *detail, int kind, int score, int lsp);
int citem_cmp(const void *a, const void *b);
void comp_trigger(int manual);
void on_sig(void *ctx, const char *label, int a, int b);
void sig_request(Doc *d);
void comp_after_insert(Doc *d, const char *s);
void comp_accept(int i);
int comp_command(int id);
void prob_code(Problem *p);
void prob_init(Problem *p);
int frame_parse(const char *line, Problem *p);
int parse_compile(const char *line, Problem *p);
void prob_parse(const char *s, int src, const char *cwd, Problem **arr, int *n, int *cap);
void prob_fixits(void);
uint64_t pkey(const char *a, const char *b, int line);
int pset_has(uint64_t k);
void pset_toggle(uint64_t k);
int prob_pass(const Problem *p);
int prob_open(const Problem *p);
int app_prob_rows(const PRow **rows);
void goto_path_line(const char *path, int line, int col);
void prob_goto(const Problem *p);
int app_prob_fixable(const Problem *p);
void prob_fix(int pi);
int fix_all(void);
int prob_row(int r, const PRow **out);
void prob_toggle(int r);
void prob_click(int r);
void prob_menu(double x, double y);
int analyzable(const char *p);
void analyze(int project);
void rules_menu(double x, double y);
void analyze_take(void);
int git_conflict(const GitFile *f);
int app_git_rows(const int **fi, const char **st, int *nst);
void git_dir_sync(void);
void git_show(int toggle);
void git_do(int kind, const char *a, const char *b);
void git_after(void);
void git_toggle_stage(int row);
void git_open_row(int row);
void git_diff_row(int row);
int git_btn_xy(int arg, double *x, double *y);
void git_branch_menu(double x, double y);
void git_panel_menu(double x, double y);
void git_button(int arg);
void git_ask_done(void);
void git_amend_toggle(void);
void git_push_dialog(void);
void git_update(void);
void git_unstash_menu(double x, double y);
int git_rel(const Doc *d, char *rel, size_t cap);
void git_blame_toggle(Doc *d);
void git_blame_sync(void);
double git_blame_w(const Doc *d);
void git_blame_click(const Doc *d, int64_t L);
int git_change_at(const Doc *d, int64_t L);
char *git_out(const char *a, const char *rev, const char *rel, size_t *n);
Hot *hot_at(double x, double y);
void hot_activate(int id, int arg);
void va_open(DVar *v, int direct);
int fix_items(Doc *d, int64_t L, MItem *m, char (*lab)[160]);
int fix_pick(int a);
void reload_doc(Doc *d);
void app_save_session(void);
extern uint8_t *MPREV;
extern int64_t MPREV_LEN;
extern uint64_t MPREV_ADDR;
extern MOwner MOWN[32];
extern int NMOWN, MOWN_GEN;
void mem_open(const char *expr);
void mem_owners(void);
void mem_refresh(void);
void mem_more(void);
int64_t mem_hit(double x, double y);
void mem_col_use(int c);
void mem_col_menu(int c, double x, double y);
void mem_write_cmd(const char *text);
extern uint64_t hover_gen;
void mx_reset(void);
void mx_stop(void);
void mx_quick(uint64_t a, char *out, size_t cap);
void mx_where_heap(void *ctx, char *out);
void on_mx_lookup(void *ctx, int ok, JVal *body, const char *m);
void app_mem_where(uint64_t a);
void hov_start(const char *expr);
void hov_open(void);
void mx_nav(int dir);
void mx_find_go(int dir);
void mx_snap(int take);
int blk_cmp(const void *a, const void *b);
void mx_heap_load(void);
void mx_mark_add(const char *name);
void mx_more_menu(double x, double y);
int mx_ptr_at(uint64_t a, uint64_t *v);
void mem_menu(double x, double y);
void app_post_wakeup(void);
extern int WD_ON, WD_TICK, HK_ACTIVE, GW_PENDING;
extern dispatch_source_t HK_T, GW[3];
void git_watch_sync(void);
void mem_cols_default(void);
