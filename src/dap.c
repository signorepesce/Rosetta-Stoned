#include "dap.h"
#include "rpc.h"
#include "runner.h"
#include "reap.h"
#include <limits.h>
#include <stdarg.h>
#include <dispatch/dispatch.h>
extern void app_post_wakeup(void);
typedef struct { int64_t seq; DapCb cb; void *ctx; } Pending;
#define MAX_PENDING 512
#define MAX_KIDS 4000
static struct {
    Rpc *rpc;
    int64_t seq;
    int state, active, launched;
    int64_t thread;
    DThread th[64];
    int nth;
    Pending pend[MAX_PENDING];
    int npend;
    DFrame *frames;
    int nframes, sel;
    DVar *scopes;
    int nscopes;
    DWatch *watches;
    int nwatch, capwatch;
    char *prog, *cwd;
    DBpFile *bps;
    int nbps;
    int loc_new;
    char loc_file[PATH_MAX];
    int loc_line, loc_col;
    uint64_t gen;
    char **prev_names, **prev_vals;
    int nprev;
    int stack_pending;
    char crash[256], note[512];
    int note_new;
    struct { char *expr, *context; DapCb cb; void *ctx; } deferred[64];
    int ndeferred;
    struct { char *expr; int count; } views[64];
    int nviews;
    int pid, stops, stop_wp, msl, last_step, scopes_serial;
    struct { int id; char name[96]; } wpn[16];
    int nwpn;
} D;
int dap_pid(void) { return D.active ? D.pid : 0; }
int dap_stops(void) { return D.stops; }
int dap_scopes_serial(void) { return D.scopes_serial; }
int dap_last_step(void) { return D.last_step; }
int dap_stop_wp(void) { return D.stop_wp; }
const char *dap_program(void) { return D.prog ? D.prog : ""; }
void dap_set_msl(int on) { D.msl = on; }
void dap_wp_name(int id, const char *name) {
    int k = 0;
    while (k < D.nwpn && D.wpn[k].id != id) k++;
    if (k == D.nwpn) { if (D.nwpn >= 16) return; D.nwpn++; }
    D.wpn[k].id = id;
    snprintf(D.wpn[k].name, sizeof(D.wpn[k].name), "%s", name ? name : "");
}
static char *dupn(const char *s) { return s ? xstrdup(s) : NULL; }
static void var_free(DVar *v) {
    DVar **all = NULL;
    size_t n = 0, cap = 0, done = 0;
    PAP_GROW(all, cap, 1);
    all[n++] = v;
    while (done < n) {
        DVar *x = all[done++];
        free(x->name); free(x->value); free(x->type); free(x->eval); free(x->memref);
        PAP_GROW(all, cap, n + (size_t)x->nkids);
        for (int i = 0; i < x->nkids; i++) all[n++] = &x->kids[i];
    }
    while (n) free(all[--n]->kids);
    free(all);
    memset(v, 0, sizeof(*v));
}
static void frames_free(void) {
    for (int i = 0; i < D.nframes; i++) { free(D.frames[i].name); free(D.frames[i].path); }
    free(D.frames);
    D.frames = NULL;
    D.nframes = 0;
}
static void scopes_free(void) {
    for (int i = 0; i < D.nscopes; i++) var_free(&D.scopes[i]);
    free(D.scopes);
    D.scopes = NULL;
    D.nscopes = 0;
}
static int64_t send_req(const char *command, const char *args_json, DapCb cb, void *ctx) {
    if (!D.rpc) return -1;
    int64_t seq = ++D.seq;
    JBuf b = { 0 };
    jb_raw(&b, "{\"seq\":");
    jb_int(&b, seq);
    jb_raw(&b, ",\"type\":\"request\",\"command\":");
    jb_str(&b, command);
    if (args_json) { jb_raw(&b, ",\"arguments\":"); jb_raw(&b, args_json); }
    jb_raw(&b, "}");
    rpc_send(D.rpc, b.s, b.n);
    jb_free(&b);
    if (D.npend < MAX_PENDING) D.pend[D.npend++] = (Pending){ seq, cb, ctx };
    return seq;
}
static void bump(void) { D.gen++; }
static const char *prev_value(const char *name) {
    for (int i = 0; i < D.nprev; i++) if (!strcmp(D.prev_names[i], name)) return D.prev_vals[i];
    return NULL;
}
static void remember_locals(void) {
    for (int i = 0; i < D.nprev; i++) { free(D.prev_names[i]); free(D.prev_vals[i]); }
    free(D.prev_names); free(D.prev_vals);
    D.prev_names = D.prev_vals = NULL;
    D.nprev = 0;
    if (!D.nscopes) return;
    DVar *loc = &D.scopes[0];
    D.prev_names = xcalloc((size_t)loc->nkids + 1, sizeof(char *));
    D.prev_vals = xcalloc((size_t)loc->nkids + 1, sizeof(char *));
    for (int i = 0; i < loc->nkids; i++) {
        if (!loc->kids[i].name || !loc->kids[i].value) continue;
        D.prev_names[D.nprev] = xstrdup(loc->kids[i].name);
        D.prev_vals[D.nprev] = xstrdup(loc->kids[i].value);
        D.nprev++;
    }
}
int dap_var_live(const DVar *v) {
    for (int i = 0; i < D.nscopes; i++) {
        const DVar *stack[256];
        int sp = 0;
        stack[sp++] = &D.scopes[i];
        while (sp) {
            const DVar *x = stack[--sp];
            if (x == v) return 1;
            for (int k = 0; k < x->nkids && sp < 256; k++) stack[sp++] = &x->kids[k];
        }
    }
    for (int i = 0; i < D.nwatch; i++) {
        const DVar *stack[256];
        int sp = 0;
        stack[sp++] = &D.watches[i].root;
        while (sp) {
            const DVar *x = stack[--sp];
            if (x == v) return 1;
            for (int k = 0; k < x->nkids && sp < 256; k++) stack[sp++] = &x->kids[k];
        }
    }
    return 0;
}
static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(D.note, sizeof(D.note), fmt, ap);
    va_end(ap);
    D.note_new = 1;
}
const char *dap_take_note(void) {
    if (!D.note_new) return NULL;
    D.note_new = 0;
    return D.note;
}
static void apply_views(DVar *v);
static void fetch_vars(DVar *v);
static void on_variables(void *ctx, int ok, JVal *body, const char *msg) {
    (void)msg;
    DVar *v = ctx;
    int live = dap_var_live(v);
    if (!live) return;
    v->loading = 0;
    if (!ok || !body) return;
    JVal *arr = jget(body, "variables");
    int n = (int)PAP_MIN(jlen(arr), (size_t)MAX_KIDS);
    DVar *old = v->kids;
    int nold = v->nkids;
    v->kids = xcalloc((size_t)(n ? n : 1), sizeof(DVar));
    v->nkids = n;
    int is_locals = D.nscopes && v == &D.scopes[0];
    for (int i = 0; i < n; i++) {
        JVal *x = jat(arr, (size_t)i);
        DVar *k = &v->kids[i];
        k->name = dupn(jstr(x, "name", ""));
        k->value = dupn(jstr(x, "value", ""));
        k->type = dupn(jstr(x, "type", NULL));
        k->eval = dupn(jstr(x, "evaluateName", NULL));
        k->memref = dupn(jstr(x, "memoryReference", NULL));
        k->ref = (int64_t)jnum(x, "variablesReference", 0);
        k->indexed = (int64_t)jnum(x, "indexedVariables", 0);
        if (is_locals) {
            const char *pv = prev_value(k->name);
            k->changed = pv && strcmp(pv, k->value) != 0;
        }
        for (int q = 0; q < nold; q++) {
            if (!old[q].name || strcmp(old[q].name, k->name)) continue;
            if (!is_locals) k->changed = old[q].value && strcmp(old[q].value, k->value) != 0;
            if (old[q].expanded && k->ref > 0) k->expanded = 1;
            break;
        }
    }
    for (int i = 0; i < nold; i++) var_free(&old[i]);
    free(old);
    for (int i = 0; i < n; i++) if (v->kids[i].expanded) fetch_vars(&v->kids[i]);
    apply_views(v);
    bump();
    app_post_wakeup();
}
static void fetch_vars(DVar *v) {
    if (v->ref <= 0 || v->loading) return;
    v->loading = 1;
    char a[64];
    snprintf(a, sizeof(a), "{\"variablesReference\":%lld}", (long long)v->ref);
    send_req("variables", a, on_variables, v);
}
static const char *var_expr(const DVar *v) { return v->eval && *v->eval ? v->eval : v->name; }
static void on_view(void *ctx, int ok, JVal *body, const char *msg) {
    (void)msg;
    DVar *v = ctx;
    if (!dap_var_live(v)) return;
    v->loading = 0;
    int64_t ref = ok && body ? (int64_t)jnum(body, "variablesReference", 0) : 0;
    if (ref <= 0) { free(v->value); v->value = dupn(ok ? "(no elements)" : (msg ? msg : "cannot view as array")); bump(); app_post_wakeup(); return; }
    for (int i = 0; i < v->nkids; i++) var_free(&v->kids[i]);
    free(v->kids);
    v->kids = NULL;
    v->nkids = 0;
    v->ref = ref;
    free(v->type);
    v->type = dupn(jstr(body, "type", NULL));
    v->expanded = 1;
    fetch_vars(v);
    bump();
    app_post_wakeup();
}
int dap_view_as_array(DVar *v, int count) {
    if (!D.active || D.state != RS_PAUSED || !v || !dap_var_live(v) || !v->type || count < 1) return 0;
    if (count > MAX_KIDS) count = MAX_KIDS;
    char elem[256];
    snprintf(elem, sizeof(elem), "%s", v->type);
    char *br = strchr(elem, '[');
    size_t n = strlen(elem);
    if (br) *br = 0;
    else if (n && elem[n - 1] == '*') elem[n - 1] = 0;
    else return 0;
    n = strlen(elem);
    while (n && elem[n - 1] == ' ') elem[--n] = 0;
    if (!n) return 0;
    const char *ex = var_expr(v);
    char expr[1024];
    snprintf(expr, sizeof(expr), "*(%s (*)[%d])(%s)", elem, count, ex);
    int k = 0;
    while (k < D.nviews && strcmp(D.views[k].expr, ex)) k++;
    if (k == D.nviews && D.nviews < (int)(sizeof(D.views) / sizeof(D.views[0]))) D.views[D.nviews++].expr = xstrdup(ex);
    if (k < D.nviews) D.views[k].count = count;
    v->loading = 1;
    dap_evaluate(expr, "watch", on_view, v);
    return 1;
}
static void apply_views(DVar *v) {
    for (int i = 0; i < v->nkids; i++)
        for (int k = 0; k < D.nviews; k++)
            if (!strcmp(var_expr(&v->kids[i]), D.views[k].expr)) dap_view_as_array(&v->kids[i], D.views[k].count);
}
void dap_toggle(DVar *v) {
    if (!v || v->ref <= 0) return;
    v->expanded = !v->expanded;
    if (v->expanded && !v->nkids) fetch_vars(v);
    bump();
}
static void on_scopes(void *ctx, int ok, JVal *body, const char *msg) {
    (void)ctx; (void)msg;
    if (!ok || !body) return;
    remember_locals();
    scopes_free();
    D.scopes_serial++;
    JVal *arr = jget(body, "scopes");
    D.nscopes = (int)jlen(arr);
    D.scopes = xcalloc((size_t)(D.nscopes ? D.nscopes : 1), sizeof(DVar));
    for (int i = 0; i < D.nscopes; i++) {
        JVal *s = jat(arr, (size_t)i);
        D.scopes[i].name = dupn(jstr(s, "name", "Scope"));
        D.scopes[i].ref = (int64_t)jnum(s, "variablesReference", 0);
        D.scopes[i].expanded = i == 0;
        if (i == 0) fetch_vars(&D.scopes[i]);
    }
    bump();
    app_post_wakeup();
}
static void on_watch(void *ctx, int ok, JVal *body, const char *msg) {
    intptr_t i = (intptr_t)ctx;
    if (i < 0 || i >= D.nwatch) return;
    DWatch *w = &D.watches[i];
    char *old = w->value;
    w->value = xstrdup(ok ? jstr(body, "result", "") : (msg ? msg : "error"));
    w->changed = old && strcmp(old, w->value) != 0;
    free(old);
    free(w->type);
    w->type = dupn(ok ? jstr(body, "type", NULL) : NULL);
    free(w->memref);
    w->memref = dupn(ok ? jstr(body, "memoryReference", NULL) : NULL);
    w->ref = ok ? (int64_t)jnum(body, "variablesReference", 0) : 0;
    w->error = !ok;
    DVar *r = &w->root;
    free(r->value);
    r->value = xstrdup(w->value);
    free(r->type);
    r->type = dupn(w->type);
    free(r->memref);
    r->memref = dupn(w->memref);
    r->changed = w->changed;
    r->ref = w->ref;
    if (!r->name) r->name = xstrdup(w->expr);
    char ex[1024];
    snprintf(ex, sizeof(ex), "%s", w->expr);
    char *comma = strchr(ex, ',');
    int cnt = comma ? atoi(comma + 1) : 0;
    if (comma) *comma = 0;
    free(r->eval);
    r->eval = xstrdup(ex);
    if (!ok) { for (int k = 0; k < r->nkids; k++) var_free(&r->kids[k]); free(r->kids); r->kids = NULL; r->nkids = 0; }
    else if (cnt > 0) { r->expanded = 1; dap_view_as_array(r, cnt); }
    else if (r->expanded && r->ref > 0) fetch_vars(r);
    bump();
    app_post_wakeup();
}
static int64_t frame_id(void) {
    return (D.sel >= 0 && D.sel < D.nframes) ? D.frames[D.sel].id : -1;
}
static void eval_watches(void) {
    for (int i = 0; i < D.nwatch; i++) {
        char expr[1024];
        snprintf(expr, sizeof(expr), "%s", D.watches[i].expr);
        char *comma = strchr(expr, ',');
        if (comma) *comma = 0;
        dap_evaluate(expr, "watch", on_watch, (void *)(intptr_t)i);
    }
}
DWatch *dap_watches(int *n) { *n = D.nwatch; return D.watches; }
void dap_refresh_watches(void) {
    if (D.active && D.state == RS_PAUSED) eval_watches();
}
void dap_watch_add(const char *expr) {
    for (int i = 0; i < D.nwatch; i++) if (!strcmp(D.watches[i].expr, expr)) return;
    DWatch *old = D.watches;
    PAP_GROW(D.watches, D.capwatch, D.nwatch + 1);
    if (old != D.watches) for (int i = 0; i < D.nwatch; i++) D.watches[i].root.loading = 0;
    memset(&D.watches[D.nwatch], 0, sizeof(DWatch));
    D.watches[D.nwatch].expr = xstrdup(expr);
    D.nwatch++;
    if (D.active && D.state == RS_PAUSED) eval_watches();
    bump();
}
void dap_watch_set_expr(int i, const char *expr) {
    if (i < 0 || i >= D.nwatch || !expr || !*expr) return;
    DWatch *w = &D.watches[i];
    free(w->expr);
    w->expr = xstrdup(expr);
    var_free(&w->root);
    free(w->value);
    w->value = NULL;
    if (D.active && D.state == RS_PAUSED) eval_watches();
    bump();
}
int dap_wp_id(const char *r) {
    for (const char *h = strstr(r, "Watchpoint "); h; h = strstr(h + 1, "Watchpoint ")) if (h[11] >= '0' && h[11] <= '9') return atoi(h + 11);
    return 0;
}
static void on_wpset(void *ctx, int ok, JVal *body, const char *msg) {
    intptr_t i = (intptr_t)ctx;
    if (i < 0 || i >= D.nwatch) return;
    DWatch *w = &D.watches[i];
    w->wp_busy = 0;
    const char *r = ok ? jstr(body, "result", "") : (msg ? msg : "error");
    int id = dap_wp_id(r);
    if (ok && id && strstr(r, "created")) {
        w->wp = 1;
        w->wp_id = id;
        note("Watchpoint %d set — the program stops when “%s” changes", w->wp_id, w->expr);
    } else note("Could not set a watchpoint on “%s”: %.300s", w->expr, r);
    bump();
    app_post_wakeup();
}
static void on_wpsize(void *ctx, int ok, JVal *body, const char *msg) {
    intptr_t i = (intptr_t)ctx;
    if (i < 0 || i >= D.nwatch) return;
    DWatch *w = &D.watches[i];
    long n = ok ? strtol(jstr(body, "result", "0"), NULL, 0) : 0;
    if (n <= 0) { w->wp_busy = 0; note("“%s” has no address to watch%s%s", w->expr, msg ? ": " : "", msg ? msg : ""); bump(); app_post_wakeup(); return; }
    char ex[1024], cmd[1200];
    snprintf(ex, sizeof(ex), "%s", w->expr);
    char *comma = strchr(ex, ',');
    if (comma) *comma = 0;
    snprintf(cmd, sizeof(cmd), "`watchpoint set expression -w write -s %ld -- &(%s)", n > 8 ? 8 : n, ex);
    dap_evaluate(cmd, "repl", on_wpset, ctx);
}
int dap_watch_wp(int i, int on) {
    if (i < 0 || i >= D.nwatch || !D.active || D.state != RS_PAUSED) return 0;
    DWatch *w = &D.watches[i];
    if (!on) {
        if (w->wp) {
            char cmd[64];
            snprintf(cmd, sizeof(cmd), "`watchpoint delete %d", w->wp_id);
            dap_evaluate(cmd, "repl", NULL, NULL);
        }
        w->wp = 0;
        note("Watchpoint on “%s” removed", w->expr);
        bump();
        return 1;
    }
    if (w->wp || w->wp_busy) return 1;
    w->wp_busy = 1;
    char ex[1024], q[1100];
    snprintf(ex, sizeof(ex), "%s", w->expr);
    char *comma = strchr(ex, ',');
    if (comma) *comma = 0;
    snprintf(q, sizeof(q), "sizeof(%s)", ex);
    dap_evaluate(q, "watch", on_wpsize, (void *)(intptr_t)i);
    return 1;
}
void dap_watch_remove(int i) {
    if (i < 0 || i >= D.nwatch) return;
    DWatch *w = &D.watches[i];
    if (w->wp) dap_watch_wp(i, 0);
    var_free(&w->root);
    free(w->expr); free(w->value); free(w->type); free(w->memref);
    memmove(D.watches + i, D.watches + i + 1, (size_t)(D.nwatch - i - 1) * sizeof(DWatch));
    D.nwatch--;
    for (int k = 0; k < D.nwatch; k++) D.watches[k].root.loading = 0;
    bump();
}
static void select_frame_internal(int i) {
    if (i < 0 || i >= D.nframes) return;
    D.sel = i;
    char a[64];
    snprintf(a, sizeof(a), "{\"frameId\":%lld}", (long long)D.frames[i].id);
    send_req("scopes", a, on_scopes, NULL);
    if (D.frames[i].path) {
        snprintf(D.loc_file, sizeof(D.loc_file), "%s", D.frames[i].path);
        D.loc_line = D.frames[i].line;
        D.loc_col = D.frames[i].col > 0 ? D.frames[i].col - 1 : -1;
        D.loc_new = 1;
    }
    eval_watches();
    bump();
}
void dap_select_frame(int i) { if (D.state == RS_PAUSED) select_frame_internal(i); }
static void flush_deferred(void) {
    int n = D.ndeferred;
    D.ndeferred = 0;
    for (int i = 0; i < n; i++) {
        dap_evaluate(D.deferred[i].expr, D.deferred[i].context, D.deferred[i].cb, D.deferred[i].ctx);
        free(D.deferred[i].expr);
        free(D.deferred[i].context);
    }
}
static void on_stack(void *ctx, int ok, JVal *body, const char *msg) {
    (void)ctx; (void)msg;
    D.stack_pending = 0;
    if (!ok || !body) { flush_deferred(); return; }
    frames_free();
    JVal *arr = jget(body, "stackFrames");
    D.nframes = (int)jlen(arr);
    D.frames = xcalloc((size_t)(D.nframes ? D.nframes : 1), sizeof(DFrame));
    int first_src = -1;
    for (int i = 0; i < D.nframes; i++) {
        JVal *f = jat(arr, (size_t)i);
        D.frames[i].name = dupn(jstr(f, "name", "?"));
        D.frames[i].path = dupn(jstr(jget(f, "source"), "path", NULL));
        D.frames[i].line = (int)jnum(f, "line", 0);
        D.frames[i].col = (int)jnum(f, "column", 0);
        D.frames[i].id = (int64_t)jnum(f, "id", 0);
        if (first_src < 0 && D.frames[i].path && D.frames[i].line > 0) first_src = i;
    }
    select_frame_internal(first_src >= 0 ? first_src : 0);
    flush_deferred();
    app_post_wakeup();
}
static void stack_req(void) {
    char a[96];
    snprintf(a, sizeof(a), "{\"threadId\":%lld,\"startFrame\":0,\"levels\":64}", (long long)D.thread);
    D.stack_pending = 1;
    send_req("stackTrace", a, on_stack, NULL);
}
static void on_threads(void *ctx, int ok, JVal *body, const char *msg) {
    (void)ctx; (void)msg;
    if (!ok || !body) return;
    JVal *arr = jget(body, "threads");
    D.nth = (int)PAP_MIN(jlen(arr), PAP_COUNTOF(D.th));
    for (int i = 0; i < D.nth; i++) {
        JVal *t = jat(arr, (size_t)i);
        D.th[i].id = (int64_t)jnum(t, "id", 0);
        snprintf(D.th[i].name, sizeof(D.th[i].name), "%s", jstr(t, "name", "?"));
    }
    bump();
}
int dap_threads(const DThread **out) { *out = D.th; return D.state == RS_PAUSED ? D.nth : 0; }
int64_t dap_thread(void) { return D.thread; }
void dap_select_thread(int64_t id) {
    if (D.state != RS_PAUSED || id == D.thread) return;
    D.thread = id;
    stack_req();
    bump();
}
static void send_breakpoints_for(const DBpFile *f) {
    JBuf b = { 0 };
    jb_raw(&b, "{\"source\":{\"path\":");
    jb_str(&b, f->path);
    jb_raw(&b, "},\"breakpoints\":[");
    for (int i = 0; i < f->n; i++) {
        if (i) jb_raw(&b, ",");
        jb_raw(&b, "{\"line\":");
        jb_int(&b, f->lines[i] + 1);
        const char *c = f->conds ? f->conds[i] : NULL;
        if (c && *c) {
            if (!strncmp(c, "log:", 4)) { jb_raw(&b, ",\"logMessage\":"); jb_str(&b, c + 4); }
            else if (!strncmp(c, "hit:", 4)) { jb_raw(&b, ",\"hitCondition\":"); jb_str(&b, c + 4); }
            else { jb_raw(&b, ",\"condition\":"); jb_str(&b, c); }
        }
        jb_raw(&b, "}");
    }
    jb_raw(&b, "]}");
    send_req("setBreakpoints", b.s, NULL, NULL);
    jb_free(&b);
}
void dap_set_breakpoints(const DBpFile *f) {
    if (D.active && D.launched) send_breakpoints_for(f);
}
static char LA[3][1024];
void dap_set_launch(const char *args, const char *env, const char *input) {
    snprintf(LA[0], sizeof(LA[0]), "%s", args ? args : "");
    snprintf(LA[1], sizeof(LA[1]), "%s", env ? env : "");
    snprintf(LA[2], sizeof(LA[2]), "%s", input ? input : "");
}
static void jb_words(JBuf *b, const char *s) {
    char w[1024];
    int first = 1;
    jb_raw(b, "[");
    while (*s) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        size_t k = 0;
        char q = 0;
        for (; *s && (q || (*s != ' ' && *s != '\t')); s++) {
            if (q && *s == q) { q = 0; continue; }
            if (!q && (*s == '"' || *s == '\'')) { q = *s; continue; }
            if (*s == '\\' && s[1] && q != '\'') s++;
            if (k + 1 < sizeof(w)) w[k++] = *s;
        }
        w[k] = 0;
        if (!first) jb_raw(b, ",");
        first = 0;
        jb_str(b, w);
    }
    jb_raw(b, "]");
}
static void on_initialize(void *ctx, int ok, JVal *body, const char *msg) {
    (void)ctx; (void)body;
    if (!ok) { con_printf("[debugger] initialize failed: %s\n", msg ? msg : "?"); dap_stop(); return; }
    JBuf b = { 0 };
    jb_raw(&b, "{\"program\":");
    jb_str(&b, D.prog);
    jb_raw(&b, ",\"cwd\":");
    jb_str(&b, D.cwd);
    jb_raw(&b, ",\"stopOnEntry\":false");
    if (LA[0][0]) { jb_raw(&b, ",\"args\":"); jb_words(&b, LA[0]); }
    char ev[1200];
    snprintf(ev, sizeof(ev), "%s%s %s", reap_mark(), D.msl ? " MallocStackLogging=1" : "", LA[1]);
    jb_raw(&b, ",\"env\":");
    jb_words(&b, ev);
    char tty[128], cmd[1200];
    jb_raw(&b, ",\"preRunCommands\":[\"settings set target.process.disable-memory-cache true\"");
    if (run_pty_open(tty, sizeof(tty)) == 0) {
        static const char *const k[] = { "input", "output", "error" };
        for (int i = 0; i < 3; i++) {
            snprintf(cmd, sizeof(cmd), "settings set target.%s-path \"%s\"", k[i], !i && LA[2][0] ? LA[2] : tty);
            jb_raw(&b, ",");
            jb_str(&b, cmd);
        }
    }
    jb_raw(&b, "]");
    jb_raw(&b, "}");
    send_req("launch", b.s, NULL, NULL);
    jb_free(&b);
}
static void pty_done(void *ctx) { (void)ctx; if (!D.active) run_pty_close(); }
static void on_event(JVal *m) {
    const char *ev = jstr(m, "event", "");
    JVal *body = jget(m, "body");
    if (getenv("PAP_TRACE_DAP")) fprintf(stderr, "[dap %.0f] event %s %s\n", now_ms(), ev, jstr(body, "reason", ""));
    if (!strcmp(ev, "initialized")) {
        D.launched = 1;
        for (int i = 0; i < D.nbps; i++) send_breakpoints_for(&D.bps[i]);
        send_req("setExceptionBreakpoints", "{\"filters\":[]}", NULL, NULL);
        send_req("configurationDone", "{}", NULL, NULL);
    } else if (!strcmp(ev, "stopped")) {
        D.state = RS_PAUSED;
        D.stops++;
        D.stop_wp = 0;
        D.thread = (int64_t)jnum(body, "threadId", (double)D.thread);
        const char *reason = jstr(body, "reason", "");
        const char *desc = jstr(body, "description", NULL);
        int crash = !strcmp(reason, "exception") || !strcmp(reason, "signal");
        int wph = strstr(reason, "watchpoint") || !strcmp(reason, "data breakpoint") || (desc && strstr(desc, "watchpoint"));
        if (wph) {
            int id = desc && strstr(desc, "watchpoint ") ? atoi(strstr(desc, "watchpoint ") + 11) : 0;
            const char *ex = "a watched value";
            for (int i = 0; i < D.nwpn; i++) if (D.wpn[i].id == id && D.wpn[i].name[0]) ex = D.wpn[i].name;
            for (int i = 0; i < D.nwatch; i++) if (D.watches[i].wp && D.watches[i].wp_id == id) ex = D.watches[i].expr;
            D.stop_wp = id;
            note("Watchpoint %d: “%s” changed — stopped right after the write", id, ex);
        }
        snprintf(D.crash, sizeof(D.crash), "%s", crash ? (desc ? desc : reason) : "");
        if (crash) con_note("\x1b[1;31m", "\n[Crashed: %s — stopped at the crashing line]\n", D.crash);
        else if (!wph && strcmp(reason, "breakpoint") && strcmp(reason, "step") && strcmp(reason, "pause"))
            con_printf("[debugger] stopped: %s\n", desc ? desc : reason);
        send_req("threads", "{}", on_threads, NULL);
        stack_req();
        bump();
    } else if (!strcmp(ev, "process")) {
        D.pid = (int)jnum(body, "systemProcessId", 0);
    } else if (!strcmp(ev, "continued")) {
        D.state = RS_RUNNING;
        bump();
    } else if (!strcmp(ev, "output")) {
        const char *cat = jstr(body, "category", "console");
        const char *out = jstr(body, "output", "");
        if (!strcmp(cat, "console") || !strcmp(cat, "important")) {
            if (!strstr(out, "settings set target.") && strncmp(out, "Running preRunCommands", 22)) lldb_printf("%s", out);
        } else if (strcmp(cat, "telemetry") && *out) {
            size_t n = strlen(out);
            char *t = xmalloc(n + 1);
            size_t k = 0;
            for (size_t i = 0; i < n; i++) if (out[i] != '\r') t[k++] = out[i];
            con_append(t, k);
            free(t);
        }
    } else if (!strcmp(ev, "exited")) {
        con_printf("[Process exited with code %d]\n", (int)jnum(body, "exitCode", 0));
    } else if (!strcmp(ev, "terminated")) {
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 400 * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, pty_done);
        send_req("disconnect", "{\"terminateDebuggee\":true}", NULL, NULL);
        D.state = RS_IDLE;
        D.active = 0;
        bump();
    }
}
void dap_pump(void) {
    if (!D.rpc) return;
    RpcMsg m;
    while (rpc_poll(D.rpc, &m)) {
        const char *type = jstr(m.msg, "type", "");
        if (!strcmp(type, "response")) {
            int64_t rs = (int64_t)jnum(m.msg, "request_seq", -1);
            for (int i = 0; i < D.npend; i++) {
                if (D.pend[i].seq != rs) continue;
                Pending p = D.pend[i];
                D.pend[i] = D.pend[--D.npend];
                if (p.cb) p.cb(p.ctx, jbool(m.msg, "success", 0), jget(m.msg, "body"), jstr(m.msg, "message", NULL));
                break;
            }
        } else if (!strcmp(type, "event")) {
            on_event(m.msg);
        }
        rpc_msg_free(&m);
    }
    if (!rpc_alive(D.rpc) || (!D.active && D.rpc)) {
        if (D.active) con_printf("[debugger] adapter exited\n");
        rpc_close(D.rpc);
        D.rpc = NULL;
        D.active = 0;
        D.state = RS_IDLE;
        D.npend = 0;
        frames_free();
        scopes_free();
        bump();
    }
}
int dap_available(const char *adapter) {
    char out[1024];
    return tool_resolve(adapter, out, sizeof(out));
}
int dap_start(char *const adapter[], const char *program, const char *cwd, const DBpFile *bps, int nbp, char *err, size_t errlen) {
    if (D.active) { snprintf(err, errlen, "a debug session is already running"); return -1; }
    Rpc *r = rpc_spawn(adapter, cwd, err, errlen);
    if (!r) return -1;
    free(D.prog); free(D.cwd);
    D.prog = xstrdup(program);
    D.cwd = xstrdup(cwd);
    D.pid = D.stops = D.stop_wp = D.nwpn = 0;
    D.last_step = -1;
    for (int i = 0; i < D.nbps; i++) {
        free(D.bps[i].path);
        free(D.bps[i].lines);
        if (D.bps[i].conds) { for (int k = 0; k < D.bps[i].n; k++) free(D.bps[i].conds[k]); free(D.bps[i].conds); }
    }
    free(D.bps);
    D.bps = xcalloc((size_t)(nbp ? nbp : 1), sizeof(DBpFile));
    D.nbps = nbp;
    for (int i = 0; i < nbp; i++) {
        D.bps[i].path = xstrdup(bps[i].path);
        int64_t *l = xmalloc(sizeof(int64_t) * (size_t)(bps[i].n ? bps[i].n : 1));
        memcpy(l, bps[i].lines, sizeof(int64_t) * (size_t)bps[i].n);
        D.bps[i].lines = l;
        D.bps[i].n = bps[i].n;
        if (bps[i].conds) {
            char **c = xcalloc((size_t)(bps[i].n ? bps[i].n : 1), sizeof(char *));
            for (int k = 0; k < bps[i].n; k++) c[k] = bps[i].conds[k] ? xstrdup(bps[i].conds[k]) : NULL;
            D.bps[i].conds = c;
        }
    }
    D.rpc = r;
    D.seq = 0;
    D.npend = 0;
    D.stack_pending = 0;
    D.ndeferred = 0;
    D.active = 1;
    D.launched = 0;
    D.state = RS_RUNNING;
    D.thread = 0;
    D.nth = 0;
    D.crash[0] = 0;
    for (int i = 0; i < D.nwatch; i++) { D.watches[i].wp = D.watches[i].wp_busy = 0; var_free(&D.watches[i].root); }
    D.sel = 0;
    D.loc_new = 0;
    frames_free();
    scopes_free();
    for (int i = 0; i < D.nwatch; i++) { free(D.watches[i].value); D.watches[i].value = NULL; }
    send_req("initialize",
             "{\"clientID\":\"rosetta-stoned\",\"clientName\":\"Rosetta Stoned\",\"adapterID\":\"lldb-dap\",\"linesStartAt1\":true,"
             "\"columnsStartAt1\":true,\"pathFormat\":\"path\",\"supportsMemoryReferences\":true,"
             "\"supportsVariableType\":true}",
             on_initialize, NULL);
    bump();
    return 0;
}
int dap_active(void) { return D.active; }
const char *dap_crash(void) { return D.crash; }
int dap_adapter_pid(void) { return D.rpc && rpc_alive(D.rpc) ? rpc_pid(D.rpc) : 0; }
int dap_state(void) { return D.active ? D.state : RS_IDLE; }
static void thread_req(const char *cmd) {
    char a[64];
    snprintf(a, sizeof(a), "{\"threadId\":%lld}", (long long)D.thread);
    send_req(cmd, a, NULL, NULL);
}
void dap_pause(void) { if (D.active && D.state == RS_RUNNING) thread_req("pause"); }
void dap_continue(void) {
    if (!D.active || D.state != RS_PAUSED) return;
    D.state = RS_RUNNING;
    D.last_step = -1;
    thread_req("continue");
    bump();
}
void dap_step(int kind) {
    if (!D.active || D.state != RS_PAUSED) return;
    static const char *cmds[] = { "next", "stepIn", "stepOut" };
    if (kind < 0 || kind > 2) return;
    D.state = RS_RUNNING;
    D.last_step = kind;
    thread_req(cmds[kind]);
    bump();
}
void dap_stop(void) {
    if (!D.rpc) return;
    send_req("disconnect", "{\"terminateDebuggee\":true}", NULL, NULL);
    D.active = 0;
    D.state = RS_IDLE;
    bump();
}
int dap_take_location(char *file, size_t cap, int *line, int *col) {
    if (!D.loc_new) return 0;
    D.loc_new = 0;
    snprintf(file, cap, "%s", D.loc_file);
    *line = D.loc_line;
    *col = D.loc_col;
    return 1;
}
void dap_evaluate(const char *expr, const char *context, DapCb cb, void *ctx) {
    if (!D.active) { if (cb) cb(ctx, 0, NULL, "no debug session"); return; }
    if (D.stack_pending && D.ndeferred < (int)PAP_COUNTOF(D.deferred)) {
        D.deferred[D.ndeferred].expr = xstrdup(expr);
        D.deferred[D.ndeferred].context = xstrdup(context);
        D.deferred[D.ndeferred].cb = cb;
        D.deferred[D.ndeferred].ctx = ctx;
        D.ndeferred++;
        return;
    }
    JBuf b = { 0 };
    jb_raw(&b, "{\"expression\":");
    jb_str(&b, expr);
    jb_raw(&b, ",\"context\":");
    jb_str(&b, context);
    int64_t fid = frame_id();
    if (fid >= 0) { jb_raw(&b, ",\"frameId\":"); jb_int(&b, fid); }
    jb_raw(&b, "}");
    send_req("evaluate", b.s, cb, ctx);
    jb_free(&b);
}
void dap_read_memory(const char *memref, int64_t offset, int64_t count, DapCb cb, void *ctx) {
    JBuf b = { 0 };
    jb_raw(&b, "{\"memoryReference\":");
    jb_str(&b, memref);
    jb_raw(&b, ",\"offset\":");
    jb_int(&b, offset);
    jb_raw(&b, ",\"count\":");
    jb_int(&b, count);
    jb_raw(&b, "}");
    send_req("readMemory", b.s, cb, ctx);
    jb_free(&b);
}
static void on_repl(void *ctx, int ok, JVal *body, const char *msg) {
    (void)ctx;
    const char *r = ok ? jstr(body, "result", "") : (msg ? msg : "error");
    if (*r) lldb_printf("%s%s%s\n", ok ? "" : "\x1b[31m", r, ok ? "" : "\x1b[0m");
    lldb_prompt();
}
void dap_repl(const char *line) {
    if (!D.active) { lldb_printf("No debug session — start one with Debug (⌘Y)\n"); lldb_prompt(); return; }
    dap_evaluate(line, "repl", on_repl, NULL);
}
int dap_frames(const DFrame **out) { *out = D.frames; return D.nframes; }
int dap_selected_frame(void) { return D.sel; }
DVar *dap_scopes(int *n) { *n = D.nscopes; return D.scopes; }
const char *dap_local(const char *name, int len, int *changed) {
    if (!D.nscopes) return NULL;
    DVar *loc = &D.scopes[0];
    for (int i = 0; i < loc->nkids; i++) {
        DVar *v = &loc->kids[i];
        if (v->name && (int)strlen(v->name) == len && !memcmp(v->name, name, (size_t)len)) {
            if (changed) *changed = v->changed;
            return v->value;
        }
    }
    return NULL;
}
