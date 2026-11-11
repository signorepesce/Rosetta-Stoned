#pragma once
#include "common.h"
typedef struct { char *clang, *tidy, *rules, *dir; char **files; int nfiles, have_tidy, rules_set; } AnResult;
int an_start(char *const *files, int n, const char *root, int rules);
int an_progress(int *done, int *total);
AnResult *an_take(void);
void an_free(AnResult *r);
