#pragma once
#include "common.h"
enum { RU_MISRA = 1, RU_CERT = 2, RU_NASA = 4 };
typedef struct { int line, col, sev, set; char code[64], msg[240]; } RuleHit;
const char *rules_cflags(void);
const char *rules_checkers(void);
int rules_map(const char *opt, const char *msg, int set, RuleHit *h);
int rules_scan(const char *src, size_t n, int set, RuleHit *h, int max);
typedef struct { char code[64], sev[48], what[240], how[96]; } RuleRow;
int rules_count(void);
int rules_row(int i, RuleRow *r);
int rules_find(const char *q, RuleRow *r);
int rules_doc(const char *code, const char **why, const char **bad, const char **good);
int rules_code_has(const char *codes, const char *one);
