#pragma once
#include "common.h"
#include "conv.h"
enum { TKK_EMPTY, TKK_NUMBER, TKK_FLOAT, TKK_TEXT, TKK_BYTES };
typedef struct { char sect[32], label[40], value[200], note[120]; } TkRow;
typedef struct { int kind, nbits, nbytes; uint64_t u; uint8_t bytes[256]; char src[256], how[120]; } TkInput;
int tk_parse(const char *in, TkInput *t);
int tk_rows(const TkInput *t, TkRow *rows, int max);
const char *tk_ctrl_name(int c);
const char *tk_ctrl_key(int c, char *buf, size_t cap);
