#pragma once
#include <stdint.h>
#include <stddef.h>
#define LANG_NONE 0
enum { LMODE_CODE, LMODE_MARKDOWN, LMODE_CHARS, LMODE_LATEX, LMODE_DIFF };
enum { AT_NONE, AT_KEYWORD, AT_DECORATOR };
typedef struct { const char *w; uint16_t len; uint8_t cls; } KwSlot;
typedef struct { char *trigger, *body; } LSnip;
typedef struct Lang {
    char *id, *name;
    char **exts;      int nexts;
    char **files;     int nfiles;
    char **shebang;   int nshebang;
    char **headers;   int nheaders;
    char *line[3];
    char *bopen, *bclose;
    char quotes[8];
    char indent_after[16];
    uint32_t color;
    int mode;
    int triple, preproc, dollar_var, backtick_ml, caps_types, ci_kw, json_keys, colon_keys, eq_keys,
        tags, at_words, c_types, macro_bang;
    uint8_t charcls[128];
    uint8_t chars_other;
    KwSlot *kw;
    uint32_t kwcap, nkw;
    char *build, *debug_build, *run, *debug, *lsp, *install_lsp, *install_debug, *lsp_options;
    LSnip *snip; int nsnip, capsnip;
} Lang;
int lang_count(void);
const Lang *lang_get(int id);
int lang_by_id(const char *id);
int lang_from_name(const char *filename);
int lang_detect(const char *filename, const char *head, size_t n);
const char *lang_label(int id);
int lang_kw_class(const Lang *L, const char *s, int n);
int lang_is_header(const Lang *L, const char *filename);
const LSnip *lang_snippet(const Lang *L, const char *trigger, size_t n);
int lang_shebang_cmd(const char *head, size_t n, char *out, size_t cap);
