#pragma once
#include "common.h"
#define PAP_READ_LIMIT (64ull << 20)
#define LI_SHIFT 5
#define LI_STEP (1u << LI_SHIFT)
typedef struct {
    char *data;
    uint64_t len, cap;
    uint64_t *ck;
    uint64_t nck, capck;
    uint64_t nl;
    int mapped;
} Store;
typedef struct {
    uint8_t s;
    uint64_t off, len, lf;
} Piece;
typedef struct {
    Piece *pc;
    uint32_t n;
    uint64_t cur, anchor;
    uint64_t gen;
} Snapshot;
typedef struct Doc {
    char *path;
    char *name;
    Store st[2];
    Piece *pc;
    uint32_t npc, cappc;
    uint64_t *cumlen, *cumlf;
    uint32_t capcum;
    uint64_t len, lf;
    uint64_t cur, anchor;
    int64_t want_col;
    double sy, sx;
    int lang, use_tabs;
    double load_ms;
    uint32_t enc;
    int bom, enc_forced;
    uint64_t gen, saved_gen;
    Snapshot *undo; int nundo, capundo;
    Snapshot *redo; int nredo, capredo;
    int coalesce; uint64_t coalesce_at;
    int64_t *bp; int nbp, capbp;
    char **bpcond;
    uint8_t *bpoff;
    int64_t *fs, *fe; int nfold, capfold;
    uint64_t *xc, *xa; int nx, capx;
    int wrap, wrap_cols;
    int64_t *wl; int32_t *wx; int nw, capw;
    int64_t *wsum; int capws;
    int vp, ro, lang_set, tool;
} Doc;
Doc *doc_open(const char *path, char *err, size_t errlen);
Doc *doc_new_mem(const char *name, const char *bytes, uint64_t n);
void doc_free(Doc *d);
static inline int doc_modified(const Doc *d) { return d->gen != d->saved_gen && !d->tool; }
static inline uint64_t doc_line_count(const Doc *d) { return d->lf + 1; }
uint64_t doc_line_start(Doc *d, uint64_t line);
uint64_t doc_line_end(Doc *d, uint64_t line);
uint64_t doc_line_of(Doc *d, uint64_t off);
uint64_t doc_read(Doc *d, uint64_t off, uint64_t n, char *dst);
int doc_byte(Doc *d, uint64_t off);
char *doc_text(Doc *d, uint64_t a, uint64_t b);
void doc_insert(Doc *d, uint64_t off, const char *s, uint64_t n);
void doc_delete(Doc *d, uint64_t off, uint64_t n);
void doc_push_undo(Doc *d);
int doc_undo(Doc *d);
int doc_redo(Doc *d);
int doc_save(Doc *d, const char *path, char *err, size_t errlen);
const char *doc_encoding_name(const Doc *d);
#define ENC_AUTO 0xFFFFFFFFu
Doc *doc_open_enc(const char *path, uint32_t enc, char *err, size_t errlen);
int doc_enc_fits(Doc *d, uint32_t enc);
int enc_count(void);
uint32_t enc_at(int i);
const char *enc_name(uint32_t enc);
int64_t doc_find(Doc *d, uint64_t from, const char *needle, size_t n, int wrap);
int64_t doc_find_back(Doc *d, uint64_t from, const char *needle, size_t n, int wrap);
uint64_t pap_count_nl(const char *p, uint64_t n);
const char *pap_memmem(const char *h, size_t hn, const char *nd, size_t n);
