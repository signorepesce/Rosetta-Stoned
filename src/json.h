#pragma once
#include "common.h"
typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;
typedef struct JVal JVal;
struct JVal {
    JType t;
    int b;
    double num;
    char *str;
    size_t len;
    JVal **items;
    char **keys;
};
typedef struct JArena { struct JArenaBlock *head; } JArena;
JVal *json_parse(JArena *a, const char *s, size_t n);
void json_arena_free(JArena *a);
JVal *jget(const JVal *o, const char *key);
JVal *jat(const JVal *a, size_t i);
const char *jstr(const JVal *o, const char *key, const char *def);
double jnum(const JVal *o, const char *key, double def);
int jbool(const JVal *o, const char *key, int def);
static inline size_t jlen(const JVal *v) { return v && (v->t == J_ARR || v->t == J_OBJ) ? v->len : 0; }
typedef struct { char *s; size_t n, cap; } JBuf;
void jb_raw(JBuf *b, const char *s);
void jb_rawn(JBuf *b, const char *s, size_t n);
void jb_str(JBuf *b, const char *s);
void jb_strn(JBuf *b, const char *s, size_t n);
void jb_num(JBuf *b, double v);
void jb_int(JBuf *b, long long v);
void jb_free(JBuf *b);
int64_t json_b64_decode(const char *s, uint8_t *out, int64_t cap);
