#pragma once
#include "common.h"
typedef struct {
    int lang;
    char run[64], run_path[512];
    char dbg[64], dbg_path[512];
    char lsp[64], lsp_path[512];
    char install[256];
} ToolRow;
void tools_detect(void);
int tools_rows(const ToolRow **out);
