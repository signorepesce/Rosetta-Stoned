#pragma once
#include "common.h"
typedef struct { int line; char kind; } GitMark;
void git_refresh(const char *path);
int git_marks(const char *path, const GitMark **out);
