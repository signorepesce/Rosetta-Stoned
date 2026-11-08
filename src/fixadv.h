#pragma once
#include "common.h"
typedef struct { int line, col, eline, ecol; char text[480]; } FxEdit;
typedef struct { char title[160], why[240]; int ne; FxEdit e[2]; } FxSug;
int fx_suggest(const char *msg, const char *code, const char *src, size_t n, int line, int col, FxSug *out, int max);
