#pragma once
#include "common.h"
#include "project.h"
void words_index_project(Project *p);
int words_lookup(const char *prefix, int n, const char **out, int max);
