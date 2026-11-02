#pragma once
#include "common.h"
typedef struct { int ok, is_float, neg, bits; uint64_t u; double d; char err[96]; } ConvVal;
typedef struct ConvRow { char label[32], value[160], note[96]; } ConvRow;
int conv_parse(const char *in, ConvVal *v);
int conv_rows(const ConvVal *v, ConvRow *rows, int max);
void conv_char(uint32_t c, char *out, size_t cap);
int conv_summary(const char *lit, char *out, size_t cap);
int conv_literal(const char *s, size_t n);
