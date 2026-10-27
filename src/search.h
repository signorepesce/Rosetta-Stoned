#pragma once
#include "common.h"
#include "project.h"
typedef struct {
    uint32_t file;
    int line, col, len;
    char preview[200];
    int pcol;
} SearchHit;
void search_start(Project *p, const char *query);
int search_busy(void);
int search_results(const SearchHit **out);
const char *search_path(uint32_t file);
const char *search_query(void);
int search_stats(int *files, double *ms);
int search_regex_find(const char *text, size_t n, const char *pattern, size_t from, size_t *ms, size_t *me);
