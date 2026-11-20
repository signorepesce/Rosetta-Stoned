#pragma once
#include "common.h"
typedef struct { char *t; size_t n; uint32_t *off; int nl; } DText;
typedef struct { int a0, a1, b0, b1; } DHunk;
void dtext_set(DText *d, char *t, size_t n);
size_t dtext_line(const DText *d, int i, const char **s);
int diff_texts(const DText *a, const DText *b, DHunk **out);
