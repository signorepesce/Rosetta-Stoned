#pragma once
#include <stdint.h>
#include "lang.h"
enum {
    TK_TEXT, TK_KEYWORD, TK_TYPE, TK_STRING, TK_NUMBER, TK_COMMENT,
    TK_PREPROC, TK_FUNC, TK_CONST, TK_COUNT
};
int lex_line(int lang, const char *s, int n, uint8_t *cls, int state);
