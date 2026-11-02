#pragma once
#include "common.h"
#include <pthread.h>
#include <stdatomic.h>
#define PROJ_NONE UINT32_MAX
typedef struct {
    uint32_t parent;
    uint32_t next;
    uint32_t path_off;
    uint32_t name_off;
    uint16_t name_len;
    uint16_t depth;
    uint8_t is_dir, expanded;
} PEntry;
typedef struct Project {
    char *root, *name;
    PEntry *e;
    uint32_t n, cap;
    char *pool;
    uint64_t pool_len, pool_cap;
    uint32_t *files;
    uint32_t nfiles, ndirs;
    uint32_t *rows;
    uint32_t nrows, caprows;
    atomic_int done;
    atomic_uint progress;
    double scan_ms;
    pthread_t th;
    int has_thread;
} Project;
Project *proj_open(const char *root);
void proj_wait(Project *p);
static inline int proj_ready(Project *p) { return atomic_load(&p->done); }
void proj_free(Project *p);
void proj_rebuild_rows(Project *p);
void proj_toggle(Project *p, uint32_t idx);
void proj_reveal(Project *p, uint32_t idx);
static inline const char *proj_rel(Project *p, uint32_t i) { return p->pool + p->e[i].path_off; }
static inline const char *proj_basename(Project *p, uint32_t i) { return p->pool + p->e[i].name_off; }
int64_t proj_find_rel(Project *p, const char *rel);
int64_t proj_find_basename(Project *p, const char *name);
int proj_fuzzy(Project *p, const char *q, uint32_t *out, int max);
