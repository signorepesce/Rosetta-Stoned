#include "lsp.h"
#include "rpc.h"
#include "lang.h"
#include "app.h"
#include <ctype.h>
#include <limits.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dispatch/dispatch.h>
#define MAX_SERVERS 16
#define MAX_OPEN 512
#define MAX_PEND 256
#define LSP_MAX_DOC (8u << 20)
typedef struct Server Server;
typedef void (*RespFn)(Server *s, void *ctx, int ok, JVal *result);
typedef struct { int64_t id; RespFn fn; void *cb; void *ctx; uint64_t token; } LPending;
typedef struct { Doc *d; int version; uint64_t sent_gen; int seen; double t_open; } OpenDoc;
struct Server {
    char key[PATH_MAX + 512];
    char name[64], root[PATH_MAX], err[256];
    int lang;
    Rpc *rpc;
    int ready, failed;
    int utf8;
    int can_rename;
    int64_t next_id;
    LPending pend[MAX_PEND];
    int npend;
    OpenDoc docs[MAX_OPEN];
    int ndocs;
    Doc *queued[MAX_OPEN];
    int nqueued;
};
typedef struct { char *path; Diag *d; int n; } DiagSet;
static Server *SV[MAX_SERVERS];
static int NSV;
static DiagSet *DS;
static int NDS, CAPDS;
static uint64_t GEN;
static int flush_scheduled;
static char LAST_ERR[512];
static int INCOMPLETE;
static void uri_of(const char *path, JBuf *b) {
    jb_raw(b, "\"file://");
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        if (isalnum(*p) || strchr("/-_.~", *p)) jb_rawn(b, (const char *)p, 1);
        else { char t[4]; snprintf(t, sizeof(t), "%%%02X", *p); jb_raw(b, t); }
    }
    jb_raw(b, "\"");
}
static void path_of_uri(const char *uri, char *out, size_t cap) {
    if (!strncmp(uri, "file://", 7)) uri += 7;
    size_t k = 0;
    for (const char *p = uri; *p && k + 1 < cap; p++) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char h[3] = { p[1], p[2], 0 };
            out[k++] = (char)strtol(h, NULL, 16);
            p += 2;
        } else out[k++] = *p;
    }
    out[k] = 0;
}
static const char *language_id(int lang) {
    const char *id = lang_get(lang)->id;
    if (!strcmp(id, "objc")) return "objective-c";
    if (!strcmp(id, "shell")) return "shellscript";
    return id;
}
static int line_bytes_to_units(Doc *d, int line, int bytes, int utf8) {
    if (utf8) return bytes;
    uint64_t ls = doc_line_start(d, (uint64_t)line);
    char buf[4096];
    int n = (int)doc_read(d, ls, (uint64_t)PAP_MIN(bytes, (int)sizeof(buf)), buf);
    int u = 0;
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)buf[i];
        if ((c & 0xC0) == 0x80) continue;
        u += (c >= 0xF0) ? 2 : 1;
    }
    return u;
}
static int line_units_to_bytes(Doc *d, int line, int units, int utf8) {
    if (utf8 || !d) return units;
    uint64_t ls = doc_line_start(d, (uint64_t)line), le = doc_line_end(d, (uint64_t)line);
    char buf[4096];
    int n = (int)doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)sizeof(buf)), buf);
    int u = 0, i = 0;
    while (i < n && u < units) {
        unsigned char c = (unsigned char)buf[i];
        int len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        u += c >= 0xF0 ? 2 : 1;
        i += len;
    }
    return PAP_MIN(i, n);
}
static Doc *open_doc_by_path(const char *path) {
    for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->path && !strcmp(G.docs[i]->path, path)) return G.docs[i];
    return NULL;
}
static void notify(Server *s, const char *method, const char *params) {
    JBuf b = { 0 };
    jb_raw(&b, "{\"jsonrpc\":\"2.0\",\"method\":");
    jb_str(&b, method);
    jb_raw(&b, ",\"params\":");
    jb_raw(&b, params);
    jb_raw(&b, "}");
    rpc_send(s->rpc, b.s, b.n);
    jb_free(&b);
}
static int64_t request(Server *s, const char *method, const char *params, RespFn fn, void *cb, void *ctx) {
    int64_t id = ++s->next_id;
    JBuf b = { 0 };
    jb_raw(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jb_int(&b, id);
    jb_raw(&b, ",\"method\":");
    jb_str(&b, method);
    jb_raw(&b, ",\"params\":");
    jb_raw(&b, params);
    jb_raw(&b, "}");
    rpc_send(s->rpc, b.s, b.n);
    jb_free(&b);
    if (s->npend < MAX_PEND) s->pend[s->npend++] = (LPending){ id, fn, cb, ctx, 0 };
    else if (fn) { LAST_ERR[0] = 0; fn(s, ctx, 0, NULL); }
    return id;
}
static void reply_null(Server *s, JVal *id, int count) {
    JBuf b = { 0 };
    jb_raw(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    if (id && id->t == J_STR) jb_str(&b, id->str);
    else jb_num(&b, id ? id->num : 0);
    if (count >= 0) {
        jb_raw(&b, ",\"result\":[");
        for (int i = 0; i < count; i++) jb_raw(&b, i ? ",null" : "null");
        jb_raw(&b, "]}");
    } else {
        jb_raw(&b, ",\"result\":null}");
    }
    rpc_send(s->rpc, b.s, b.n);
    jb_free(&b);
}
static OpenDoc *find_open(Server *s, Doc *d) {
    for (int i = 0; i < s->ndocs; i++) if (s->docs[i].d == d) return &s->docs[i];
    return NULL;
}
static void send_did_open(Server *s, Doc *d) {
    if (find_open(s, d) || s->ndocs >= MAX_OPEN) return;
    char *text = doc_text(d, 0, d->len);
    JBuf b = { 0 };
    jb_raw(&b, "{\"textDocument\":{\"uri\":");
    uri_of(d->path, &b);
    jb_raw(&b, ",\"languageId\":");
    jb_str(&b, language_id(d->lang));
    jb_raw(&b, ",\"version\":1,\"text\":");
    jb_strn(&b, text, d->len);
    jb_raw(&b, "}}");
    notify(s, "textDocument/didOpen", b.s);
    jb_free(&b);
    free(text);
    s->docs[s->ndocs++] = (OpenDoc){ d, 1, d->gen, 0, now_ms() };
}
static void send_did_change(Server *s, OpenDoc *od) {
    Doc *d = od->d;
    if (d->gen == od->sent_gen) return;
    if (d->len > LSP_MAX_DOC) return;
    char *text = doc_text(d, 0, d->len);
    JBuf b = { 0 };
    jb_raw(&b, "{\"textDocument\":{\"uri\":");
    uri_of(d->path, &b);
    jb_raw(&b, ",\"version\":");
    jb_int(&b, ++od->version);
    jb_raw(&b, "},\"contentChanges\":[{\"text\":");
    jb_strn(&b, text, d->len);
    jb_raw(&b, "}]}");
    notify(s, "textDocument/didChange", b.s);
    jb_free(&b);
    free(text);
    od->sent_gen = d->gen;
}
static void lsp_flush(void) {
    flush_scheduled = 0;
    for (int i = 0; i < NSV; i++) {
        Server *s = SV[i];
        if (!s->ready) continue;
        for (int k = 0; k < s->ndocs; k++) send_did_change(s, &s->docs[k]);
    }
}
static void flush_cb(void *ctx) { (void)ctx; lsp_flush(); }
static void on_initialize(Server *s, void *ctx, int ok, JVal *res) {
    (void)ctx;
    if (!ok) { s->failed = 1; snprintf(s->err, sizeof(s->err), "%s: initialize failed", s->name); GEN++; return; }
    const char *enc = jstr(jget(res, "capabilities"), "positionEncoding", NULL);
    if (!enc) enc = jstr(res, "offsetEncoding", NULL);
    s->utf8 = enc && !strcmp(enc, "utf-8");
    JVal *rp = jget(jget(res, "capabilities"), "renameProvider");
    s->can_rename = rp && !(rp->t == J_BOOL && !rp->b) && rp->t != J_NULL;
    notify(s, "initialized", "{}");
    s->ready = 1;
    for (int i = 0; i < s->nqueued; i++) send_did_open(s, s->queued[i]);
    s->nqueued = 0;
    GEN++;
    app_post_wakeup();
}
static Server *server_for(Doc *d, int create) {
    if (!d || !d->path || d->len > LSP_MAX_DOC || G.no_lsp) return NULL;
    const Lang *L = lang_get(d->lang);
    if (!L->lsp || !*L->lsp) return NULL;
    char root[PATH_MAX];
    if (G.proj && !strncmp(d->path, G.proj->root, strlen(G.proj->root))) snprintf(root, sizeof(root), "%s", G.proj->root);
    else {
        snprintf(root, sizeof(root), "%s", d->path);
        char *sl = strrchr(root, '/');
        if (sl && sl != root) *sl = 0;
    }
    char key[sizeof(((Server *)0)->key)];
    snprintf(key, sizeof(key), "%s|%s|%s", L->lsp, L->lsp_options ? L->lsp_options : "", root);
    for (int i = 0; i < NSV; i++) if (!strcmp(SV[i]->key, key)) return SV[i];
    if (!create || NSV >= MAX_SERVERS) return NULL;
    Server *s = xcalloc(1, sizeof(Server));
    snprintf(s->key, sizeof(s->key), "%s", key);
    snprintf(s->root, sizeof(s->root), "%s", root);
    s->lang = d->lang;
    SV[NSV++] = s;
    char alts[1024];
    snprintf(alts, sizeof(alts), "%s", L->lsp);
    char *save = NULL;
    for (char *alt = strtok_r(alts, ";", &save); alt && !s->rpc; alt = strtok_r(NULL, ";", &save)) {
        char *argv[16];
        int ac = 0;
        char *s2 = NULL;
        static char ws[PATH_MAX];
        for (char *t = strtok_r(alt, " \t", &s2); t && ac < 15; t = strtok_r(NULL, " \t", &s2)) {
            if (!strcmp(t, "{workspace}")) {
                uint32_t h = 2166136261u;
                for (const char *q = root; *q; q++) h = (h ^ (unsigned char)*q) * 16777619u;
                const char *home = getenv("HOME");
                snprintf(ws, sizeof(ws), "%s/Library/Caches/" APP_NAME "/lsp-%08x", home ? home : "/tmp", h);
                char cmd[PATH_MAX + 16];
                snprintf(cmd, sizeof(cmd), "%s/Library/Caches/" APP_NAME, home ? home : "/tmp");
                mkdir(cmd, 0755);
                mkdir(ws, 0755);
                t = ws;
            }
            argv[ac++] = t;
        }
        argv[ac] = NULL;
        if (!ac) continue;
        char err[256];
        s->rpc = rpc_spawn(argv, root, err, sizeof(err));
        snprintf(s->name, sizeof(s->name), "%s", argv[0]);
    }
    if (!s->rpc) {
        s->failed = 1;
        snprintf(s->err, sizeof(s->err), "no language server%s%s", L->install_lsp ? " — install: " : "", L->install_lsp ? L->install_lsp : "");
        GEN++;
        return s;
    }
    JBuf b = { 0 };
    jb_raw(&b, "{\"processId\":");
    jb_int(&b, (long long)getpid());
    if (L->lsp_options) { jb_raw(&b, ",\"initializationOptions\":"); jb_raw(&b, L->lsp_options); }
    jb_raw(&b, ",\"clientInfo\":{\"name\":\"Rosetta Stoned\"},\"rootPath\":");
    jb_str(&b, root);
    jb_raw(&b, ",\"rootUri\":");
    uri_of(root, &b);
    jb_raw(&b, ",\"workspaceFolders\":[{\"uri\":");
    uri_of(root, &b);
    jb_raw(&b, ",\"name\":");
    jb_str(&b, strrchr(root, '/') ? strrchr(root, '/') + 1 : root);
    jb_raw(&b, "}],\"capabilities\":{"
               "\"general\":{\"positionEncodings\":[\"utf-8\",\"utf-16\"]},"
               "\"offsetEncoding\":[\"utf-8\",\"utf-16\"],"
               "\"workspace\":{\"configuration\":true,\"workspaceFolders\":true,\"workspaceEdit\":{\"documentChanges\":true}},"
               "\"window\":{\"workDoneProgress\":true},"
               "\"textDocument\":{"
               "\"synchronization\":{\"didSave\":true},"
               "\"completion\":{\"completionItem\":{\"snippetSupport\":true,\"documentationFormat\":[\"plaintext\"]},\"contextSupport\":true},"
               "\"hover\":{\"contentFormat\":[\"plaintext\",\"markdown\"]},"
               "\"definition\":{\"linkSupport\":true},\"references\":{},\"callHierarchy\":{},"
               "\"rename\":{\"prepareSupport\":false},"
               "\"signatureHelp\":{\"signatureInformation\":{\"parameterInformation\":{\"labelOffsetSupport\":true},\"activeParameterSupport\":true}},"
               "\"publishDiagnostics\":{\"relatedInformation\":false,\"codeActionsInline\":true}}}}");
    request(s, "initialize", b.s, on_initialize, NULL, NULL);
    jb_free(&b);
    GEN++;
    return s;
}
void lsp_doc_opened(Doc *d) {
    Server *s = server_for(d, 1);
    if (!s || s->failed) return;
    if (s->ready) send_did_open(s, d);
    else if (s->nqueued < MAX_OPEN) s->queued[s->nqueued++] = d;
}
void lsp_doc_closed(Doc *d) {
    for (int i = 0; i < NSV; i++) {
        Server *s = SV[i];
        for (int k = 0; k < s->nqueued; k++) if (s->queued[k] == d) s->queued[k--] = s->queued[--s->nqueued];
        OpenDoc *od = find_open(s, d);
        if (!od) continue;
        if (s->ready && d->path) {
            JBuf b = { 0 };
            jb_raw(&b, "{\"textDocument\":{\"uri\":");
            uri_of(d->path, &b);
            jb_raw(&b, "}}");
            notify(s, "textDocument/didClose", b.s);
            jb_free(&b);
        }
        *od = s->docs[--s->ndocs];
    }
}
void lsp_doc_changed(Doc *d) {
    (void)d;
    if (!NSV || flush_scheduled) return;
    flush_scheduled = 1;
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, flush_cb);
}
void lsp_doc_saved(Doc *d) {
    Server *s = server_for(d, 0);
    if (!s || !s->ready || !find_open(s, d)) return;
    lsp_flush();
    JBuf b = { 0 };
    jb_raw(&b, "{\"textDocument\":{\"uri\":");
    uri_of(d->path, &b);
    jb_raw(&b, "}}");
    notify(s, "textDocument/didSave", b.s);
    jb_free(&b);
}
static DiagSet *diagset(const char *path, int create) {
    for (int i = 0; i < NDS; i++) if (!strcmp(DS[i].path, path)) return &DS[i];
    if (!create) return NULL;
    PAP_GROW(DS, CAPDS, NDS + 1);
    DS[NDS] = (DiagSet){ xstrdup(path), NULL, 0 };
    return &DS[NDS++];
}
typedef struct { LspEdit *v; int n, cap; } EList;
static void add_edits(EList *l, const char *uri, JVal *edits) {
    if (!uri || !*uri) return;
    char path[PATH_MAX];
    path_of_uri(uri, path, sizeof(path));
    for (size_t i = 0; i < jlen(edits); i++) {
        JVal *e = jat(edits, i), *rg = jget(e, "range");
        JVal *a = jget(rg, "start"), *b = jget(rg, "end");
        const char *t = jstr(e, "newText", NULL);
        if (!a || !b || !t) continue;
        PAP_GROW(l->v, l->cap, l->n + 1);
        LspEdit *x = &l->v[l->n++];
        x->path = xstrdup(path);
        x->line = (int)jnum(a, "line", 0);
        x->character = (int)jnum(a, "character", 0);
        x->eline = (int)jnum(b, "line", 0);
        x->echaracter = (int)jnum(b, "character", 0);
        x->text = xstrdup(t);
    }
}
static void diag_free(Diag *g) {
    free(g->msg);
    free(g->code);
    free(g->source);
    free(g->fix);
    for (int k = 0; k < g->nfix; k++) { free(g->fe[k].path); free(g->fe[k].text); }
    free(g->fe);
    for (int a = 0; a < g->nalt; a++) {
        for (int k = 0; k < g->an[a]; k++) { free(g->afe[a][k].path); free(g->afe[a][k].text); }
        free(g->afe[a]);
        free(g->atitle[a]);
    }
}
static void action_edits(EList *l, JVal *act);
static void action_edits(EList *l, JVal *act) {
    JVal *ed = jget(act, "edit"), *dc = jget(ed, "documentChanges"), *ch = jget(ed, "changes");
    if (jlen(dc)) {
        for (size_t i = 0; i < jlen(dc); i++) {
            JVal *x = jat(dc, i), *td = jget(x, "textDocument");
            if (td) add_edits(l, jstr(td, "uri", NULL), jget(x, "edits"));
        }
    } else if (ch && ch->t == J_OBJ) {
        for (size_t i = 0; i < ch->len; i++) add_edits(l, ch->keys[i], ch->items[i]);
    }
}
static void diag_fix(Diag *g, JVal *acts, int utf8) {
    JVal *best = NULL;
    for (size_t i = 0; i < jlen(acts); i++) {
        JVal *a = jat(acts, i);
        if (!jget(a, "edit")) continue;
        if (!best || jbool(a, "isPreferred", 0)) best = a;
        if (g->nalt >= 4) continue;
        EList al = { 0 };
        action_edits(&al, a);
        if (!al.n) { free(al.v); continue; }
        g->atitle[g->nalt] = xstrdup(jstr(a, "title", "Fix"));
        g->afe[g->nalt] = al.v;
        g->an[g->nalt++] = al.n;
    }
    if (!best) return;
    EList l = { 0 };
    action_edits(&l, best);
    if (!l.n) { free(l.v); return; }
    g->fix = xstrdup(jstr(best, "title", "Fix"));
    g->fe = l.v;
    g->nfix = l.n;
    g->utf8 = utf8;
}
static void on_diagnostics(Server *s, JVal *params) {
    char path[PATH_MAX];
    path_of_uri(jstr(params, "uri", ""), path, sizeof(path));
    for (int i = 0; i < s->ndocs; i++) if (s->docs[i].d->path && !strcmp(s->docs[i].d->path, path)) s->docs[i].seen = 1;
    DiagSet *ds = diagset(path, 1);
    for (int i = 0; i < ds->n; i++) diag_free(&ds->d[i]);
    free(ds->d);
    JVal *arr = jget(params, "diagnostics");
    ds->n = (int)jlen(arr);
    ds->d = xcalloc((size_t)(ds->n ? ds->n : 1), sizeof(Diag));
    Doc *d = open_doc_by_path(path);
    for (int i = 0; i < ds->n; i++) {
        JVal *x = jat(arr, (size_t)i), *rg = jget(x, "range");
        JVal *st = jget(rg, "start"), *en = jget(rg, "end");
        Diag *g = &ds->d[i];
        g->line = (int)jnum(st, "line", 0);
        g->eline = (int)jnum(en, "line", g->line);
        g->col = line_units_to_bytes(d, g->line, (int)jnum(st, "character", 0), s->utf8);
        g->ecol = line_units_to_bytes(d, g->eline, (int)jnum(en, "character", 0), s->utf8);
        g->severity = (int)jnum(x, "severity", 1);
        JVal *cd = jget(x, "code");
        char cb[64] = "";
        if (cd && cd->t == J_STR) snprintf(cb, sizeof(cb), "%s", cd->str);
        else if (cd && cd->t == J_NUM) snprintf(cb, sizeof(cb), "%d", (int)cd->num);
        if (cb[0]) g->code = xstrdup(cb);
        const char *src = jstr(x, "source", NULL);
        if (src) g->source = xstrdup(src);
        diag_fix(g, jget(x, "codeActions"), s->utf8);
        const char *m = jstr(x, "message", "");
        g->msg = xmalloc(strlen(m) * 3 + 1);
        size_t k = 0;
        for (const char *q = m; *q; q++) {
            if (*q == '\n') {
                while (q[1] == '\n') q++;
                if (k && q[1]) { memcpy(g->msg + k, " · ", 4); k += 4; }
            }
            else g->msg[k++] = *q;
        }
        g->msg[k] = 0;
    }
    GEN++;
}
uint64_t lsp_gen(void) { return GEN; }
int lsp_diags(Doc *d, const Diag **out) {
    if (!d || !d->path) return 0;
    DiagSet *ds = diagset(d->path, 0);
    if (!ds) return 0;
    *out = ds->d;
    return ds->n;
}
static void position_params(Server *s, Doc *d, uint64_t off, JBuf *b) {
    uint64_t L = doc_line_of(d, off), ls = doc_line_start(d, L);
    jb_raw(b, "{\"textDocument\":{\"uri\":");
    uri_of(d->path, b);
    jb_raw(b, "},\"position\":{\"line\":");
    jb_int(b, (long long)L);
    jb_raw(b, ",\"character\":");
    jb_int(b, line_bytes_to_units(d, (int)L, (int)(off - ls), s->utf8));
    jb_raw(b, "}");
}
static int kind_of(int k) {
    switch (k) {
    case 2: case 3: case 4: return CK_FUNC;
    case 5: case 10: return CK_FIELD;
    case 6: case 18: return CK_VAR;
    case 7: case 8: case 13: case 22: case 25: return CK_TYPE;
    case 9: case 17: case 19: return CK_MODULE;
    case 14: return CK_KEYWORD;
    case 15: return CK_SNIPPET;
    case 20: case 21: case 12: return CK_CONST;
    default: return CK_OTHER;
    }
}
static char *trimdup(const char *s) {
    while (*s == ' ' || *s == '\t' || (unsigned char)*s == 0xE2) {
        if ((unsigned char)*s == 0xE2) s += 3;
        else s++;
    }
    return xstrdup(s);
}
static void on_completion(Server *s, void *ctx, int ok, JVal *res) {
    (void)s;
    LPending *p = ctx;
    LspItemsCb cb = (LspItemsCb)p->cb;
    void *uctx = p->ctx;
    free(p);
    if (!ok || !res) { cb(uctx, NULL, 0); return; }
    INCOMPLETE = res->t == J_OBJ && jbool(res, "isIncomplete", 0);
    JVal *arr = res->t == J_ARR ? res : jget(res, "items");
    int n = (int)PAP_MIN(jlen(arr), (size_t)400);
    CItem *it = xcalloc((size_t)(n ? n : 1), sizeof(CItem));
    int k = 0;
    for (int i = 0; i < n; i++) {
        JVal *x = jat(arr, (size_t)i);
        const char *label = jstr(x, "label", NULL);
        if (!label) continue;
        const char *ins = jstr(jget(x, "textEdit"), "newText", NULL);
        if (!ins) ins = jstr(x, "insertText", NULL);
        if (!ins) ins = label;
        const char *filter = jstr(x, "filterText", NULL);
        it[k].label = trimdup(label);
        it[k].insert = trimdup(ins);
        it[k].filter = xstrdup(filter ? filter : it[k].insert);
        const char *det = jstr(x, "detail", NULL);
        it[k].detail = det ? xstrdup(det) : NULL;
        it[k].kind = kind_of((int)jnum(x, "kind", 1));
        it[k].score = 1000 - i;
        it[k].lsp = 1;
        it[k].snippet = (int)jnum(x, "insertTextFormat", 1) == 2;
        k++;
    }
    cb(uctx, it, k);
}
int lsp_incomplete(void) { return INCOMPLETE; }
int lsp_doc_ready(Doc *d) {
    Server *s = d && d->path ? server_for(d, 0) : NULL;
    OpenDoc *od = s && s->ready ? find_open(s, d) : NULL;
    return od && (od->seen || now_ms() - od->t_open > 3000);
}
int lsp_active(Doc *d) {
    Server *s = d && d->path ? server_for(d, 0) : NULL;
    return s && s->ready && !s->failed && find_open(s, d);
}

static void on_signature(Server *s, void *ctx, int ok, JVal *res) {
    (void)s;
    LPending *p = ctx;
    LspSigCb cb = (LspSigCb)p->cb;
    void *uctx = p->ctx;
    free(p);
    JVal *sigs = ok && res ? jget(res, "signatures") : NULL;
    int as = (int)jnum(res, "activeSignature", 0);
    JVal *sg = jat(sigs, (size_t)PAP_CLAMP(as, 0, (int)jlen(sigs) - 1));
    const char *label = sg ? jstr(sg, "label", NULL) : NULL;
    if (!label) { cb(uctx, NULL, 0, 0); return; }
    int ap = (int)jnum(sg, "activeParameter", jnum(res, "activeParameter", 0));
    JVal *pl = jget(jat(jget(sg, "parameters"), (size_t)PAP_MAX(ap, 0)), "label");
    int a = 0, b = 0;
    if (pl && pl->t == J_ARR && jlen(pl) == 2) { a = (int)jat(pl, 0)->num; b = (int)jat(pl, 1)->num; }
    else if (pl && pl->t == J_STR) {
        const char *q = strstr(label, pl->str);
        if (q) { a = (int)(q - label); b = a + (int)pl->len; }
    }
    int n = (int)strlen(label);
    cb(uctx, label, PAP_CLAMP(a, 0, n), PAP_CLAMP(b, 0, n));
}

int lsp_signature(Doc *d, uint64_t off, LspSigCb cb, void *ctx) {
    Server *s = server_for(d, 0);
    if (!s || !s->ready || !find_open(s, d)) return 0;
    lsp_flush();
    JBuf b = { 0 };
    position_params(s, d, off, &b);
    jb_raw(&b, "}");
    LPending *p = xcalloc(1, sizeof(LPending));
    p->cb = (void *)cb;
    p->ctx = ctx;
    request(s, "textDocument/signatureHelp", b.s, on_signature, NULL, p);
    jb_free(&b);
    return 1;
}

int lsp_complete(Doc *d, uint64_t off, LspItemsCb cb, void *ctx) {
    Server *s = server_for(d, 0);
    if (!s || !s->ready || !find_open(s, d)) return 0;
    lsp_flush();
    JBuf b = { 0 };
    position_params(s, d, off, &b);
    jb_raw(&b, ",\"context\":{\"triggerKind\":1}}");
    LPending *p = xcalloc(1, sizeof(LPending));
    p->cb = (void *)cb;
    p->ctx = ctx;
    request(s, "textDocument/completion", b.s, on_completion, NULL, p);
    jb_free(&b);
    return 1;
}
static void on_definition(Server *s, void *ctx, int ok, JVal *res) {
    LPending *p = ctx;
    LspLocCb cb = (LspLocCb)p->cb;
    void *uctx = p->ctx;
    free(p);
    if (!ok || !res || res->t == J_NULL) { cb(uctx, NULL, 0, 0); return; }
    JVal *loc = res->t == J_ARR ? jat(res, 0) : res;
    if (!loc) { cb(uctx, NULL, 0, 0); return; }
    const char *uri = jstr(loc, "uri", NULL);
    JVal *rg = jget(loc, "range");
    if (!uri) { uri = jstr(loc, "targetUri", NULL); rg = jget(loc, "targetSelectionRange"); }
    if (!uri) { cb(uctx, NULL, 0, 0); return; }
    char path[PATH_MAX];
    path_of_uri(uri, path, sizeof(path));
    JVal *st = jget(rg, "start");
    int line = (int)jnum(st, "line", 0);
    int col = line_units_to_bytes(open_doc_by_path(path), line, (int)jnum(st, "character", 0), s->utf8);
    cb(uctx, path, line, col);
}
int lsp_definition(Doc *d, uint64_t off, LspLocCb cb, void *ctx) {
    Server *s = server_for(d, 0);
    if (!s || !s->ready || !find_open(s, d)) return 0;
    lsp_flush();
    JBuf b = { 0 };
    position_params(s, d, off, &b);
    jb_raw(&b, "}");
    LPending *p = xcalloc(1, sizeof(LPending));
    p->cb = (void *)cb;
    p->ctx = ctx;
    request(s, "textDocument/definition", b.s, on_definition, NULL, p);
    jb_free(&b);
    return 1;
}
static void loc_push(Server *s, LspLoc **v, int *n, int *cap, const char *uri, JVal *rg, const char *name) {
    if (!uri || *n >= 2000) return;
    PAP_GROW(*v, *cap, *n + 1);
    LspLoc *l = &(*v)[(*n)++];
    path_of_uri(uri, l->path, sizeof(l->path));
    JVal *st = jget(rg, "start");
    l->line = (int)jnum(st, "line", 0);
    l->col = line_units_to_bytes(open_doc_by_path(l->path), l->line, (int)jnum(st, "character", 0), s->utf8);
    snprintf(l->name, sizeof(l->name), "%s", name ? name : "");
}
static void on_refs(Server *s, void *ctx, int ok, JVal *res) {
    LPending *p = ctx;
    LspLocsCb cb = (LspLocsCb)p->cb;
    void *uctx = p->ctx;
    free(p);
    LspLoc *v = NULL;
    int n = 0, cap = 0;
    for (size_t i = 0; ok && i < jlen(res); i++) {
        JVal *x = jat(res, i), *from = jget(x, "from");
        if (from) {
            JVal *fr = jget(x, "fromRanges");
            loc_push(s, &v, &n, &cap, jstr(from, "uri", NULL), jlen(fr) ? jat(fr, 0) : jget(from, "selectionRange"), jstr(from, "name", NULL));
        } else loc_push(s, &v, &n, &cap, jstr(x, "uri", NULL), jget(x, "range"), NULL);
    }
    cb(uctx, v, n);
    free(v);
}
static void jb_range(JBuf *b, JVal *rg) {
    JVal *st = jget(rg, "start"), *en = jget(rg, "end");
    jb_raw(b, "{\"start\":{\"line\":");
    jb_int(b, (long long)jnum(st, "line", 0));
    jb_raw(b, ",\"character\":");
    jb_int(b, (long long)jnum(st, "character", 0));
    jb_raw(b, "},\"end\":{\"line\":");
    jb_int(b, (long long)jnum(en, "line", 0));
    jb_raw(b, ",\"character\":");
    jb_int(b, (long long)jnum(en, "character", 0));
    jb_raw(b, "}}");
}
static void on_prepare_calls(Server *s, void *ctx, int ok, JVal *res) {
    LPending *p = ctx;
    JVal *it = ok ? jat(res, 0) : NULL;
    if (!it) { ((LspLocsCb)p->cb)(p->ctx, NULL, -1); free(p); return; }
    JBuf b = { 0 };
    jb_raw(&b, "{\"item\":{\"name\":");
    jb_str(&b, jstr(it, "name", ""));
    jb_raw(&b, ",\"kind\":");
    jb_int(&b, (long long)jnum(it, "kind", 12));
    jb_raw(&b, ",\"uri\":");
    jb_str(&b, jstr(it, "uri", ""));
    jb_raw(&b, ",\"range\":");
    jb_range(&b, jget(it, "range"));
    jb_raw(&b, ",\"selectionRange\":");
    jb_range(&b, jget(it, "selectionRange"));
    JVal *dt = jget(it, "data");
    if (dt && dt->t == J_STR) { jb_raw(&b, ",\"data\":"); jb_str(&b, dt->str); }
    jb_raw(&b, "}}");
    request(s, "callHierarchy/incomingCalls", b.s, on_refs, NULL, p);
    jb_free(&b);
}
int lsp_references(Doc *d, uint64_t off, int callers, LspLocsCb cb, void *ctx) {
    Server *s = d && d->path ? server_for(d, 0) : NULL;
    if (!s || !s->ready || !find_open(s, d)) return 0;
    lsp_flush();
    JBuf b = { 0 };
    position_params(s, d, off, &b);
    jb_raw(&b, callers ? "}" : ",\"context\":{\"includeDeclaration\":true}}");
    LPending *p = xcalloc(1, sizeof(LPending));
    p->cb = (void *)cb;
    p->ctx = ctx;
    request(s, callers ? "textDocument/prepareCallHierarchy" : "textDocument/references", b.s, callers ? on_prepare_calls : on_refs, NULL, p);
    jb_free(&b);
    return 1;
}
static void on_rename(Server *s, void *ctx, int ok, JVal *res) {
    LPending *p = ctx;
    LspEditsCb cb = (LspEditsCb)p->cb;
    void *uctx = p->ctx;
    free(p);
    if (!ok) { cb(uctx, NULL, 0, s->utf8, LAST_ERR[0] ? LAST_ERR : "the language server refused"); return; }
    if (!res || res->t == J_NULL) { cb(uctx, NULL, 0, s->utf8, "nothing to rename here"); return; }
    EList l = { 0 };
    JVal *dc = jget(res, "documentChanges"), *ch = jget(res, "changes");
    if (jlen(dc)) {
        for (size_t i = 0; i < jlen(dc); i++) {
            JVal *x = jat(dc, i), *td = jget(x, "textDocument");
            if (td) add_edits(&l, jstr(td, "uri", NULL), jget(x, "edits"));
        }
    } else if (ch && ch->t == J_OBJ) {
        for (size_t i = 0; i < ch->len; i++) add_edits(&l, ch->keys[i], ch->items[i]);
    }
    cb(uctx, l.v, l.n, s->utf8, NULL);
    for (int i = 0; i < l.n; i++) { free(l.v[i].path); free(l.v[i].text); }
    free(l.v);
}
int lsp_can_rename(Doc *d) {
    Server *s = d && d->path ? server_for(d, 0) : NULL;
    return s && s->ready && s->can_rename && find_open(s, d);
}
int lsp_starting(Doc *d) {
    Server *s = d && d->path ? server_for(d, 0) : NULL;
    return s && !s->ready && !s->failed;
}
int lsp_rename(Doc *d, uint64_t off, const char *new_name, LspEditsCb cb, void *ctx) {
    if (!lsp_can_rename(d)) return 0;
    Server *s = server_for(d, 0);
    lsp_flush();
    JBuf b = { 0 };
    position_params(s, d, off, &b);
    jb_raw(&b, ",\"newName\":");
    jb_str(&b, new_name);
    jb_raw(&b, "}");
    LPending *p = xcalloc(1, sizeof(LPending));
    p->cb = (void *)cb;
    p->ctx = ctx;
    request(s, "textDocument/rename", b.s, on_rename, NULL, p);
    jb_free(&b);
    return 1;
}
int lsp_col_to_bytes(Doc *d, int line, int units, int utf8) { return line_units_to_bytes(d, line, units, utf8); }
static void on_hover(Server *s, void *ctx, int ok, JVal *res) {
    (void)s;
    LPending *p = ctx;
    LspTextCb cb = (LspTextCb)p->cb;
    void *uctx = p->ctx;
    free(p);
    JVal *c = ok && res ? jget(res, "contents") : NULL;
    const char *t = NULL;
    if (c && c->t == J_STR) t = c->str;
    else if (c && c->t == J_OBJ) t = jstr(c, "value", NULL);
    else if (c && c->t == J_ARR && jlen(c)) {
        JVal *f = jat(c, 0);
        t = f->t == J_STR ? f->str : jstr(f, "value", NULL);
    }
    cb(uctx, t);
}
int lsp_hover(Doc *d, uint64_t off, LspTextCb cb, void *ctx) {
    Server *s = server_for(d, 0);
    if (!s || !s->ready || !find_open(s, d)) return 0;
    lsp_flush();
    JBuf b = { 0 };
    position_params(s, d, off, &b);
    jb_raw(&b, "}");
    LPending *p = xcalloc(1, sizeof(LPending));
    p->cb = (void *)cb;
    p->ctx = ctx;
    request(s, "textDocument/hover", b.s, on_hover, NULL, p);
    jb_free(&b);
    return 1;
}
void lsp_pump(void) {
    for (int i = 0; i < NSV; i++) {
        Server *s = SV[i];
        if (!s->rpc) continue;
        RpcMsg m;
        while (rpc_poll(s->rpc, &m)) {
            JVal *msg = m.msg, *id = jget(msg, "id");
            const char *method = jstr(msg, "method", NULL);
            if (method && id) {
                int cnt = -1;
                if (!strcmp(method, "workspace/configuration")) cnt = (int)jlen(jget(jget(msg, "params"), "items"));
                reply_null(s, id, cnt);
            } else if (method) {
                if (!strcmp(method, "textDocument/publishDiagnostics")) on_diagnostics(s, jget(msg, "params"));
            } else if (id) {
                int64_t rid = (int64_t)id->num;
                for (int k = 0; k < s->npend; k++) {
                    if (s->pend[k].id != rid) continue;
                    LPending p = s->pend[k];
                    s->pend[k] = s->pend[--s->npend];
                    JVal *err = jget(msg, "error");
                    snprintf(LAST_ERR, sizeof(LAST_ERR), "%s", err ? jstr(err, "message", "error") : "");
                    if (p.fn) p.fn(s, p.ctx, err == NULL, jget(msg, "result"));
                    break;
                }
            }
            rpc_msg_free(&m);
        }
        if (!rpc_alive(s->rpc)) {
            rpc_close(s->rpc);
            s->rpc = NULL;
            s->ready = 0;
            s->failed = 1;
            snprintf(s->err, sizeof(s->err), "%s exited", s->name);
            GEN++;
        }
    }
}
void lsp_stop(void) {
    for (int i = 0; i < NSV; i++) {
        rpc_close(SV[i]->rpc);
        SV[i]->rpc = NULL;
        SV[i]->ready = 0;
        SV[i]->failed = 1;
    }
}
const char *lsp_status(Doc *d) {
    static char buf[300];
    Server *s = server_for(d, 0);
    if (!s) return NULL;
    if (s->failed) return s->err;
    snprintf(buf, sizeof(buf), "%s%s", s->name, s->ready ? "" : " (starting…)");
    return buf;
}
void citems_free(CItem *it, int n) {
    for (int i = 0; i < n; i++) { free(it[i].label); free(it[i].insert); free(it[i].detail); free(it[i].filter); }
    free(it);
}
