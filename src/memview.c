#include "appint.h"
static void mx_var_sizes(void);
static void mx_nav_push(const char *expr);
static void mx_select(int64_t a, int64_t len);
static void mx_arr_load(void);
static uint64_t VA_GEN, VA_SIZE, VA_ELEM, VA_ADDR;
static int VA_GOT, VA_DIRECT, VA_EXACT;
static void va_done(void) {
    if (VA_GOT != 3) return;
    DVar *v = G.va_var;
    uint64_t n = VA_ELEM ? VA_SIZE / VA_ELEM : 0;
    if (!n) {
        snprintf(G.va_hint, sizeof(G.va_hint), "Not the start of a malloc block — type how many elements to show");
        if (VA_DIRECT) msg("%s does not point to the start of a malloc block — use View as Array… and type the count", v && v->name ? v->name : "This pointer");
        return;
    }
    snprintf(G.va_hint, sizeof(G.va_hint), VA_EXACT ? "malloc(%llu) holds %llu × %llu bytes" : "The block has room for at least %llu bytes = %llu × %llu", (unsigned long long)VA_SIZE, (unsigned long long)n, (unsigned long long)VA_ELEM);
    if (VA_DIRECT) {
        G.va_count = (int)PAP_MIN(n, (uint64_t)10000);
        if (!dap_view_as_array(v, G.va_count)) msg("View as Array works on pointers and arrays while the program is paused");
        else msg("Showing all %llu elements of the malloc block%s", (unsigned long long)n, VA_EXACT ? "" : " (malloc rounds sizes up, so the last ones may be unused)");
    } else if (G.ov == OV_ARRAY && G.va_auto) {
        snprintf(G.ov_text, sizeof(G.ov_text), "%llu", (unsigned long long)n);
        G.ov_len = (int)strlen(G.ov_text);
    }
    plat_redraw();
}
static void on_va(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    uintptr_t c = (uintptr_t)ctx;
    if ((c >> 1) != VA_GEN) return;
    uint64_t val = ok ? strtoull(jstr(body, "result", "0"), NULL, 0) : 0;
    if (c & 1) VA_ELEM = val;
    else VA_SIZE = val;
    VA_GOT |= 1 << (c & 1);
    va_done();
}
static void va_size_eval(void) {
    DVar *v = G.va_var;
    if (!v || !dap_var_live(v)) return;
    const char *ex = v->eval && *v->eval ? v->eval : v->name;
    char e[600];
    snprintf(e, sizeof(e), "(unsigned long)malloc_size((const void *)(%s))", ex);
    dap_evaluate(e, "watch", on_va, (void *)(uintptr_t)(VA_GEN << 1));
}
static void on_va_hist(void *ctx, char *out) {
    if ((uint64_t)(uintptr_t)ctx != VA_GEN) return;
    MxBlock b[8];
    const char *pr = dap_program(), *img = strrchr(pr, '/');
    int n = mx_parse_blocks(out, img ? img + 1 : pr, b, 8);
    for (int i = 0; i < n; i++) {
        if (b[i].lo != VA_ADDR) continue;
        VA_SIZE = b[i].hi - b[i].lo;
        VA_EXACT = 1;
        VA_GOT |= 1;
        va_done();
        return;
    }
    va_size_eval();
}
static void on_va_addr(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    if ((uint64_t)(uintptr_t)ctx != VA_GEN) return;
    VA_ADDR = ok ? strtoull(jstr(body, "result", "0"), NULL, 0) : 0;
    if (!VA_ADDR || dap_pid() <= 0) { va_size_eval(); return; }
    char cmd[96];
    snprintf(cmd, sizeof(cmd), "/usr/bin/malloc_history -q %d 0x%llx 2>&1", dap_pid(), (unsigned long long)VA_ADDR);
    prof_bg(cmd, on_va_hist, ctx);
}
void va_open(DVar *v, int direct) {
    G.va_var = v;
    G.va_hint[0] = 0;
    VA_GEN++;
    VA_GOT = VA_EXACT = 0;
    VA_DIRECT = direct;
    const char *ex = v->eval && *v->eval ? v->eval : v->name;
    if (!direct) {
        ov_open(OV_ARRAY);
        snprintf(G.ov_text, sizeof(G.ov_text), "%d", G.va_count);
        G.ov_len = (int)strlen(G.ov_text);
        G.va_auto = 1;
        ov_changed();
    }
    if (!ex || !v->type || !strchr(v->type, '*')) return;
    char e[600];
    snprintf(e, sizeof(e), "sizeof(*(%s))", ex);
    dap_evaluate(e, "watch", on_va, (void *)(uintptr_t)((VA_GEN << 1) | 1));
    snprintf(e, sizeof(e), "(unsigned long)(%s)", ex);
    dap_evaluate(e, "watch", on_va_addr, (void *)(uintptr_t)VA_GEN);
}
enum { MM_OPEN, MM_UP, MM_DOWN, MM_REFRESH };
static int MEMG;
static void on_mem(void *ctx, int ok, JVal *body, const char *m) {
    int mode = (int)((intptr_t)ctx & 15);
    if ((int)((intptr_t)ctx >> 4) != MEMG) return;
    G.mem_loading = 0;
    if (!ok || !body) {
        if (mode == MM_UP) G.mem_topfail = 1;
        else if (mode == MM_DOWN) G.mem_botfail = 1;
        else snprintf(G.mem_err, sizeof(G.mem_err), "%s", m ? m : "cannot read memory");
        app_post_wakeup();
        return;
    }
    uint64_t addr = strtoull(jstr(body, "address", "0"), NULL, 16);
    const char *data = jstr(body, "data", "");
    size_t cap = strlen(data) * 3 / 4 + 4;
    uint8_t *buf = xmalloc(cap);
    int64_t n = json_b64_decode(data, buf, (int64_t)cap);
    if (n <= 0) {
        free(buf);
        if (mode == MM_UP) G.mem_topfail = 1;
        else if (mode == MM_DOWN) G.mem_botfail = 1;
        else if (mode == MM_OPEN) snprintf(G.mem_err, sizeof(G.mem_err), "Nothing readable at 0x%llx", (unsigned long long)addr);
        app_post_wakeup();
        return;
    }
    if (mode == MM_UP && G.mem && addr + (uint64_t)n == G.mem_addr) {
        uint8_t *nb = xmalloc((size_t)(n + G.mem_len));
        memcpy(nb, buf, (size_t)n);
        memcpy(nb + n, G.mem, (size_t)G.mem_len);
        free(G.mem);
        G.mem = nb;
        G.mem_len += n;
        G.mem_addr = addr;
        G.mem_sy += (double)(n / G.mem_cols) * G.lh;
        free(buf);
    } else if (mode == MM_DOWN && G.mem && addr == G.mem_addr + (uint64_t)G.mem_len) {
        G.mem = xrealloc(G.mem, (size_t)(n + G.mem_len));
        memcpy(G.mem + G.mem_len, buf, (size_t)n);
        G.mem_len += n;
        free(buf);
    } else {
        if (mode == MM_REFRESH && G.mem) {
            free(MPREV);
            MPREV = G.mem;
            MPREV_LEN = G.mem_len;
            MPREV_ADDR = G.mem_addr;
        } else {
            free(G.mem);
            free(MPREV);
            MPREV = NULL;
            MPREV_LEN = 0;
        }
        G.mem = buf;
        G.mem_len = n;
        G.mem_addr = addr;
        G.mem_topfail = G.mem_botfail = 0;
        if (mode == MM_OPEN) G.mem_sy = (double)((G.mem_target - addr) / (uint64_t)G.mem_cols) * G.lh;
    }
    MxHist at = { MI.step, MI.prev_line, MI.line, MI.prev_file, 0, MI.single, 0, 0 };
    if (mode == MM_REFRESH && MPREV) mx_diff(MPREV_ADDR, MPREV, MPREV_LEN, G.mem_addr, G.mem, G.mem_len, &at);
    G.mem_err[0] = 0;
    mem_more();
    app_post_wakeup();
}
static void mem_read(uint64_t addr, int64_t count, int mode) {
    char ref[32];
    snprintf(ref, sizeof(ref), "0x%llx", (unsigned long long)addr);
    G.mem_loading = 1;
    dap_read_memory(ref, 0, count, on_mem, (void *)(intptr_t)(mode | (MEMG << 4)));
}
static void on_mem_eval(void *ctx, int ok, JVal *body, const char *m) {
    int mode = (int)((intptr_t)ctx & 15);
    if ((int)((intptr_t)ctx >> 4) != MEMG) return;
    const char *ref = ok ? jstr(body, "memoryReference", NULL) : NULL;
    const char *type = ok ? jstr(body, "type", "") : "";
    const char *res = ok ? jstr(body, "result", "") : "";
    uint64_t a = 0;
    if (ok && (strchr(type, '*') || strchr(type, '[')) && !strncmp(res, "0x", 2)) a = strtoull(res, NULL, 16);
    else if (ref) a = strtoull(ref, NULL, 16);
    if (!a) {
        if (mode == MM_OPEN) snprintf(G.mem_err, sizeof(G.mem_err), "“%s” has no address%s%s", G.mem_expr, m ? ": " : "", m ? m : "");
        app_post_wakeup();
        return;
    }
    if (mode == MM_REFRESH && a == G.mem_target && G.mem) { mem_read(G.mem_addr, G.mem_len, MM_REFRESH); return; }
    G.mem_target = a;
    G.mem_sel = (int64_t)a;
    G.mem_sel0 = (int64_t)a;
    if (mode == MM_OPEN && MI.open_len > 1) mx_select((int64_t)a, MI.open_len);
    if (mode == MM_OPEN) MI.open_len = 0;
    uint64_t start = a & ~(uint64_t)(G.mem_cols - 1);
    start = start >= 256 ? start - 256 : 0;
    mem_read(start, 4096, mode == MM_REFRESH && G.mem ? MM_REFRESH : MM_OPEN);
}
void mem_open(const char *expr) {
    if (!expr) return;
    char rx[40];
    for (int i = 0; i < MI.nmark; i++) {
        if (!MI.mark[i].addr || strcmp(MI.mark[i].name, expr)) continue;
        snprintf(rx, sizeof(rx), "0x%llx", (unsigned long long)MI.mark[i].addr);
        expr = rx;
        break;
    }
    mx_nav_push(expr);
    MEMG = (MEMG + 1) & 0xffffff;
    if (!G.mem_cols) G.mem_cols = 16;
    if (!G.mem_unit) G.mem_unit = 1;
    snprintf(G.mem_expr, sizeof(G.mem_expr), "%s", expr);
    G.mem_err[0] = 0;
    G.show_panel = 1;
    G.panel_tab = PT_MEMORY;
    G.mem_follow = strncmp(expr, "0x", 2) != 0;
    if (!dap_active()) { snprintf(G.mem_err, sizeof(G.mem_err), "Start debugging (⌘Y) to inspect memory"); return; }
    if (!strncmp(expr, "0x", 2)) {
        uint64_t a = strtoull(expr, NULL, 16);
        G.mem_target = a;
        G.mem_sel = G.mem_sel0 = (int64_t)a;
        if (MI.open_len > 1) mx_select((int64_t)a, MI.open_len);
        MI.open_len = 0;
        uint64_t start = a & ~(uint64_t)(G.mem_cols - 1);
        mem_read(start >= 256 ? start - 256 : start, 4096, MM_OPEN);
    } else dap_evaluate(expr, "watch", on_mem_eval, (void *)(intptr_t)(MM_OPEN | (MEMG << 4)));
}
static void on_owner(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    intptr_t c = (intptr_t)ctx;
    int gen = (int)(c >> 8), i = (int)((c >> 1) & 127), what = (int)(c & 1);
    if (gen != MOWN_GEN || i >= NMOWN || !ok || !body) return;
    const char *res = jstr(body, "result", "0");
    if (what == 0) MOWN[i].addr = strtoull(res, NULL, 0);
    else MOWN[i].size = strtoull(res, NULL, 0);
    mx_var_sizes();
    app_post_wakeup();
}
void mem_owners(void) {
    MOWN_GEN = (MOWN_GEN + 1) & 0xffff;
    NMOWN = 0;
    int ns;
    DVar *sc = dap_scopes(&ns);
    if (!ns || !sc[0].nkids) return;
    for (int i = 0; i < sc[0].nkids && NMOWN < (int)PAP_COUNTOF(MOWN); i++) {
        const char *nm = sc[0].kids[i].name;
        if (!nm || !*nm || strchr(nm, ' ') || strchr(nm, '[')) continue;
        MOwner *o = &MOWN[NMOWN];
        snprintf(o->name, sizeof(o->name), "%s", nm);
        o->addr = o->size = 0;
        char e[128];
        snprintf(e, sizeof(e), "&(%s)", nm);
        dap_evaluate(e, "watch", on_owner, (void *)(intptr_t)(((intptr_t)MOWN_GEN << 8) | (NMOWN << 1) | 0));
        snprintf(e, sizeof(e), "sizeof(%s)", nm);
        dap_evaluate(e, "watch", on_owner, (void *)(intptr_t)(((intptr_t)MOWN_GEN << 8) | (NMOWN << 1) | 1));
        NMOWN++;
    }
}
void mem_refresh(void) {
    if (!dap_active() || !G.mem_expr[0]) return;
    if (G.mem_follow) dap_evaluate(G.mem_expr, "watch", on_mem_eval, (void *)(intptr_t)(MM_REFRESH | (MEMG << 4)));
    else if (G.mem) mem_read(G.mem_addr, G.mem_len, MM_REFRESH);
}
void mem_more(void) {
    if (!G.mem || G.mem_loading || !dap_active() || G.mem_len >= (1 << 20)) return;
    double rows = (double)(G.mem_len / G.mem_cols), view = G.r_con.h;
    if (G.mem_sy < 3 * G.lh && !G.mem_topfail && G.mem_addr >= 4096) mem_read(G.mem_addr - 4096, 4096, MM_UP);
    else if (G.mem_sy + view > (rows - 3) * G.lh && !G.mem_botfail) mem_read(G.mem_addr + (uint64_t)G.mem_len, 4096, MM_DOWN);
}
int64_t mem_hit(double x, double y) {
    if (!G.mem || G.mem_pitch <= 0) return -1;
    int64_t row = (int64_t)floor((y - G.mem_gy + G.mem_sy) / G.lh);
    if (row < 0 || row * G.mem_cols >= G.mem_len) return -1;
    for (int c = 0; c < G.mem_ncol; c++) {
        if (x < G.mem_colx[c] - G.cw * 0.5 || x >= G.mem_colx[c] + G.mem_colw[c]) continue;
        int64_t cell = (int64_t)floor((x - G.mem_colx[c] + G.cw * 0.5) / G.mem_colp[c]), sz = G.mem_col_size[c];
        if (cell < 0 || cell * sz >= G.mem_cols) return -1;
        int64_t i = row * G.mem_cols + cell * sz;
        G.mem_hitcol = c;
        return i < G.mem_len ? (int64_t)G.mem_addr + i : -1;
    }
    return -1;
}
void mem_col_use(int c) {
    if (c < 0 || c >= G.mem_ncol || G.mem_col_kind[c] >= MXK_ASCII) return;
    G.mem_unit = G.mem_col_size[c];
    G.mem_kind = G.mem_col_kind[c];
}
void mem_col_menu(int c, double x, double y) {
    MItem m[40];
    char lab[20][80];
    int n = 0, add = c < 0;
    if (!add) m[n++] = (MItem){ ">Show As", 0, 1 };
    for (int i = 0; i < 17; i++) {
        int on = !add && G.mem_col_size[c] == MX_FMTS[i].size && G.mem_col_kind[c] == MX_FMTS[i].kind;
        snprintf(lab[i], sizeof(lab[0]), "%s%s", on ? "✓ " : "", MX_FMTS[i].menu);
        m[n++] = (MItem){ lab[i], 100 + i, 1 };
        if (i == 3 || i == 7 || i == 11 || i == 13 || i == 14) m[n++] = (MItem){ "-", 0, 0 };
    }
    if (!add) {
        m[n++] = (MItem){ "<", 0, 1 };
        m[n++] = (MItem){ "-", 0, 0 };
        m[n++] = (MItem){ "Move Left", 1, c > 0 };
        m[n++] = (MItem){ "Move Right", 2, c + 1 < G.mem_ncol };
        m[n++] = (MItem){ "Remove Column", 3, G.mem_ncol > 1 };
    }
    int a = pop_menu(m, n, x, y);
    if (a >= 100 && a < 117) {
        const MxFmt *f = &MX_FMTS[a - 100];
        if (add) {
            if (G.mem_ncol >= 8) { msg("Up to 8 columns"); return; }
            c = G.mem_ncol++;
        }
        G.mem_col_size[c] = f->size;
        G.mem_col_kind[c] = f->kind;
        mem_col_use(c);
    } else if (a == 1 || a == 2) {
        int o = a == 1 ? c - 1 : c + 1, ts = G.mem_col_size[c], tk = G.mem_col_kind[c];
        G.mem_col_size[c] = G.mem_col_size[o];
        G.mem_col_kind[c] = G.mem_col_kind[o];
        G.mem_col_size[o] = ts;
        G.mem_col_kind[o] = tk;
    } else if (a == 3) {
        memmove(G.mem_col_size + c, G.mem_col_size + c + 1, sizeof(int) * (size_t)(G.mem_ncol - c - 1));
        memmove(G.mem_col_kind + c, G.mem_col_kind + c + 1, sizeof(int) * (size_t)(G.mem_ncol - c - 1));
        G.mem_ncol--;
    }
}
void mem_write_cmd(const char *text) {
    if (!dap_active() || run_state() != RS_PAUSED || G.mem_sel < 0) { msg("Pause the program in the debugger to change memory"); return; }
    char cmd[1400];
    const char *t = text;
    while (*t == ' ') t++;
    int bytes = strchr(t, ' ') != NULL || (strlen(t) == 2 && isxdigit((unsigned char)t[0]) && isxdigit((unsigned char)t[1]) && G.mem_unit == 1 && G.mem_kind == 0);
    if (bytes) {
        int k = snprintf(cmd, sizeof(cmd), "`memory write -s 1 -f x 0x%llx", (unsigned long long)G.mem_sel);
        char tmp[1024];
        snprintf(tmp, sizeof(tmp), "%s", t);
        for (char *save = NULL, *b = strtok_r(tmp, " ,", &save); b && k < (int)sizeof(cmd) - 8; b = strtok_r(NULL, " ,", &save))
            k += snprintf(cmd + k, sizeof(cmd) - (size_t)k, " %s%s", strncmp(b, "0x", 2) ? "0x" : "", b);
    } else {
        const char *f = G.mem_kind == 3 && G.mem_unit >= 4 ? "f" : t[0] == '-' || G.mem_kind == 2 ? "d" : !strncmp(t, "0x", 2) || G.mem_kind == 0 ? "x" : "u";
        snprintf(cmd, sizeof(cmd), "`memory write -s %d -f %s 0x%llx %s", G.mem_unit, f, (unsigned long long)G.mem_sel, t);
    }
    dap_evaluate(cmd, "repl", NULL, NULL);
    mem_read(G.mem_addr, G.mem_len, MM_REFRESH);
    dap_select_frame(dap_selected_frame());
    dap_refresh_watches();
    msg("Memory at 0x%llx set to %s", (unsigned long long)G.mem_sel, t);
}
static void mem_copy(int c_array) {
    if (!G.mem || G.mem_sel < 0) return;
    int64_t a = PAP_MIN(G.mem_sel, G.mem_sel0), b = PAP_MAX(G.mem_sel, G.mem_sel0) + G.mem_unit - 1;
    a = PAP_MAX(a, (int64_t)G.mem_addr);
    b = PAP_MIN(b, (int64_t)G.mem_addr + G.mem_len - 1);
    if (b < a) return;
    size_t n = (size_t)(b - a + 1), cap = n * 6 + 16, k = 0;
    char *s = xmalloc(cap);
    if (c_array) k += (size_t)snprintf(s + k, cap - k, "{ ");
    for (int64_t i = a; i <= b; i++) k += (size_t)snprintf(s + k, cap - k, c_array ? "0x%02x%s" : "%02x%s", G.mem[i - (int64_t)G.mem_addr], i < b ? (c_array ? ", " : " ") : "");
    if (c_array) k += (size_t)snprintf(s + k, cap - k, " }");
    plat_clipboard_set(s, k);
    free(s);
    msg("%zu byte%s copied%s", n, n == 1 ? "" : "s", c_array ? " as a C array" : " as hex");
}
static uint64_t MXG;
static int mx_live(void *ctx) { return (uint64_t)(uintptr_t)ctx == MXG && dap_active(); }
static const char *mx_image(void) {
    const char *p = dap_program(), *s = strrchr(p, '/');
    return s ? s + 1 : p;
}
static uint8_t *mx_b64(JVal *body, int64_t *n, uint64_t *addr) {
    *addr = strtoull(jstr(body, "address", "0"), NULL, 16);
    const char *data = jstr(body, "data", "");
    size_t cap = strlen(data) * 3 / 4 + 4;
    uint8_t *buf = xmalloc(cap);
    *n = json_b64_decode(data, buf, (int64_t)cap);
    if (*n > 0) return buf;
    free(buf);
    return NULL;
}
static void mx_frames(void) {
    MI.nfr = 0;
    if (!MI.stack || !MI.fp) return;
    const DFrame *f;
    int nf = dap_frames(&f), sel = dap_selected_frame();
    uint64_t lo = MI.sp, fp = MI.fp, end = MI.stack_addr + (uint64_t)MI.stack_len;
    for (int i = 0; i < 32 && fp >= lo && fp >= MI.stack_addr && fp + 16 <= end; i++) {
        MxFrame *x = &MI.fr[MI.nfr++];
        uint64_t saved = mx_load(MI.stack + (fp - MI.stack_addr), 8, 0);
        x->lo = lo;
        x->fp = fp;
        x->ret = mx_load(MI.stack + (fp + 8 - MI.stack_addr), 8, 0) & 0x0000ffffffffffffull;
        int k = sel + i;
        snprintf(x->name, sizeof(x->name), "%s", k >= 0 && k < nf && f[k].name ? f[k].name : "?");
        x->line = k + 1 < nf ? f[k + 1].line : 0;
        lo = fp + 16;
        if (saved <= fp) break;
        fp = saved;
    }
}
static void on_mx_stack(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    int64_t n = 0;
    uint64_t a = 0;
    uint8_t *buf = mx_live(ctx) && ok && body ? mx_b64(body, &n, &a) : NULL;
    if (!buf) return;
    MxHist at = { MI.step, MI.prev_line, MI.line, MI.prev_file, 0, MI.single, 0, 0 };
    mx_diff(MI.stack_addr, MI.stack, MI.stack_len, a, buf, n, &at);
    free(MI.stack);
    MI.stack = buf;
    MI.stack_addr = a;
    MI.stack_len = n;
    mx_frames();
    app_post_wakeup();
}
static void on_mx_regs(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    uint64_t sp, fp;
    if (!mx_live(ctx) || !ok || !mx_parse_regs(jstr(body, "result", ""), &sp, &fp)) return;
    MI.sp = sp;
    MI.fp = fp;
    int r = mx_region_at(MI.reg, MI.nreg, sp);
    MI.stack_lo = r >= 0 ? MI.reg[r].lo : sp;
    MI.stack_hi = r >= 0 ? MI.reg[r].hi : sp + 65536;
    char ref[32];
    snprintf(ref, sizeof(ref), "0x%llx", (unsigned long long)sp);
    dap_read_memory(ref, 0, (int64_t)PAP_MIN(MI.stack_hi - sp, (uint64_t)65536), on_mx_stack, ctx);
}
static void on_mx_regions(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    if (mx_live(ctx) && ok) MI.nreg = mx_parse_regions(jstr(body, "result", ""), MI.reg, (int)PAP_COUNTOF(MI.reg));
}
static void mx_var_sizes(void) {
    for (int i = 0; i < MI.nvar; i++) {
        MxVar *v = &MI.var[i];
        if (v->depth == 1 && !mx_type_size(v->type)) v->size = 0;
        for (int k = 0; !v->depth && k < NMOWN; k++) if (MOWN[k].size && !strcmp(MOWN[k].name, v->name)) v->size = MOWN[k].size;
    }
    mx_fill_sizes(MI.var, MI.nvar);
}
static void on_mx_vars(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    if (!mx_live(ctx) || !ok) return;
    MI.nvar = mx_parse_vars(jstr(body, "result", ""), MI.var, (int)PAP_COUNTOF(MI.var));
    mx_var_sizes();
    app_post_wakeup();
}
static void on_mark_eval(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    intptr_t i = (intptr_t)ctx;
    if (i >= 0 && i < MI.nmark && ok) MI.mark[i].addr = strtoull(jstr(body, "result", "0"), NULL, 0);
}
void mx_reset(void) {
    free(MI.stack);
    free(MI.snap);
    free(MI.blk);
    free(MI.arr_text);
    int be = MI.be, nm = 0;
    MxMark mk[32];
    for (int i = 0; i < MI.nmark; i++) if (MI.mark[i].expr[0]) { mk[nm] = MI.mark[i]; mk[nm++].addr = 0; }
    memset(&MI, 0, sizeof(MI));
    MI.be = be;
    MI.nmark = nm;
    memcpy(MI.mark, mk, sizeof(MxMark) * (size_t)nm);
    mx_hist_clear();
    MXG++;
    free(G.mem);
    free(MPREV);
    G.mem = MPREV = NULL;
    G.mem_len = MPREV_LEN = 0;
    G.mem_err[0] = 0;
    if (!G.mem_follow) G.mem_expr[0] = 0;
}
void mx_stop(void) {
    if (dap_stops() != MI.last_stops) {
        MI.last_stops = dap_stops();
        const DFrame *f;
        int nf = dap_frames(&f);
        MI.prev_line = MI.line;
        MI.prev_file = MI.file;
        MI.line = nf ? f[0].line : 0;
        MI.file = nf && f[0].path ? mx_file_id(f[0].path) : -1;
        MI.single = dap_last_step() == 0 || dap_last_step() == 1;
        MI.step++;
        for (int i = 0; MI.step == 1 && i < MI.nmark; i++) dap_evaluate(MI.mark[i].expr, "watch", on_mark_eval, (void *)(intptr_t)i);
        int wp = dap_stop_wp();
        for (int i = 0; wp && i < MI.nwp; i++) {
            if (MI.wp[i].id != wp) continue;
            char e[32];
            snprintf(e, sizeof(e), "0x%llx", (unsigned long long)MI.wp[i].addr);
            MI.open_len = MI.wp[i].size;
            mem_open(e);
        }
    }
    MXG++;
    MI.pid = dap_pid();
    MI.where_addr = 0;
    void *g = (void *)(uintptr_t)MXG;
    dap_evaluate("`memory region --all", "repl", on_mx_regions, g);
    dap_evaluate("`register read sp fp", "repl", on_mx_regs, g);
    dap_evaluate("`frame variable -L -T -D 1", "repl", on_mx_vars, g);
    if (MI.heap) mx_heap_load();
    if (MI.arr_kind == 2) mx_arr_load();
}
static int mx_frame_of(uint64_t a) {
    for (int i = 0; i < MI.nfr; i++) if (a >= MI.fr[i].lo && a < MI.fr[i].fp + 16) return i;
    return -1;
}
void mx_quick(uint64_t a, char *out, size_t cap) {
    out[0] = 0;
    if (MI.stack_hi && a >= MI.stack_lo && a < MI.stack_hi) {
        int fi = mx_frame_of(a);
        if (a < MI.sp) snprintf(out, cap, "Stack · below sp — free space the next call will use");
        else if (fi >= 0) snprintf(out, cap, "Stack · frame #%d %s", fi + dap_selected_frame(), MI.fr[fi].name);
        else snprintf(out, cap, "Stack");
        return;
    }
    int r = mx_region_at(MI.reg, MI.nreg, a);
    if (r < 0) { if (MI.nreg) snprintf(out, cap, "Unmapped — reading or writing here crashes the program"); return; }
    const MxRegion *g = &MI.reg[r];
    if (!strcmp(g->name, "__TEXT")) snprintf(out, cap, "Code (%s)", g->perm);
    else if (g->name[0]) snprintf(out, cap, "Global data (%s %s)", g->name, g->perm);
    else if (!strcmp(g->perm, "rw-")) snprintf(out, cap, "Heap");
    else snprintf(out, cap, "Mapped memory %s", g->perm);
}
static void mx_block_text(const char *out, uint64_t a, char *w, size_t cap) {
    MxBlock b[8];
    int n = mx_parse_blocks(out, mx_image(), b, 8), k = -1;
    for (int i = 0; i < n; i++) if (a >= b[i].lo && a < b[i].hi) k = i;
    if (k >= 0 && a == b[k].lo) snprintf(w, cap, "Heap · block of %llu bytes · malloc at %s", (unsigned long long)(b[k].hi - b[k].lo), b[k].where);
    else if (k >= 0) snprintf(w, cap, "Heap · byte %llu of a %llu-byte block · malloc at %s", (unsigned long long)(a - b[k].lo), (unsigned long long)(b[k].hi - b[k].lo), b[k].where);
    else if (strstr(out, "FREE ") || strstr(out, "FREE\t")) snprintf(w, cap, "Heap · freed block — using it is a use-after-free bug");
    else if (strstr(out, "ALLOC 0x")) snprintf(w, cap, "Heap · a block the system allocated");
    else if (strstr(out, "MallocStackLogging")) snprintf(w, cap, "Heap (turn the sanitizer off to see where blocks are allocated)");
    else mx_quick(a, w, cap);
}
void mx_where_heap(void *ctx, char *out) {
    uint64_t a = (uint64_t)(uintptr_t)ctx;
    MI.where_busy = 0;
    if (a == MI.where_addr) { mx_block_text(out, a, MI.where, sizeof(MI.where)); app_post_wakeup(); }
    if (MI.where_pending) {
        uint64_t p = MI.where_pending;
        MI.where_pending = 0;
        MI.where_addr = 0;
        app_mem_where(p);
    }
}
void on_mx_lookup(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    uint64_t a = (uint64_t)(uintptr_t)ctx;
    if (a != MI.where_addr) return;
    if (!ok || !mx_parse_lookup(jstr(body, "result", ""), MI.where, sizeof(MI.where))) mx_quick(a, MI.where, sizeof(MI.where));
    app_post_wakeup();
}
static void mx_name_at(uint64_t a, char *out, size_t cap) {
    int best = -1;
    for (int i = 0; i < MI.nvar; i++) {
        const MxVar *v = &MI.var[i];
        if (v->size && a >= v->addr && a < v->addr + v->size && (best < 0 || v->depth > MI.var[best].depth)) best = i;
    }
    if (best >= 0 && a == MI.var[best].addr) snprintf(out, cap, "%s", MI.var[best].name);
    else if (best >= 0) snprintf(out, cap, "%s + %llu", MI.var[best].name, (unsigned long long)(a - MI.var[best].addr));
    else snprintf(out, cap, "0x%llx", (unsigned long long)a);
}
static void hov_bytes(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    uintptr_t c = (uintptr_t)ctx;
    int64_t n = 0;
    uint64_t a = 0;
    uint8_t *buf = (c >> 1) == MI.hov.gen && ok && body ? mx_b64(body, &n, &a) : NULL;
    if (!buf) return;
    if (c & 1) {
        MI.hov.npb = (int)PAP_MIN(n, (int64_t)64);
        memcpy(MI.hov.pb, buf, (size_t)MI.hov.npb);
    } else {
        MI.hov.nb = (int)PAP_MIN(n, (int64_t)64);
        memcpy(MI.hov.b, buf, (size_t)MI.hov.nb);
        MI.hov.ok = 1;
    }
    free(buf);
    plat_redraw();
}
static void hov_pwhere(void *ctx, char *out) {
    if ((uint64_t)(uintptr_t)ctx != MI.hov.gen) return;
    mx_block_text(out, MI.hov.ptr, MI.hov.pwhere, sizeof(MI.hov.pwhere));
    plat_redraw();
}
static void hov_read(void) {
    if (MI.hov.wait || !MI.hov.addr || !MI.hov.size || MI.hov.nb) return;
    char ref[32];
    snprintf(ref, sizeof(ref), "0x%llx", (unsigned long long)MI.hov.addr);
    dap_read_memory(ref, 0, (int64_t)PAP_MIN(MI.hov.size, (uint64_t)64), hov_bytes, (void *)(uintptr_t)(MI.hov.gen << 1));
    mx_quick(MI.hov.addr, MI.hov.where, sizeof(MI.hov.where));
    if (!MI.hov.ptr) return;
    snprintf(ref, sizeof(ref), "0x%llx", (unsigned long long)MI.hov.ptr);
    dap_read_memory(ref, 0, (int64_t)(MI.hov.psize > 1 ? PAP_MIN(MI.hov.psize, (uint64_t)64) : 64), hov_bytes, (void *)(uintptr_t)((MI.hov.gen << 1) | 1));
    mx_quick(MI.hov.ptr, MI.hov.pwhere, sizeof(MI.hov.pwhere));
    int r = mx_region_at(MI.reg, MI.nreg, MI.hov.ptr);
    if (r >= 0 && !MI.reg[r].name[0] && strncmp(MI.hov.pwhere, "Stack", 5) && MI.pid > 0) {
        char cmd[96];
        snprintf(cmd, sizeof(cmd), "/usr/bin/malloc_history -q %d 0x%llx 2>&1", MI.pid, (unsigned long long)MI.hov.ptr);
        prof_bg(cmd, hov_pwhere, (void *)(uintptr_t)MI.hov.gen);
    }
}
static void on_hov_size(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    uintptr_t c = (uintptr_t)ctx;
    if ((c >> 1) != MI.hov.gen) return;
    uint64_t sz = ok ? strtoull(jstr(body, "result", "0"), NULL, 0) : 0;
    if (c & 1) MI.hov.psize = sz;
    else MI.hov.size = sz;
    if ((c & 1) == (uintptr_t)MI.hov.pf && MI.hov.nf) {
        MI.hov.f[0].size = sz;
        for (int i = 1; i < MI.hov.nf; i++) if (!mx_type_size(MI.hov.f[i].type)) MI.hov.f[i].size = 0;
        mx_fill_sizes(MI.hov.f, MI.hov.nf);
    }
    if (c & 1) MI.hov.wait = 0;
    hov_read();
}
static void on_hov_addr(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    if ((uint64_t)(uintptr_t)ctx != MI.hov.gen || !ok) return;
    MI.hov.addr = strtoull(jstr(body, "result", "0"), NULL, 0);
    hov_read();
}
static void on_hov_vars(void *ctx, int ok, JVal *body, const char *m) {
    (void)m;
    uintptr_t c = (uintptr_t)ctx;
    if ((c >> 1) != MI.hov.gen) return;
    MxVar v[24];
    int n = ok ? mx_parse_vars(jstr(body, "result", ""), v, 24) : 0;
    char e[300];
    if (!(c & 1)) {
        if (!n) {
            snprintf(e, sizeof(e), "(void *)&(%s)", MI.hov.expr);
            dap_evaluate(e, "watch", on_hov_addr, (void *)(uintptr_t)MI.hov.gen);
            return;
        }
        MI.hov.addr = v[0].addr;
        snprintf(MI.hov.type, sizeof(MI.hov.type), "%s", v[0].type);
        const char *star = strrchr(v[0].type, '*');
        if (star && !strncmp(v[0].value, "0x", 2)) {
            MI.hov.ptr = strtoull(v[0].value, NULL, 16);
            char pt[64];
            snprintf(pt, sizeof(pt), "%.*s", (int)(star - v[0].type), v[0].type);
            size_t k = strlen(pt);
            while (k && pt[k - 1] == ' ') pt[--k] = 0;
            if (MI.hov.ptr && strcmp(pt, "void") && strcmp(pt, "const void") && !strstr(pt, "(")) {
                MI.hov.wait = 1;
                snprintf(e, sizeof(e), "sizeof(*(%s))", MI.hov.expr);
                dap_evaluate(e, "watch", on_hov_size, (void *)(uintptr_t)((MI.hov.gen << 1) | 1));
                if (!mx_type_size(pt) && !strstr(pt, "char")) {
                    snprintf(e, sizeof(e), "`frame variable -L -T -D 1 -- *%s", MI.hov.expr);
                    dap_evaluate(e, "repl", on_hov_vars, (void *)(uintptr_t)((MI.hov.gen << 1) | 1));
                }
            }
        } else if (n > 1) {
            MI.hov.nf = n;
            memcpy(MI.hov.f, v, sizeof(MxVar) * (size_t)n);
            MI.hov.f[0].size = MI.hov.size;
            mx_fill_sizes(MI.hov.f, n);
        }
    } else if (n > 1) {
        MI.hov.pf = 1;
        MI.hov.nf = n;
        memcpy(MI.hov.f, v, sizeof(MxVar) * (size_t)n);
        MI.hov.f[0].size = MI.hov.psize;
        mx_fill_sizes(MI.hov.f, n);
    }
    hov_read();
}
void hov_start(const char *expr) {
    memset(&MI.hov, 0, sizeof(MI.hov));
    MI.hov.gen = hover_gen;
    snprintf(MI.hov.expr, sizeof(MI.hov.expr), "%s", expr);
    char e[300];
    snprintf(e, sizeof(e), "`frame variable -L -T -D 1 -- %s", expr);
    dap_evaluate(e, "repl", on_hov_vars, (void *)(uintptr_t)(hover_gen << 1));
    snprintf(e, sizeof(e), "sizeof(%s)", expr);
    dap_evaluate(e, "watch", on_hov_size, (void *)(uintptr_t)(hover_gen << 1));
}
void hov_open(void) {
    if (!MI.hov.addr) return;
    G.hover_visible = 0;
    MI.open_len = (int)PAP_MIN(MI.hov.ptr ? MI.hov.psize : MI.hov.size, (uint64_t)4096);
    char e[300];
    snprintf(e, sizeof(e), "%s", MI.hov.expr);
    mem_open(e);
}
static void mx_nav_push(const char *expr) {
    if (MI.navigating || !*expr || (MI.nnav && !strcmp(MI.nav[MI.inav].expr, expr))) return;
    if (MI.nnav) MI.nnav = MI.inav + 1;
    if (MI.nnav >= 32) { memmove(MI.nav, MI.nav + 1, sizeof(MxNav) * 31); MI.nnav = 31; }
    snprintf(MI.nav[MI.nnav].expr, sizeof(MI.nav[0].expr), "%s", expr);
    MI.inav = MI.nnav++;
}
void mx_nav(int dir) {
    int i = MI.inav + dir;
    if (i < 0 || i >= MI.nnav) return;
    MI.inav = i;
    MI.navigating = 1;
    char e[160];
    snprintf(e, sizeof(e), "%s", MI.nav[i].expr);
    mem_open(e);
    MI.navigating = 0;
}
static void mx_select(int64_t a, int64_t len) {
    int u = PAP_MAX(G.mem_unit, 1);
    G.mem_sel0 = a;
    G.mem_sel = len >= u ? a + len - u : a;
    if (!G.mem || a < (int64_t)G.mem_addr || a >= (int64_t)G.mem_addr + G.mem_len) return;
    double row = (double)((a - (int64_t)G.mem_addr) / PAP_MAX(G.mem_cols, 8)) * G.lh;
    if (row < G.mem_sy || row > G.mem_sy + G.r_con.h - 4 * G.lh) G.mem_sy = PAP_MAX(0.0, row - 3 * G.lh);
}
void mx_find_go(int dir) {
    snprintf(MI.find, sizeof(MI.find), "%s", G.ov_text);
    MI.patn = mx_pattern(MI.find, PAP_MAX(G.mem_unit, 1), MI.be, MI.pat, (int)sizeof(MI.pat));
    MI.nmatch = G.mem && MI.patn ? mx_count(G.mem, G.mem_len, MI.pat, MI.patn) : 0;
    if (!MI.nmatch) return;
    int64_t cur = PAP_MIN(G.mem_sel, G.mem_sel0) - (int64_t)G.mem_addr;
    if (cur < 0 || cur >= G.mem_len) cur = -1;
    int64_t i = mx_find(G.mem, G.mem_len, MI.pat, MI.patn, dir ? cur : cur - 1, dir < 0 ? -1 : 1);
    if (i >= 0) mx_select((int64_t)G.mem_addr + i, MI.patn);
}
static void on_mwp(void *ctx, int ok, JVal *body, const char *m) {
    intptr_t i = (intptr_t)ctx;
    const char *r = ok ? jstr(body, "result", "") : (m ? m : "error");
    int id = dap_wp_id(r);
    if (i < 0 || i >= MI.nwp) return;
    if (ok && id && strstr(r, "created")) {
        MI.wp[i].id = id;
        dap_wp_name(MI.wp[i].id, MI.wp[i].name);
        msg("Watchpoint %d on %s — the program stops right after a line changes these %d byte%s", MI.wp[i].id, MI.wp[i].name, MI.wp[i].size, MI.wp[i].size == 1 ? "" : "s");
    } else {
        msg("Could not set a watchpoint: %.200s", r);
        MI.wp[i] = MI.wp[--MI.nwp];
    }
    app_post_wakeup();
}
static int mx_wp_at(uint64_t a) {
    for (int i = 0; i < MI.nwp; i++) if (a >= MI.wp[i].addr && a < MI.wp[i].addr + (uint64_t)MI.wp[i].size) return i;
    return -1;
}
static void mx_wp_toggle(void) {
    int64_t a0 = PAP_MIN(G.mem_sel, G.mem_sel0), len = llabs(G.mem_sel - G.mem_sel0) + PAP_MAX(G.mem_unit, 1);
    int k = mx_wp_at((uint64_t)a0);
    char cmd[128];
    if (k >= 0) {
        snprintf(cmd, sizeof(cmd), "`watchpoint delete %d", MI.wp[k].id);
        if (MI.wp[k].id) dap_evaluate(cmd, "repl", NULL, NULL);
        msg("Watchpoint on %s removed", MI.wp[k].name);
        MI.wp[k] = MI.wp[--MI.nwp];
        return;
    }
    if (len > 8 || MI.nwp >= 16) { msg("A watchpoint covers at most 8 bytes — select fewer"); return; }
    int sz = 1;
    while (sz < len) sz *= 2;
    MxWatch *w = &MI.wp[MI.nwp];
    w->id = 0;
    w->addr = (uint64_t)a0;
    w->size = sz;
    mx_name_at((uint64_t)a0, w->name, sizeof(w->name));
    snprintf(cmd, sizeof(cmd), "`watchpoint set expression -w write -s %d -- 0x%llx", sz, (unsigned long long)a0);
    dap_evaluate(cmd, "repl", on_mwp, (void *)(intptr_t)MI.nwp);
    MI.nwp++;
}
void mx_snap(int take) {
    free(MI.snap);
    MI.snap = NULL;
    MI.snap_len = 0;
    if (!take || !G.mem) { msg("Stopped comparing with the snapshot"); return; }
    MI.snap = xmalloc((size_t)G.mem_len);
    memcpy(MI.snap, G.mem, (size_t)G.mem_len);
    MI.snap_addr = G.mem_addr;
    MI.snap_len = G.mem_len;
    msg("Snapshot of %lld bytes — step or continue: bytes that differ from it turn orange", (long long)G.mem_len);
}
static void mx_heap_hist(void *ctx, char *out) {
    if ((uint64_t)(uintptr_t)ctx != MXG) { MI.heap_busy = 0; return; }
    MI.heap_busy = 0;
    free(MI.blk);
    MI.blk = xcalloc(2048, sizeof(MxBlock));
    MI.nblk = mx_parse_blocks(out, mx_image(), MI.blk, 2048);
    qsort(MI.blk, (size_t)MI.nblk, sizeof(MxBlock), blk_cmp);
    if (MI.nblk) MI.heap_msg[0] = 0;
    else if (strstr(out, "MallocStackLogging") || strstr(out, "stack logging")) snprintf(MI.heap_msg, sizeof(MI.heap_msg), "Where blocks come from needs MallocStackLogging, which is off while a sanitizer is on");
    else snprintf(MI.heap_msg, sizeof(MI.heap_msg), "%s has no malloc blocks right now", mx_image());
    app_post_wakeup();
}
static void mx_heap_list(void *ctx, char *out) {
    static uint64_t a[1200];
    int n = mx_parse_heap(out, a, 1200);
    if (!n || (uint64_t)(uintptr_t)ctx != MXG) {
        MI.heap_busy = 0;
        if (!n) snprintf(MI.heap_msg, sizeof(MI.heap_msg), "heap: %.150s", out[0] ? out : "no output");
        app_post_wakeup();
        return;
    }
    size_t cap = (size_t)n * 20 + 128, k;
    char *cmd = xmalloc(cap);
    k = (size_t)snprintf(cmd, cap, "/usr/bin/malloc_history -q %d", MI.pid);
    for (int i = 0; i < n && k + 24 < cap; i++) k += (size_t)snprintf(cmd + k, cap - k, " 0x%llx", (unsigned long long)a[i]);
    snprintf(cmd + k, cap - k, " 2>&1");
    prof_bg(cmd, mx_heap_hist, ctx);
    free(cmd);
}
void mx_heap_load(void) {
    if (MI.heap_busy) return;
    if (!dap_active() || MI.pid <= 0 || run_state() != RS_PAUSED) { snprintf(MI.heap_msg, sizeof(MI.heap_msg), "Stop the program in the debugger to list its malloc blocks"); return; }
    MI.heap_busy = 1;
    snprintf(MI.heap_msg, sizeof(MI.heap_msg), "Listing malloc blocks…");
    char cmd[96];
    snprintf(cmd, sizeof(cmd), "/usr/bin/heap -q -addresses=all %d 2>&1", MI.pid);
    prof_bg(cmd, mx_heap_list, (void *)(uintptr_t)MXG);
}
static void on_mx_arr(void *ctx, int ok, JVal *body, const char *m) {
    if (!mx_live(ctx)) return;
    free(MI.arr_text);
    MI.arr_text = xstrdup(ok ? jstr(body, "result", "") : (m ? m : "error"));
    app_post_wakeup();
}
static void mx_arr_load(void) {
    if (MI.arr_kind != 2 || !G.mem) return;
    char cmd[200];
    snprintf(cmd, sizeof(cmd), "`memory read -t %s -c %d 0x%llx", MI.arr_type, MI.arr_n, (unsigned long long)PAP_MIN(G.mem_sel, G.mem_sel0));
    dap_evaluate(cmd, "repl", on_mx_arr, (void *)(uintptr_t)MXG);
}
static void mx_arr_menu(double x, double y) {
    MItem m[40];
    char lab[16][64];
    int n = 0, ns = 0, si[16];
    for (int i = 0; i < 11; i++) m[n++] = (MItem){ MX_TYPES[i].name, 100 + i, 1 };
    for (int i = 0; i < MI.nvar && ns < 16; i++) {
        const MxVar *v = &MI.var[i];
        if (v->depth || strchr(v->type, '*') || strchr(v->type, '[') || mx_type_size(v->type) || !v->size) continue;
        int dup = 0;
        for (int k = 0; k < ns; k++) dup |= !strcmp(lab[k], v->type);
        if (dup) continue;
        if (!ns) m[n++] = (MItem){ "-", 0, 0 };
        snprintf(lab[ns], sizeof(lab[0]), "%s", v->type);
        si[ns] = i;
        m[n++] = (MItem){ lab[ns], 200 + ns, 1 };
        ns++;
    }
    int a = pop_menu(m, n, x, y);
    int64_t len = llabs(G.mem_sel - G.mem_sel0) + PAP_MAX(G.mem_unit, 1);
    if (a >= 100 && a < 111) {
        const MxType *t = &MX_TYPES[a - 100];
        free(MI.arr_text);
        MI.arr_text = NULL;
        MI.arr_kind = 1;
        MI.arr_size = t->size;
        snprintf(MI.arr_type, sizeof(MI.arr_type), "%s", t->name);
        MI.arr_n = (int)PAP_CLAMP(len >= 2 * t->size ? len / t->size : 16, 1, 4096);
    } else if (a >= 200 && a < 200 + ns) {
        const MxVar *v = &MI.var[si[a - 200]];
        MI.arr_kind = 2;
        MI.arr_size = (int)v->size;
        snprintf(MI.arr_type, sizeof(MI.arr_type), "%s", v->type);
        MI.arr_n = (int)PAP_CLAMP(len >= 2 * (int64_t)v->size ? len / (int64_t)v->size : 4, 1, 256);
        mx_arr_load();
    }
}
void mx_mark_add(const char *name) {
    if (!*name || !G.mem) return;
    uint64_t a = (uint64_t)PAP_MIN(G.mem_sel, G.mem_sel0);
    int k = 0;
    while (k < MI.nmark && strcmp(MI.mark[k].name, name)) k++;
    if (k == MI.nmark) { if (MI.nmark >= 32) { msg("Up to 32 bookmarks"); return; } MI.nmark++; }
    MxMark *b = &MI.mark[k];
    snprintf(b->name, sizeof(b->name), "%s", name);
    b->addr = a;
    b->expr[0] = 0;
    for (int i = 0; i < MI.nvar; i++) {
        const MxVar *v = &MI.var[i];
        if (!v->depth && v->size && a >= v->addr && a < v->addr + v->size) snprintf(b->expr, sizeof(b->expr), "(void *)((char *)&(%s) + %llu)", v->name, (unsigned long long)(a - v->addr));
    }
    msg("Bookmark “%s” at 0x%llx — type its name in Go to to come back", name, (unsigned long long)a);
}
void mx_more_menu(double x, double y) {
    char lab[48][96];
    MItem m[48];
    int n = 0;
    static const int cols[3] = { 8, 16, 32 };
    for (int i = 0; i < 3; i++) { snprintf(lab[n], sizeof(lab[0]), "%s%d Columns", G.mem_cols == cols[i] ? "✓ " : "", cols[i]); m[n] = (MItem){ lab[n], 10 + i, 1 }; n++; }
    m[n++] = (MItem){ "-", 0, 0 };
    snprintf(lab[n], sizeof(lab[0]), "%sLittle-Endian (Apple, Intel)", MI.be ? "" : "✓ "); m[n] = (MItem){ lab[n], 20, 1 }; n++;
    snprintf(lab[n], sizeof(lab[0]), "%sBig-Endian (network order)", MI.be ? "✓ " : ""); m[n] = (MItem){ lab[n], 21, 1 }; n++;
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "Find in Memory…", 40, G.mem != NULL };
    m[n++] = (MItem){ "Add Bookmark…", 41, G.mem != NULL };
    for (int i = 0; i < MI.nmark && n < 40; i++) {
        snprintf(lab[n], sizeof(lab[0]), "★ %s  0x%llx", MI.mark[i].name, (unsigned long long)MI.mark[i].addr);
        m[n] = (MItem){ lab[n], 100 + i, MI.mark[i].addr != 0 };
        n++;
    }
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "Go to Stack Pointer", 42, dap_active() && MI.sp != 0 };
    m[n++] = (MItem){ "Clear Change History", 43, 1 };
    int a = pop_menu(m, n, x, y);
    char e[32];
    if (a >= 10 && a <= 12) hot_activate(HOT_MEM_COLS, cols[a - 10]);
    else if (a == 20 || a == 21) MI.be = a == 21;
    else if (a == 40) ov_open(OV_MEMFIND);
    else if (a == 41) ov_open(OV_MEMMARK);
    else if (a == 42) { snprintf(e, sizeof(e), "0x%llx", (unsigned long long)MI.sp); mem_open(e); }
    else if (a == 43) { mx_hist_clear(); msg("Change history cleared"); }
    else if (a >= 100 && a < 100 + MI.nmark) { snprintf(e, sizeof(e), "0x%llx", (unsigned long long)MI.mark[a - 100].addr); mem_open(e); }
}
int mx_ptr_at(uint64_t a, uint64_t *v) {
    if (!G.mem) return 0;
    uint64_t p = a & ~7ull;
    if (p < G.mem_addr || p + 8 > G.mem_addr + (uint64_t)G.mem_len) return 0;
    *v = mx_load(G.mem + (p - G.mem_addr), 8, 0);
    return mx_is_pointer(MI.reg, MI.nreg, *v);
}
void mem_menu(double x, double y) {
    int64_t h = mem_hit(x, y);
    if (h >= 0 && (h < PAP_MIN(G.mem_sel, G.mem_sel0) || h > PAP_MAX(G.mem_sel, G.mem_sel0))) G.mem_sel = G.mem_sel0 = h;
    int has = G.mem && G.mem_sel >= (int64_t)G.mem_addr && G.mem_sel < (int64_t)G.mem_addr + G.mem_len, paused = dap_active() && run_state() == RS_PAUSED;
    uint64_t pv = 0;
    if (has && !mx_ptr_at((uint64_t)G.mem_sel, &pv) && G.mem_sel + 8 <= (int64_t)G.mem_addr + G.mem_len) memcpy(&pv, G.mem + (G.mem_sel - (int64_t)G.mem_addr), 8);
    int wk = has ? mx_wp_at((uint64_t)PAP_MIN(G.mem_sel, G.mem_sel0)) : -1;
    MItem m[] = { { "Change Value…", 1, has && paused }, { wk >= 0 ? "Remove Watchpoint" : "Stop When These Bytes Change", 8, has && paused }, { "-", 0, 0 },
                  { "Copy as Hex", 2, has }, { "Copy as C Array", 3, has }, { "Copy Address", 4, has }, { "-", 0, 0 },
                  { "Go to Pointer Here", 5, has && pv }, { "Go to Address…", 6, 1 }, { "View as Array…", 9, has }, { "Find…", 10, G.mem != NULL },
                  { "Add Bookmark…", 11, has }, { "-", 0, 0 }, { "Refresh", 7, G.mem_expr[0] != 0 } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    char t[64];
    if (a == 1) ov_open(OV_MEMSET);
    else if (a == 2) mem_copy(0);
    else if (a == 3) mem_copy(1);
    else if (a == 4) { snprintf(t, sizeof(t), "0x%llx", (unsigned long long)G.mem_sel); plat_clipboard_set(t, strlen(t)); msg("Address copied"); }
    else if (a == 5) { snprintf(t, sizeof(t), "0x%llx", (unsigned long long)pv); mem_open(t); }
    else if (a == 6) ov_open(OV_MEMORY);
    else if (a == 7) mem_refresh();
    else if (a == 8) mx_wp_toggle();
    else if (a == 9) mx_arr_menu(x, y);
    else if (a == 10) ov_open(OV_MEMFIND);
    else if (a == 11) ov_open(OV_MEMMARK);
}
void mem_cols_default(void) {
    G.mem_ncol = 2;
    G.mem_col_size[0] = G.mem_col_size[1] = 1;
    G.mem_col_kind[0] = MXK_HEX;
    G.mem_col_kind[1] = MXK_ASCII;
}
