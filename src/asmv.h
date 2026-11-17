#pragma once
#include "common.h"
char *asm_parse(const char *s, const char *base, const char *tok, int x86, const char *head, int **map, int *nmap, size_t *outn);
