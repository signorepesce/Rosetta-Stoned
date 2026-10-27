#pragma once
#include "common.h"
#include "textbuf.h"
int wrap_breaks(const char *s, int n, int W, int *brk, int cap, int *ind);
void wrap_build(Doc *d, int W);
void wrap_edit(Doc *d, int64_t L0, int64_t old_last, int64_t new_last);
int64_t wrap_before(Doc *d, int64_t L);
int wrap_extra(Doc *d, int64_t L);
