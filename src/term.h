#pragma once
#include "common.h"
typedef struct { uint32_t ch, fg, bg; } TCell;
#define TC_CP(ch)      ((ch) & 0x1FFFFFu)
#define TA_BOLD        (1u << 21)
#define TA_DIM         (1u << 22)
#define TA_ITALIC      (1u << 23)
#define TA_UNDER       (1u << 24)
#define TA_INVERSE     (1u << 25)
#define TA_STRIKE      (1u << 26)
#define TA_WIDE        (1u << 27)
#define TA_WIDE2       (1u << 28)
#define TA_MASK        (0x7Fu << 21)
#define TCOL_IDX(i)    (0x01000000u | (uint32_t)(i))
#define TCOL_RGB(r, g, b) (0x02000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
enum { TM_APP_CURSOR, TM_BRACKETED, TM_ALT, TM_MOUSE, TM_MOUSE_SGR, TM_APP_KEYPAD };
typedef struct Term Term;
typedef void (*TermReplyFn)(void *ctx, const char *s, size_t n);
Term *term_new(int rows, int cols);
void term_free(Term *t);
void term_lock(Term *t);
void term_unlock(Term *t);
void term_set_reply(Term *t, TermReplyFn fn, void *ctx);
void term_feed(Term *t, const char *s, size_t n);
void term_feed_text(Term *t, const char *s, size_t n);
void term_resize(Term *t, int rows, int cols);
void term_reset(Term *t);
int term_rows(const Term *t);
int term_cols(const Term *t);
int64_t term_lines(const Term *t);
int64_t term_dropped(const Term *t);
const TCell *term_line(const Term *t, int64_t i, int *n, int *wrapped);
void term_cursor(const Term *t, int *row, int *col, int *visible);
int term_mode(const Term *t, int mode);
const char *term_title(const Term *t);
char *term_text(const Term *t, int64_t l0, int c0, int64_t l1, int c1);
size_t term_memory(const Term *t);
