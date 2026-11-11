#pragma once
#include "common.h"
int flag_doc(const char *flag, char *out, size_t cap);
int flags_explain(const char *flags, char *out, size_t cap);
int kw_doc(const char *w, char *out, size_t cap);
int asm_doc(const char *m, char *out, size_t cap);
int flag_count(void);
int flags_add_installed(const char *out);
int flags_installed(void);
const char *flag_at(int i, const char **group, const char **doc);
const char *flag_clang_help(int i);
