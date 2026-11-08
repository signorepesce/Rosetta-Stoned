#pragma once
#include "common.h"
#include "textbuf.h"
typedef struct { char *path; int line, character, eline, echaracter; char *text; } LspEdit;
typedef struct {
    int line, col, eline, ecol;
    int severity, utf8, nfix;
    char *msg, *code, *source, *fix;
    LspEdit *fe;
    int nalt, an[4];
    char *atitle[4];
    LspEdit *afe[4];
} Diag;
enum { CK_WORD, CK_KEYWORD, CK_FUNC, CK_VAR, CK_TYPE, CK_FIELD, CK_MODULE, CK_SNIPPET, CK_CONST, CK_OTHER };
typedef struct {
    char *label;
    char *insert;
    char *detail;
    char *filter;
    int kind;
    int score;
    int lsp;
    int snippet;
    const char *doc;
} CItem;
typedef void (*LspItemsCb)(void *ctx, CItem *items, int n);
typedef void (*LspLocCb)(void *ctx, const char *path, int line, int col);
typedef void (*LspTextCb)(void *ctx, const char *text);
typedef void (*LspEditsCb)(void *ctx, LspEdit *e, int n, int utf8, const char *err);
void lsp_doc_opened(Doc *d);
void lsp_doc_closed(Doc *d);
void lsp_doc_changed(Doc *d);
void lsp_doc_saved(Doc *d);
void lsp_pump(void);
void lsp_stop(void);
int lsp_complete(Doc *d, uint64_t off, LspItemsCb cb, void *ctx);
int lsp_definition(Doc *d, uint64_t off, LspLocCb cb, void *ctx);
int lsp_hover(Doc *d, uint64_t off, LspTextCb cb, void *ctx);
int lsp_incomplete(void);
int lsp_active(Doc *d);
int lsp_doc_ready(Doc *d);
typedef void (*LspSigCb)(void *ctx, const char *label, int a, int b);
int lsp_signature(Doc *d, uint64_t off, LspSigCb cb, void *ctx);
int lsp_can_rename(Doc *d);
int lsp_starting(Doc *d);
int lsp_rename(Doc *d, uint64_t off, const char *new_name, LspEditsCb cb, void *ctx);
int lsp_col_to_bytes(Doc *d, int line, int units, int utf8);
int lsp_diags(Doc *d, const Diag **out);
uint64_t lsp_gen(void);
const char *lsp_status(Doc *d);
void citems_free(CItem *it, int n);
typedef struct { char path[1024]; int line, col; char name[96]; } LspLoc;
typedef void (*LspLocsCb)(void *ctx, const LspLoc *v, int n);
int lsp_references(Doc *d, uint64_t off, int callers, LspLocsCb cb, void *ctx);
