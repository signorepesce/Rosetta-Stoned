#pragma once
#include "common.h"
#include "textbuf.h"
typedef struct { const char *scope, *name, *sig, *doc, *ref; char kind; } ApiEnt;
typedef struct { int set; char scope[128]; } ApiScope;
typedef struct { ApiScope s[3]; int n, member, go; } ApiCtx;
int api_ctx(Doc *d, uint64_t start, ApiCtx *c);
int api_set(const char *id);
int api_range(int set, const char *scope, int *lo);
const ApiEnt *api_ent(int set, int i);
const ApiEnt *api_lookup(const ApiCtx *c, const char *name, size_t n);
const ApiEnt *api_at(Doc *d, uint64_t a, uint64_t b);
int api_snippet(const ApiEnt *e, int go, char *out, size_t cap);
int api_params(const ApiEnt *e, int *pa, int *pb, int cap);
const ApiEnt *api_call(Doc *d, uint64_t off, int *argi);
int api_man(const char *name, const ApiEnt *e, char *path, size_t cap);
char *api_man_render(const char *path, size_t *n);
void api_man_sdk(const char *sdk);
