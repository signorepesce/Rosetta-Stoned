#pragma once
#include "common.h"
#include "textbuf.h"
typedef struct { char name[128]; char kind[16]; int64_t line; } Sym;
int struct_bracket_pair(Doc *d, uint64_t off, uint64_t *a, uint64_t *b);
int struct_symbols(Doc *d, Sym **out);
int struct_fold_range(Doc *d, int64_t L, int64_t *last);
