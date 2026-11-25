#include "ui.h"
static uint32_t tcol(uint32_t v, int fg) {
    static const uint32_t pal[16] = { 0x1d1d1d, 0xc4291c, 0x2a8a1f, 0x9b7a00, 0x2a55c9, 0xa63ba8, 0x1b8a9a, 0xb8bcc2,
                                      0x6b6f76, 0xe8412f, 0x37a82a, 0xb89100, 0x3f73f0, 0xc451c6, 0x1fa9bc, 0xe4e6e9 };
    static const uint8_t lv[6] = { 0, 95, 135, 175, 215, 255 };
    if (!v) return fg ? 0x1d1d1d : 0xfcfcfc;
    if (v & 0x02000000u) return v & 0xffffff;
    uint32_t i = v & 0xff;
    if (i < 16) return pal[i];
    if (i < 232) { i -= 16; return (uint32_t)lv[i / 36] << 16 | (uint32_t)lv[i / 6 % 6] << 8 | lv[i % 6]; }
    uint32_t g = 8 + (i - 232) * 10;
    return g << 16 | g << 8 | g;
}
static uint32_t tmix(uint32_t a, uint32_t b) { return (((a >> 16 & 255) + (b >> 16 & 255)) / 2) << 16 | (((a >> 8 & 255) + (b >> 8 & 255)) / 2) << 8 | ((a & 255) + (b & 255)) / 2; }
static int tsel_has(int tab, int64_t L, int col) {
    if (!G.tsel_on || G.tsel_tab != tab) return 0;
    int64_t l0 = G.tsel_l0, l1 = G.tsel_l1;
    int c0 = G.tsel_c0, c1 = G.tsel_c1;
    if (l1 < l0 || (l1 == l0 && c1 < c0)) { int64_t tl = l0; l0 = l1; l1 = tl; int tc = c0; c0 = c1; c1 = tc; }
    if (L < l0 || L > l1) return 0;
    if (L == l0 && col < c0) return 0;
    if (L == l1 && col >= c1) return 0;
    return 1;
}
static void draw_term(CGContextRef c, PRect r, int tab) {
    uint32_t dbg = 0xfcfcfc;
    frect(c, r, dbg, 1);
    Term *t = app_term_of(tab);
    double cw = G.cw, lh = G.lh, x0 = r.x + 8, y0 = r.y + 6;
    int focused = G.focus == FOCUS_CONSOLE && !G.ov, st = run_state();
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(r));
    term_lock(t);
    int rows;
    int64_t first = app_term_first(t, tab, &rows), base = term_dropped(t), total = term_lines(t);
    int empty = 1;
    char buf[4096];
    for (int k = 0; k < rows; k++) {
        int n = 0;
        const TCell *cl = term_line(t, first + k, &n, NULL);
        if (!cl) continue;
        double y = y0 + k * lh, bl = y + G.asc + (lh - G.asc - G.desc) / 2;
        int64_t L = base + first + k;
        for (int i = 0; i < n;) {
            uint32_t a = cl[i].ch & TA_MASK, fg = tcol(cl[i].fg, 1), bg = tcol(cl[i].bg, 0);
            if (a & TA_INVERSE) { uint32_t s = fg; fg = bg; bg = s; }
            int sel = tsel_has(tab, L, i);
            if (sel) bg = focused ? 0xb5d0ff : 0xd8dde5;
            int j = i + 1;
            while (j < n && (cl[j].ch & TA_MASK & ~(uint32_t)TA_WIDE2) == (a & ~(uint32_t)TA_WIDE2) && cl[j].fg == cl[i].fg && cl[j].bg == cl[i].bg && tsel_has(tab, L, j) == sel) j++;
            if (bg != dbg) frect(c, rect(x0 + i * cw, y, (j - i) * cw, lh), bg, 1);
            int m = 0, any = 0;
            for (int q = i; q < j && m < (int)sizeof(buf) - 5; q++) {
                uint32_t cp = TC_CP(cl[q].ch);
                if ((cl[q].ch & TA_WIDE2) || cp < 0x20) cp = ' ';
                any |= cp != ' ';
                if (cp < 0x80) buf[m++] = (char)cp;
                else if (cp < 0x800) { buf[m++] = (char)(0xC0 | (cp >> 6)); buf[m++] = (char)(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { buf[m++] = (char)(0xE0 | (cp >> 12)); buf[m++] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[m++] = (char)(0x80 | (cp & 0x3F)); }
                else { buf[m++] = (char)(0xF0 | (cp >> 18)); buf[m++] = (char)(0x80 | ((cp >> 12) & 0x3F)); buf[m++] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[m++] = (char)(0x80 | (cp & 0x3F)); }
            }
            if (any) {
                empty = 0;
                if (a & TA_DIM) fg = tmix(fg, bg);
                mono_draw(c, (a & TA_BOLD) ? FONT_MONO_BOLD : (a & TA_ITALIC) ? FONT_MONO_ITALIC : FONT_MONO, x0 + i * cw, bl, buf, m, NULL, fg, 0, j - i + 1, cw);
            }
            if (a & TA_UNDER) hline(c, x0 + i * cw, x0 + j * cw, bl + 2, fg, 1);
            if (a & TA_STRIKE) hline(c, x0 + i * cw, x0 + j * cw, bl - G.asc / 3, fg, 1);
            i = j;
        }
    }
    int cr, cc, vis;
    term_cursor(t, &cr, &cc, &vis);
    int64_t crel = total - term_rows(t) + cr - first;
    if (vis && crel >= 0 && crel < rows && (focused || G.panel_tab != PT_CONSOLE || st != RS_IDLE)) {
        PRect cu = rect(x0 + cc * cw, y0 + crel * lh, cw, lh);
        if (focused) frect(c, cu, 0x3a73e6, 0.55);
        else { CGContextSetLineWidth(c, 1); CGContextAddRect(c, CGRectMake(cu.x + 0.5, cu.y + 0.5, cu.w - 1, cu.h - 1)); strokec(c, 0x7d8796, 1); CGContextStrokePath(c); }
    }
    if (total > rows) sbar_core(c, r, rect(r.x + r.w - 11, r.y, 11, r.h), rows / (double)total, &G.term_sy[tab == PT_LLDB ? 1 : tab == PT_TERM ? 2 : 0], (double)(total - rows), 1, 0);
    term_unlock(t);
    if (empty && tab == PT_CONSOLE && st == RS_IDLE)
        text_wrap(c, FONT_UI, "Output — everything your program prints appears here, with colours, exactly as in a terminal. Click here and type to send input to the program (for scanf, getline, input…); Escape returns to the editor.\nRun: Command+R · Debug: Command+Y · Stop: Command+. · Rerun restarts it with the same settings.", r.x + 12, r.y + 22, r.w - 30, 18, 0x8f8f8f);
    if (tab == PT_LLDB && !dap_active() && total - term_rows(t) == 0 && cr <= 1)
        text_wrap(c, FONT_UI, "Debugger Console — while a program is paused in the debugger, type debugger commands or expressions here: “print total”, “bt” (backtrace: the chain of function calls), “frame variable”, “expr x = 5”. Short commands: c continues, n steps over a line, s steps into a function, finish steps out. Start debugging with Command+Y.", r.x + 12, r.y + 6 + 2.5 * lh, r.w - 30, 18, 0x8f8f8f);
    CGContextRestoreGState(c);
}
static void dbg_frames(CGContextRef c, PRect r, const void *ctx);
static void dbg_vars(CGContextRef c, PRect R, const void *ctx);
static void draw_debug_view(CGContextRef c, PRect r) {
    const DFrame *fr;
    int nf = dap_frames(&fr);
    if (!dap_active() || !nf) {
        G.ndbg_rows = 0;
        const char *t = dap_active() ? "The program is running. The call stack and the variables appear here as soon as it stops — at a breakpoint, when it crashes, or when you press Pause."
                                     : "Debugger — when your program stops (at a breakpoint, when it crashes, or when you press Pause), the left side lists the call stack: the chain of functions that led to the current line, newest first. The right side lists the variables of the selected function with their types and values.\nTo start: click left of a line number to put a breakpoint (red dot), then press Debug (Command+Y). Right-click a variable for Set Value, Add to Watches, View as Array and Show in Memory.";
        text_wrap(c, FONT_UI, t, r.x + 12, r.y + 24, r.w - 30, 18, 0x8f8f8f);
        return;
    }
    static const Sect S[2] = { { "CALL STACK", dbg_frames }, { "VARIABLES", dbg_vars } };
    dock_draw(c, r, DOCK_DEBUG, S, NULL);
}
static void dbg_frames(CGContextRef c, PRect r, const void *ctx) {
    const DFrame *fr;
    int nf = dap_frames(&fr);
    double lw = r.w;
    PRect L = rect(r.x, r.y + 28, lw, r.h - 28);
    const DThread *th;
    int nth = dap_threads(&th);
    char tl[200] = "Thread";
    for (int i = 0; i < nth; i++) if (th[i].id == dap_thread()) snprintf(tl, sizeof(tl), "%.120s", th[i].name);
    snprintf(tl + strlen(tl), sizeof(tl) - strlen(tl), nth > 1 ? "  ▾   · %d threads" : "  ▾", nth);
    vgrad(c, rect(r.x, r.y, lw, 28), GR2(0xf4f5f7, 0xe6e9ee));
    small_button(c, rect(r.x + 6, r.y + 3, PAP_MIN(lw - 12, ui_text_width(FONT_SMALL_BOLD, tl) + 24), 22), tl, HOT_THREAD, 0);
    Cols stc;
    double fnm = 0;
    for (int i = 0; i < nf && i < 200; i++) fnm = PAP_MAX(fnm, ui_text_width(FONT_UI_BOLD, fr[i].name ? fr[i].name : ""));
    const double sdef[2] = { PAP_CLAMP(fnm + 40, 100, L.w * 0.7), 0 };
    cols_init(&stc, TB_STACK, L.x, L.x + L.w, sdef, 2, 2);
    static const char *const sl[2] = { "FUNCTION", "LOCATION" };
    cols_header(c, &stc, L, sl);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(L.x, L.y + 20, L.w, L.h - 20));
    int sel = dap_selected_frame();
    G.stk_sy = PAP_CLAMP(G.stk_sy, 0.0, PAP_MAX(0.0, nf * 20.0 + 20 - (L.h - 20)));
    for (int i = (int)(G.stk_sy / 20); i < nf; i++) {
        double y = L.y + 20 + i * 20 - G.stk_sy;
        if (y > L.y + L.h) break;
        PRect row = rect(L.x, y, L.w, 20);
        if (i == sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
        char loc[256];
        const char *base = fr[i].path ? strrchr(fr[i].path, '/') : NULL;
        if (fr[i].path) snprintf(loc, sizeof(loc), "%s:%d", base ? base + 1 : fr[i].path, fr[i].line);
        else snprintf(loc, sizeof(loc), "—");
        char num[16];
        snprintf(num, sizeof(num), "%d", i);
        text(c, FONT_SMALL, num, stc.l[0] + 8, y + 14, i == sel ? 0xdbe8ff : 0x9aa3b2, 1);
        double nw = text_trunc(c, FONT_UI_BOLD, fr[i].name, stc.l[0] + 24, y + 14.5, colw_of(&stc, 0) - 30, i == sel ? 0xffffff : (fr[i].path ? 0x1d1d1d : 0x8a8a8a), 1);
        double nend = stc.l[0] + 24 + TT_NAT;
        col_fit(&stc, 0, nend);
        double lx = stc.l[1];
        (void)nw;
        text_trunc(c, FONT_SMALL, loc, lx, y + 14, stc.r[1] - lx - 8, i == sel ? 0xdbe8ff : 0x7a8394, 1);
        col_fit(&stc, 1, stc.l[1] + TT_NAT);
        hot_add(row, HOT_FRAME, i, 1);
    }
    sbar(c, rect(L.x, L.y + 20, L.w, L.h - 20), nf * 20.0 + 20, &G.stk_sy);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(L));
    cols_edges(c, &stc, L.y, PAP_MIN(L.y + L.h, L.y + 20 + nf * 20.0 - G.stk_sy), 0);
    CGContextRestoreGState(c);
}
static void dbg_vars(CGContextRef c, PRect R, const void *ctx) {
    Cols vc;
    const double vdef[3] = { PAP_CLAMP(R.w * 0.28, 120, 260), PAP_CLAMP(R.w * 0.20, 80, 200), 0 };
    cols_init(&vc, TB_VARS, R.x, R.x + R.w, vdef, 3, 3);
    static const char *const vl[3] = { "NAME", "TYPE", "VALUE" };
    cols_header(c, &vc, R, vl);
    G.ndbg_rows = 0;
    int ns;
    DVar *sc = dap_scopes(&ns);
    DVar *stack[256];
    int depth[256], sp = 0;
    for (int i = ns - 1; i >= 0 && sp < 256; i--) { stack[sp] = &sc[i]; depth[sp++] = 0; }
    while (sp && G.ndbg_rows < (int)PAP_COUNTOF(G.dbg_rows)) {
        sp--;
        DVar *v = stack[sp];
        int dp = depth[sp];
        G.dbg_rows[G.ndbg_rows] = v;
        G.dbg_row_depth[G.ndbg_rows++] = dp;
        if (v->expanded)
            for (int k = v->nkids - 1; k >= 0 && sp < 256; k--) { stack[sp] = &v->kids[k]; depth[sp++] = dp + 1; }
    }
    PRect list = rect(R.x, R.y + 20, R.w, R.h - 20);
    G.r_vars = list;
    double maxs = PAP_MAX(0.0, G.ndbg_rows * 20.0 - list.h + 20);
    if (G.dbg_sy > maxs) G.dbg_sy = maxs;
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int k = (int)(G.dbg_sy / 20); k < G.ndbg_rows; k++) {
        double y = list.y + k * 20 - G.dbg_sy;
        if (y > list.y + list.h) break;
        DVar *v = G.dbg_rows[k];
        int dp = G.dbg_row_depth[k];
        int scope = dp == 0;
        PRect row = rect(list.x, y, list.w, 20);
        frect(c, row, scope ? 0xf7f8fa : ((k & 1) ? 0xf6f8fb : 0xffffff), 1);
        double x = vc.l[0] + 8 + dp * 14;
        if (v->ref > 0) {
            fillc(c, 0x657186, 1);
            double cx = x + 4, cy = y + 10;
            if (v->expanded) { CGContextMoveToPoint(c, cx - 4, cy - 2.5); CGContextAddLineToPoint(c, cx + 4, cy - 2.5); CGContextAddLineToPoint(c, cx, cy + 3); }
            else { CGContextMoveToPoint(c, cx - 2.5, cy - 4); CGContextAddLineToPoint(c, cx + 3, cy); CGContextAddLineToPoint(c, cx - 2.5, cy + 4); }
            CGContextClosePath(c);
            CGContextFillPath(c);
            hot_add(rect(vc.l[0], y, PAP_MIN(x + 74, vc.r[0]) - vc.l[0], 20), HOT_VAR_TOGGLE, k, 1);
        }
        x += 14;
        text_trunc(c, scope ? FONT_SMALL_BOLD : FONT_UI, v->name ? v->name : "", x, y + 14.5, vc.r[0] - x - 8,
                   scope ? 0x5a6478 : 0x1d1d1d, 1);
        if (!scope) col_fit(&vc, 0, x + TT_NAT);
        if (!scope) {
            if (v->type) { text_trunc(c, FONT_SMALL, v->type, vc.l[1], y + 14, colw_of(&vc, 1) - 8, 0x8a94a6, 1); col_fit(&vc, 1, vc.l[1] + TT_NAT); }
            if (v->value) col_fit(&vc, 2, vc.l[2] + mono_trunc(c, vc.l[2], y + 14, v->value, v->changed ? 0xb85c00 : 0x1c00cf, colw_of(&vc, 2) - 20));
        } else if (v->loading) {
            text(c, FONT_SMALL, "loading…", vc.l[1], y + 14, 0x9aa3b2, 1);
        }
    }
    sbar(c, list, G.ndbg_rows * 20.0 + 20, &G.dbg_sy);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(R));
    cols_edges(c, &vc, R.y, PAP_MIN(list.y + list.h, list.y + G.ndbg_rows * 20.0 - G.dbg_sy), 1);
    CGContextRestoreGState(c);
}
static void draw_watches(CGContextRef c, PRect r) {
    int n;
    DWatch *w = dap_watches(&n);
    Cols wc;
    const double wdef[3] = { PAP_CLAMP(r.w * 0.32, 170, 380), PAP_MAX(80.0, r.w - 60 - PAP_CLAMP(r.w * 0.32, 170, 380) - 140), 0 };
    cols_init(&wc, TB_WATCH, r.x, r.x + r.w - 60, wdef, 3, 3);
    static const char *const wl[3] = { "WATCHES — re-evaluated at every stop · right-click for formats, Set Value and watchpoints", "VALUE", "TYPE" };
    cols_header(c, &wc, r, wl);
    PRect list = rect(r.x, r.y + 20, r.w, r.h - 20);
    const WRow *rows;
    int nr = app_watch_rows(&rows);
    const double RH = 22;
    G.watch_sy = PAP_CLAMP(G.watch_sy, 0, PAP_MAX(0.0, (nr + 2) * RH - list.h));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    static const char *const ftag[5] = { "", "hex", "bin", "dec", "chr" };
    for (int i = 0; i < nr; i++) {
        double y = list.y + i * RH - G.watch_sy;
        if (y + RH < list.y) continue;
        if (y > list.y + list.h) break;
        const WRow *wr = &rows[i];
        DVar *v = wr->v;
        DWatch *ww = &w[wr->watch];
        int root = wr->depth == 0;
        PRect row = rect(list.x, y, list.w, RH);
        frect(c, row, i == G.watch_sel ? 0xdce8fb : (wr->watch & 1) ? 0xf6f8fb : 0xffffff, 1);
        hot_add(row, HOT_WATCH_ROW, i, 1);
        double x = wc.l[0] + 10 + wr->depth * 16;
        int64_t ref = root ? ww->ref : v->ref;
        if (ref > 0) {
            fillc(c, 0x6a7690, 1);
            if (v->expanded) { CGContextMoveToPoint(c, x, y + 8); CGContextAddLineToPoint(c, x + 9, y + 8); CGContextAddLineToPoint(c, x + 4.5, y + 14); }
            else { CGContextMoveToPoint(c, x + 2, y + 6); CGContextAddLineToPoint(c, x + 2, y + 16); CGContextAddLineToPoint(c, x + 8, y + 11); }
            CGContextClosePath(c);
            CGContextFillPath(c);
            hot_add(rect(x - 4, y, 18, RH), HOT_WATCH_TOGGLE, i, 1);
        }
        x += 14;
        const char *name = root ? ww->expr : v->name ? v->name : "";
        double nmax = wc.r[0] - x - 8;
        double nfull = mono_trunc(c, x, y + 15, name, root ? 0x2e0d6e : 0x5a3b8c, nmax);
        col_fit(&wc, 0, x + nfull + (root && ww->fmt > 0 && ww->fmt < 5 ? 40 : 0));
        if (root && ww->fmt > 0 && ww->fmt < 5) {
            double nw = PAP_MIN((double)strlen(name) * G.cw, nmax) + 6;
            PRect tg = rect(x + nw, y + 5, ui_text_width(FONT_SMALL_BOLD, ftag[ww->fmt]) + 8, 13);
            CGPathRef tp = rrect(tg, 3);
            CGContextAddPath(c, tp);
            fillc(c, 0xe3e8f0, 1);
            CGContextFillPath(c);
            CGPathRelease(tp);
            text(c, FONT_SMALL_BOLD, ftag[ww->fmt], tg.x + 4, y + 15, 0x5a6478, 1);
        }
        const char *raw = root ? (ww->value ? ww->value : dap_active() ? "…" : "—") : v->value ? v->value : "";
        char val[2048];
        app_watch_fmt(raw, root ? ww->type : v->type, ww->fmt, val, sizeof(val));
        int err = root && ww->error, chg = root ? ww->changed : v->changed;
        uint32_t col = err ? 0xc41a16 : chg ? 0xb85c00 : 0x1c00cf;
        const char *ty = root ? ww->type : v->type;
        double vfull = mono_trunc(c, wc.l[1], y + 15, val, col, colw_of(&wc, 1) - 12);
        col_fit(&wc, 1, wc.l[1] + vfull);
        if (ty) { text_trunc(c, FONT_SMALL, ty, wc.l[2], y + 15, colw_of(&wc, 2) - 6, 0x8a94a6, 1); col_fit(&wc, 2, wc.l[2] + TT_NAT); }
        if (!root) continue;
        PRect wp = rect(list.x + list.w - 50, y + 4, 14, 14);
        if (ww->wp) {
            fillc(c, 0xd0352b, 1);
            CGContextFillEllipseInRect(c, cgr(wp));
            fillc(c, 0xffffff, 1);
            CGContextFillEllipseInRect(c, CGRectMake(wp.x + 4.5, wp.y + 4.5, 5, 5));
        } else {
            strokec(c, ww->wp_busy ? 0x2f66d2 : 0xa9b0bc, 1);
            CGContextSetLineWidth(c, 1.4);
            CGContextStrokeEllipseInRect(c, CGRectMake(wp.x + 1, wp.y + 1, 12, 12));
            fillc(c, ww->wp_busy ? 0x2f66d2 : 0xa9b0bc, 1);
            CGContextFillEllipseInRect(c, CGRectMake(wp.x + 5, wp.y + 5, 4, 4));
        }
        hot_add(rect(wp.x - 3, y, 20, RH), HOT_WATCH_WP, wr->watch, 1);
        PRect del = rect(list.x + list.w - 26, y + 4, 14, 14);
        fillc(c, 0x9aa3b2, is_pressed(HOT_WATCH_DEL, wr->watch) ? 1 : 0.7);
        CGContextFillEllipseInRect(c, cgr(del));
        strokec(c, 0xffffff, 1);
        CGContextSetLineWidth(c, 1.4);
        CGContextMoveToPoint(c, del.x + 4.5, del.y + 4.5); CGContextAddLineToPoint(c, del.x + 9.5, del.y + 9.5);
        CGContextMoveToPoint(c, del.x + 9.5, del.y + 4.5); CGContextAddLineToPoint(c, del.x + 4.5, del.y + 9.5);
        CGContextStrokePath(c);
        hot_add(del, HOT_WATCH_DEL, wr->watch, 1);
    }
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(r));
    cols_edges(c, &wc, r.y, PAP_MIN(list.y + list.h, list.y + nr * RH - G.watch_sy), 1);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    double y = list.y + nr * RH - G.watch_sy;
    PRect add = rect(list.x, y, list.w, 24);
    text(c, FONT_UI_BOLD, "+  Add Watch…", list.x + 12, y + 16, 0x2f66d2, 1);
    text(c, FONT_SMALL, "e.g. total · pts[1].y · data, 100 (array) · ◉ stops the program when the value changes", list.x + 120, y + 16, 0x9aa3b2, 1);
    hot_add(add, HOT_WATCH_ADD, 0, 1);
    if (!n) text_wrap(c, FONT_UI, "Watches keep an eye on expressions you choose — a variable, a field such as pts[1].y, or a calculation such as count * 2. They are evaluated again every time the program stops, structures open like a tree, and changed values turn orange. Right-click a watch to show it in hex, binary or as a character, to set its value, or to make it a watchpoint: the debugger then stops right after the line that changes it.", list.x + 12, y + 48, list.w - 30, 18, 0x8f8f8f);
    sbar(c, list, (nr + 2) * RH, &G.watch_sy);
    CGContextRestoreGState(c);
}
static const uint32_t OWNC[8] = { 0xfde2e2, 0xdcf2e0, 0xdde8fb, 0xfff0c7, 0xeee0fb, 0xd8f3f3, 0xfbe3ef, 0xe8f0d2 };
static void mem_cell(char *out, size_t cap, const uint8_t *b, int unit, int kind, int be) {
    uint64_t u = mx_load(b, unit, be);
    if (kind == 0) { snprintf(out, cap, "%0*llx", unit * 2, (unsigned long long)u); return; }
    if (kind == 4) {
        size_t k = 0;
        for (int i = unit * 8 - 1; i >= 0 && k + 1 < cap; i--) out[k++] = (u >> i) & 1 ? '1' : '0';
        out[k] = 0;
        return;
    }
    if (kind == 3 && unit == 4) { uint32_t w = (uint32_t)u; float f; memcpy(&f, &w, 4); snprintf(out, cap, "%11.5g", (double)f); return; }
    if (kind == 3 && unit == 8) { double f; memcpy(&f, &u, 8); snprintf(out, cap, "%14.7g", f); return; }
    static const int wd[9] = { 0, 4, 6, 0, 11, 0, 0, 0, 20 };
    if (kind == 2) {
        int64_t sv = unit < 8 && (u >> (unit * 8 - 1)) & 1 ? (int64_t)(u | ~((1ull << (unit * 8)) - 1)) : (int64_t)u;
        snprintf(out, cap, "%*lld", wd[unit], (long long)sv);
    } else snprintf(out, cap, "%*llu", wd[unit] - (unit < 8), (unsigned long long)u);
}
static int mem_var_at(const MemInfo *mi, uint64_t a, int depth) {
    int best = -1;
    for (int i = 0; i < mi->nvar; i++) {
        const MxVar *v = &mi->var[i];
        if (v->size && v->depth <= depth && a >= v->addr && a < v->addr + v->size && (best < 0 || v->depth > mi->var[best].depth)) best = i;
    }
    return best;
}
static int mem_pad(const MemInfo *mi, uint64_t a) {
    int p = mem_var_at(mi, a, 0), kids = 0;
    if (p < 0) return 0;
    for (int i = p + 1; i < mi->nvar && mi->var[i].depth == 1 && mi->var[i].parent == p; i++) {
        if (mi->var[i].name[strlen(mi->var[p].name)] == '[') return 0;
        kids++;
        if (mi->var[i].size && a >= mi->var[i].addr && a < mi->var[i].addr + mi->var[i].size) return 0;
    }
    return kids > 0;
}
static int mem_ptr(const MemInfo *mi, uint64_t a, uint64_t *v) {
    if (!G.mem || a < G.mem_addr || a + 8 > G.mem_addr + (uint64_t)G.mem_len) return 0;
    *v = mx_load(G.mem + (a - G.mem_addr), 8, 0);
    return mx_is_pointer(mi->reg, mi->nreg, *v);
}
static int mem_snapdiff(const MemInfo *mi, uint64_t a) {
    if (!mi->snap || a < mi->snap_addr || a >= mi->snap_addr + (uint64_t)mi->snap_len || a < G.mem_addr || a >= G.mem_addr + (uint64_t)G.mem_len) return 0;
    return mi->snap[a - mi->snap_addr] != G.mem[a - G.mem_addr];
}
static int mem_wp(const MemInfo *mi, uint64_t a) {
    for (int i = 0; i < mi->nwp; i++) if (a >= mi->wp[i].addr && a < mi->wp[i].addr + (uint64_t)mi->wp[i].size) return i;
    return -1;
}
static void hatch(CGContextRef c, PRect r) {
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(r));
    strokec(c, 0xb8bec8, 1);
    CGContextSetLineWidth(c, 1);
    for (double x = r.x - r.h; x < r.x + r.w; x += 5) {
        CGContextMoveToPoint(c, x, r.y + r.h);
        CGContextAddLineToPoint(c, x + r.h, r.y);
    }
    CGContextStrokePath(c);
    CGContextRestoreGState(c);
}
static void mem_toggle(CGContextRef c, double *x, double y, const char *label, int on, int hot) {
    const char *l[1] = { label };
    const int a[1] = { 1 };
    seg_buttons(c, x, y, l, a, 1, on ? 1 : 0, hot);
}
static void mem_labels(CGContextRef c, const MemInfo *mi, uint64_t ra, int cols, double x, double bl, double maxx) {
    uint64_t re = ra + (uint64_t)cols;
    char t[160];
    for (int pass = 0; pass < 6 && x < maxx - 20; pass++) {
        int n = pass == 0 ? mi->nfr : pass == 1 ? 1 : pass == 2 ? mi->nvar : pass == 3 ? mi->nmark : pass == 4 ? mi->nwp : 0;
        for (int i = 0; i < n && x < maxx - 20; i++) {
            uint32_t col = 0x7a4fc0;
            t[0] = 0;
            if (pass == 0) {
                const MxFrame *f = &mi->fr[i];
                if (f->lo >= ra && f->lo < re && i) snprintf(t, sizeof(t), "▸ frame #%d %s", i + dap_selected_frame(), f->name);
                if (f->fp >= ra && f->fp < re) snprintf(t + strlen(t), sizeof(t) - strlen(t), "%ssaved fp", t[0] ? "  " : "");
                if (f->fp + 8 >= ra && f->fp + 8 < re) snprintf(t + strlen(t), sizeof(t) - strlen(t), "%sreturn → %s%s", t[0] ? "  " : "", i + 1 < mi->nfr ? mi->fr[i + 1].name : "caller", "");
            } else if (pass == 1) {
                if (mi->sp >= ra && mi->sp < re) snprintf(t, sizeof(t), "◀ sp · frame #%d %s", dap_selected_frame(), mi->nfr ? mi->fr[0].name : "");
            } else if (pass == 2) {
                const MxVar *v = &mi->var[i];
                if (v->addr < ra || v->addr >= re) continue;
                if (v->depth == 1) {
                    const char *p = strrchr(v->name, '.'), *q = strstr(v->name, "->");
                    if (strchr(v->name, '[') && !strstr(v->name, "[0]")) continue;
                    snprintf(t, sizeof(t), "%s", q && (!p || q > p) ? q : p ? p : v->name);
                    col = 0x6b7280;
                } else {
                    snprintf(t, sizeof(t), "%s", v->name);
                    col = 0x1d2a44;
                }
            } else if (pass == 3) {
                if (mi->mark[i].addr >= ra && mi->mark[i].addr < re && mi->mark[i].addr) { snprintf(t, sizeof(t), "★ %s", mi->mark[i].name); col = 0xc46a00; }
            } else if (pass == 4) {
                if (mi->wp[i].addr >= ra && mi->wp[i].addr < re) { snprintf(t, sizeof(t), "◉ %s", mi->wp[i].name); col = 0xd0352b; }
            }
            if (!t[0]) continue;
            x = text_trunc(c, pass == 2 && col == 0x1d2a44 ? FONT_SMALL_BOLD : FONT_SMALL, t, x, bl, maxx - x, col, 1) + 10;
        }
    }
}
static void mem_tip(CGContextRef c, const MemInfo *mi, uint64_t a, PRect clip) {
    char ln[8][200];
    int n = 0;
    int vi = mem_var_at(mi, a, 1);
    for (int i = 0; i < mi->nfr && !n; i++) {
        const MxFrame *f = &mi->fr[i];
        if (a >= f->fp && a < f->fp + 8) snprintf(ln[n++], 200, "Saved frame pointer of %s — where the caller's frame starts", f->name);
        else if (a >= f->fp + 8 && a < f->fp + 16) snprintf(ln[n++], 200, "Return address — %s returns to %s%s%.0d", f->name, i + 1 < mi->nfr ? mi->fr[i + 1].name : "its caller", f->line ? ", line " : "", f->line);
    }
    if (!n && vi >= 0) {
        const MxVar *v = &mi->var[vi];
        snprintf(ln[n++], 200, "%s · %s · byte %llu of %llu", v->name, v->type, (unsigned long long)(a - v->addr), (unsigned long long)v->size);
    } else if (!n && mem_pad(mi, a)) {
        int p = mem_var_at(mi, a, 0);
        snprintf(ln[n++], 200, "Padding inside %s — unused bytes the compiler adds for alignment", p >= 0 ? mi->var[p].name : "a struct");
    }
    char k[200];
    app_mem_kind(a, k, sizeof(k));
    snprintf(ln[n++], 200, "0x%llx%s%s", (unsigned long long)a, k[0] ? " · " : "", k);
    uint64_t pv;
    if (mem_ptr(mi, a & ~7ull, &pv)) {
        app_mem_kind(pv, k, sizeof(k));
        snprintf(ln[n++], 200, "Pointer → 0x%llx%s%s · ⌘-click to follow", (unsigned long long)pv, k[0] ? " · " : "", k);
    }
    const MxHist *h = mx_hist(a);
    if (h) mx_hist_text(h, mi->step, ln[n++], 200);
    if (mem_snapdiff(mi, a)) snprintf(ln[n++], 200, "Was %02x at the snapshot", mi->snap[a - mi->snap_addr]);
    int w = mem_wp(mi, a);
    if (w >= 0 && n < 8) snprintf(ln[n++], 200, "◉ Watchpoint %d on %s", mi->wp[w].id, mi->wp[w].name);
    double tw = 0;
    for (int i = 0; i < n; i++) tw = PAP_MAX(tw, ui_text_width(i ? FONT_SMALL : FONT_SMALL_BOLD, ln[i]));
    tw += 20;
    double th = 10 + n * 16, x = PAP_MIN(G.mem_hx + 14, clip.x + clip.w - tw - 4), y = G.mem_hy + 18;
    if (y + th > clip.y + clip.h) y = G.mem_hy - th - 8;
    x = PAP_MAX(x, clip.x + 4);
    PRect tr = rect(x, y, tw, th);
    CGContextSaveGState(c);
    CGColorRef shc = CGColorCreateGenericRGB(0, 0, 0, 0.25);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 2), 6, shc);
    CGPathRef pp = rrect(tr, 5);
    CGContextAddPath(c, pp);
    fillc(c, 0xfffdf3, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(shc);
    CGContextAddPath(c, pp);
    strokec(c, 0xc9b98a, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
    for (int i = 0; i < n; i++) text(c, i ? FONT_SMALL : FONT_SMALL_BOLD, ln[i], x + 10, y + 17 + i * 16, i ? 0x4b5563 : 0x1d2a44, 1);
}
static void draw_heap(CGContextRef c, PRect body) {
    const MemInfo *mi = app_meminfo();
    G.mem_pitch = 0;
    PRect hd = rect(body.x, body.y, body.w, 20);
    Cols bc;
    const double bdef[3] = { 15 * G.cw, 90, 0 };
    cols_init(&bc, TB_BLOCKS, body.x + 12, body.x + body.w - 10, bdef, 3, 3);
    static const char *const bl[3] = { "BLOCK", "SIZE", "ALLOCATED AT (innermost call first)" };
    cols_header(c, &bc, hd, bl);
    uint64_t tot = 0;
    for (int i = 0; i < mi->nblk; i++) tot += mi->blk[i].hi - mi->blk[i].lo;
    char t[160];
    if (mi->nblk) {
        snprintf(t, sizeof(t), "%d block%s · %llu bytes · click one to open it", mi->nblk, mi->nblk == 1 ? "" : "s", (unsigned long long)tot);
        double tw = ui_text_width(FONT_SMALL, t);
        text(c, FONT_SMALL, t, body.x + body.w - tw - 10, hd.y + 14, 0x6b7280, 1);
    }
    PRect list = rect(body.x, body.y + 20, body.w, body.h - 20);
    if (!mi->nblk) {
        text_wrap(c, FONT_UI, mi->heap_msg[0] ? mi->heap_msg : "Listing malloc blocks…", list.x + 12, list.y + 22, list.w - 30, 18, mi->heap_busy ? 0x8f8f8f : 0xb3261e);
        return;
    }
    double rh = 20;
    G.mem_heap_sy = PAP_CLAMP(G.mem_heap_sy, 0, PAP_MAX(0.0, mi->nblk * rh - list.h + rh));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int i = (int)(G.mem_heap_sy / rh); i < mi->nblk; i++) {
        double y = list.y + i * rh - G.mem_heap_sy;
        if (y > list.y + list.h) break;
        const MxBlock *b = &mi->blk[i];
        PRect row = rect(list.x, y, list.w, rh);
        if (i & 1) frect(c, row, 0xf6f8fb, 1);
        if (is_pressed(HOT_MEM_BLOCK, i)) frect(c, row, 0x3b74dc, 0.2);
        char a[32];
        int k = snprintf(a, sizeof(a), "0x%llx", (unsigned long long)b->lo);
        (void)k;
        col_fit(&bc, 0, bc.l[0] + mono_trunc(c, bc.l[0], y + 15, a, 0x2f66d2, colw_of(&bc, 0) - 8));
        snprintf(t, sizeof(t), "%llu B", (unsigned long long)(b->hi - b->lo));
        text_trunc(c, FONT_SMALL_BOLD, t, bc.l[1], y + 14, colw_of(&bc, 1) - 8, 0x1d2a44, 1);
        col_fit(&bc, 1, bc.l[1] + TT_NAT);
        text_trunc(c, FONT_SMALL, b->where, bc.l[2], y + 14, colw_of(&bc, 2) - 10, 0x3c4658, 1);
        col_fit(&bc, 2, bc.l[2] + TT_NAT);
        hot_add(row, HOT_MEM_BLOCK, i, 1);
    }
    sbar(c, list, mi->nblk * rh + rh, &G.mem_heap_sy);
    CGContextRestoreGState(c);
    cols_edges(c, &bc, hd.y, PAP_MIN(list.y + list.h, list.y + mi->nblk * rh - G.mem_heap_sy), 1);
}
static void mem_inspector(CGContextRef c, const MemInfo *mi, PRect ins, int64_t a0, int64_t a1, int unit) {
    frect(c, ins, 0xf8f9fb, 1);
    vline(c, ins.x, ins.y, ins.y + ins.h, 0xd5dae1, 1);
    double insw = ins.w, y;
    char hd[96], t[200];
    if (mi->arr_kind) {
        snprintf(hd, sizeof(hd), "AS %s[%d]", mi->arr_type, mi->arr_n);
        section_header(c, ins, hd);
        small_button(c, rect(ins.x + insw - 26, ins.y + 1, 22, 17), "×", HOT_MEM_ARRX, 0);
        y = ins.y + 38;
        if (mi->arr_kind == 2) {
            const char *p = mi->arr_text;
            for (int i = 0; p && *p && y < ins.y + ins.h - 4; i++, y += 19) {
                const char *e = strchr(p, '\n'), *eq = strstr(p, " = ");
                size_t ll = e ? (size_t)(e - p) : strlen(p);
                const char *v = eq && eq < p + ll ? eq + 3 : p;
                snprintf(t, sizeof(t), "[%d] %.*s", i, (int)(ll - (size_t)(v - p)), v);
                text_trunc(c, FONT_SMALL, t, ins.x + 12, y, insw - 24, 0x1c00cf, 1);
                p = e ? e + 1 : NULL;
            }
            if (!p && !mi->arr_text) text(c, FONT_SMALL, "Reading…", ins.x + 12, y, 0x8a94a6, 1);
            return;
        }
        const MxType *tp = NULL;
        for (int i = 0; i < 11; i++) if (!strcmp(MX_TYPES[i].name, mi->arr_type)) tp = &MX_TYPES[i];
        for (int i = 0; tp && i < mi->arr_n && y < ins.y + ins.h - 4; i++, y += 19) {
            int64_t off = a0 + (int64_t)i * tp->size - (int64_t)G.mem_addr;
            if (off < 0 || off + tp->size > G.mem_len) break;
            char v[64];
            mx_format(G.mem + off, tp, mi->be, v, sizeof(v));
            snprintf(t, sizeof(t), "[%d]", i);
            text(c, FONT_SMALL_BOLD, t, ins.x + 12, y, 0x5a6478, 1);
            mono_draw(c, FONT_MONO, ins.x + 56, y, v, (int)strlen(v), NULL, 0x1c00cf, 0, (int64_t)((insw - 66) / G.cw), G.cw);
        }
        return;
    }
    snprintf(hd, sizeof(hd), "AT 0x%llx", (unsigned long long)G.mem_sel);
    section_header(c, ins, hd);
    int64_t off = G.mem_sel - (int64_t)G.mem_addr, avail = G.mem_len - off;
    uint8_t b8[8] = { 0 };
    memcpy(b8, G.mem + off, (size_t)PAP_MIN(avail, (int64_t)8));
    y = ins.y + 38;
    app_mem_where((uint64_t)G.mem_sel);
    if (mi->where[0] && mi->where_addr == (uint64_t)G.mem_sel) {
        y = text_wrap(c, FONT_SMALL, mi->where, ins.x + 12, y, insw - 24, 15, 0x2f66d2) + 6;
    }
    int ow = app_mem_owner((uint64_t)G.mem_sel);
    int vi = mem_var_at(mi, (uint64_t)G.mem_sel, 1);
    if (ow >= 0 || vi >= 0) {
        uint64_t oa = 0, os = 0;
        const char *on = ow >= 0 ? app_mem_owner_info(ow, &oa, &os) : NULL;
        if (vi >= 0) snprintf(t, sizeof(t), "in %s · %s · byte %llu of %llu", mi->var[vi].name, mi->var[vi].type, (unsigned long long)((uint64_t)G.mem_sel - mi->var[vi].addr), (unsigned long long)mi->var[vi].size);
        else snprintf(t, sizeof(t), "in %s · byte %llu of %llu", on, (unsigned long long)((uint64_t)G.mem_sel - oa), (unsigned long long)os);
        frect(c, rect(ins.x + 6, y - 13, insw - 12, 18), OWNC[(ow >= 0 ? ow : 0) % 8], 1);
        text_trunc(c, FONT_SMALL_BOLD, t, ins.x + 12, y, insw - 24, 0x2a3346, 1);
        y += 22;
    } else if (mem_pad(mi, (uint64_t)G.mem_sel)) {
        hatch(c, rect(ins.x + 6, y - 13, insw - 12, 18));
        text_trunc(c, FONT_SMALL_BOLD, "padding — unused, the compiler adds it for alignment", ins.x + 12, y, insw - 24, 0x2a3346, 1);
        y += 22;
    }
    const MxHist *h = mx_hist((uint64_t)G.mem_sel);
    if (h) {
        mx_hist_text(h, mi->step, t, sizeof(t));
        y = text_wrap(c, FONT_SMALL, t, ins.x + 12, y, insw - 24, 15, 0xb3261e) + 6;
    }
    if (mem_snapdiff(mi, (uint64_t)G.mem_sel)) {
        snprintf(t, sizeof(t), "At the snapshot: %02x · now %02x", mi->snap[(uint64_t)G.mem_sel - mi->snap_addr], b8[0]);
        text_trunc(c, FONT_SMALL, t, ins.x + 12, y, insw - 24, 0xc46a00, 1);
        y += 19;
    }
    if (a1 > a0 + unit - 1) {
        snprintf(t, sizeof(t), "%lld bytes selected · right-click for more", (long long)(a1 - a0 + 1));
        text_trunc(c, FONT_SMALL, t, ins.x + 12, y, insw - 24, 0x6b7280, 1);
        y += 20;
    }
    int be = mi->be;
    int8_t i8 = (int8_t)b8[0];
    int16_t i16 = (int16_t)mx_load(b8, 2, be);
    int32_t i32 = (int32_t)mx_load(b8, 4, be);
    int64_t i64 = (int64_t)mx_load(b8, 8, be);
    uint32_t w32 = (uint32_t)i32;
    uint64_t w64 = (uint64_t)i64;
    float f;
    double dd;
    memcpy(&f, &w32, 4);
    memcpy(&dd, &w64, 8);
    char lines[10][96];
    int nl = 0;
    snprintf(lines[nl++], 96, "int8\t%d\tuint8 %u", i8, (unsigned)(uint8_t)i8);
    if (avail >= 2) snprintf(lines[nl++], 96, "int16\t%d\tuint16 %u", i16, (unsigned)(uint16_t)i16);
    if (avail >= 4) snprintf(lines[nl++], 96, "int32\t%d\tuint32 %u", i32, w32);
    if (avail >= 8) snprintf(lines[nl++], 96, "int64\t%lld", (long long)i64);
    if (avail >= 8) snprintf(lines[nl++], 96, "uint64\t%llu", (unsigned long long)w64);
    if (avail >= 4) snprintf(lines[nl++], 96, "float\t%.9g", (double)f);
    if (avail >= 8) snprintf(lines[nl++], 96, "double\t%.17g", dd);
    snprintf(lines[nl++], 96, b8[0] >= 32 && b8[0] < 127 ? "char\t'%c'" : "char\t'\\x%02x'", b8[0]);
    if (avail >= 8) snprintf(lines[nl++], 96, "pointer\t0x%016llx", (unsigned long long)w64);
    for (int i = 0; i < nl && y < ins.y + ins.h - 4; i++, y += 19) {
        char *tab = strchr(lines[i], '\t');
        if (!tab) continue;
        *tab = 0;
        text(c, FONT_SMALL_BOLD, lines[i], ins.x + 12, y, 0x5a6478, 1);
        char *t2 = strchr(tab + 1, '\t');
        if (t2) {
            *t2 = 0;
            mono_draw(c, FONT_MONO, ins.x + 70, y, tab + 1, (int)strlen(tab + 1), NULL, 0x1c00cf, 0, 12, G.cw);
            text(c, FONT_SMALL, t2 + 1, ins.x + 70 + 12 * G.cw, y, 0x6b7280, 1);
        } else mono_draw(c, FONT_MONO, ins.x + 70, y, tab + 1, (int)strlen(tab + 1), NULL, 0x1c00cf, 0, (int64_t)((insw - 80) / G.cw), G.cw);
    }
    if (avail >= 8 && i64 && y < ins.y + ins.h - 22) small_button(c, rect(ins.x + 12, y, 120, 20), "Go to Pointer", HOT_MEM_GOPTR, 0);
}
static void draw_memory(CGContextRef c, PRect r) {
    const MemInfo *mi = app_meminfo();
    PRect tb = rect(r.x, r.y, r.w, 30);
    vgrad(c, tb, GR2(0xf4f5f7, 0xe2e5ea));
    hline(c, tb.x, tb.x + tb.w, tb.y + tb.h - 1, 0xc9ced6, 1);
    double x = r.x + 8, by = r.y + 4;
    for (int i = 0; i < 2; i++) {
        PRect nb = rect(x + i * 25, by, 24, 22);
        small_button(c, nb, i ? "▶" : "◀", HOT_MEM_NAV, i);
        if (i ? mi->inav + 1 >= mi->nnav : mi->inav <= 0) frect(c, rect(nb.x + 1, nb.y + 1, nb.w - 2, nb.h - 2), 0xf2f2f2, 0.6);
    }
    x += 58;
    PRect gf = rect(x, by, PAP_CLAMP(r.w * 0.16, 110, 220), 22);
    CGPathRef gp = rrect(gf, 5);
    CGContextAddPath(c, gp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, gp);
    strokec(c, 0x9da6b1, 1);
    CGContextStrokePath(c);
    CGPathRelease(gp);
    text(c, FONT_SMALL_BOLD, "Go to", gf.x + 8, by + 15, 0x5a6478, 1);
    text_trunc(c, FONT_MONO, G.mem_expr[0] ? G.mem_expr : "variable, 0x…, sp", gf.x + 48, by + 15, gf.w - 54, G.mem_expr[0] ? 0x1d1d1d : 0x9a9a9a, 1);
    hot_add(gf, HOT_MEM_ADDR, 0, 1);
    x += gf.w + 10;
    PRect acb = rect(x, by, ui_text_width(FONT_SMALL_BOLD, "+ Column") + 20, 22);
    small_button(c, acb, "+ Column", HOT_MEM_ADDCOL, 0);
    x += acb.w + 8;
    PRect fb = rect(x, by, ui_text_width(FONT_SMALL_BOLD, "Follow") + 30, 22);
    small_button(c, fb, "", HOT_MEM_FOLLOW, 0);
    PRect ck = rect(fb.x + 7, by + 5, 12, 12);
    CGPathRef cp = rrect(ck, 3);
    CGContextAddPath(c, cp);
    fillc(c, G.mem_follow ? 0x2f66d2 : 0xffffff, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, cp);
    strokec(c, 0x6b7280, 1);
    CGContextStrokePath(c);
    CGPathRelease(cp);
    if (G.mem_follow) {
        strokec(c, 0xffffff, 1);
        CGContextSetLineWidth(c, 1.6);
        CGContextMoveToPoint(c, ck.x + 2.5, ck.y + 6); CGContextAddLineToPoint(c, ck.x + 5, ck.y + 9); CGContextAddLineToPoint(c, ck.x + 9.5, ck.y + 3);
        CGContextStrokePath(c);
    }
    text(c, FONT_SMALL_BOLD, "Follow", fb.x + 23, by + 15, 0x444444, 1);
    x = fb.x + fb.w + 8;
    PRect fd = rect(x, by, ui_text_width(FONT_SMALL_BOLD, "Find") + 18, 22);
    small_button(c, fd, "Find", HOT_MEM_FIND, 0);
    x += fd.w + 8;
    int64_t nd = 0;
    for (int64_t i = 0; mi->snap && G.mem && i < G.mem_len; i++) nd += mem_snapdiff(mi, G.mem_addr + (uint64_t)i);
    char sl[64];
    if (mi->snap) snprintf(sl, sizeof(sl), "Since Snapshot: %lld", (long long)nd);
    else snprintf(sl, sizeof(sl), "Snapshot");
    mem_toggle(c, &x, by, sl, mi->snap != NULL, HOT_MEM_SNAP);
    mem_toggle(c, &x, by, "Malloc Blocks", mi->heap, HOT_MEM_HEAP);
    small_button(c, rect(x, by, 30, 22), "•••", HOT_MEM_MORE, 0);
    PRect body = rect(r.x, r.y + 30, r.w, r.h - 30);
    if (mi->heap) { draw_heap(c, body); return; }
    int no = app_mem_owners();
    if (no || G.mem_len) {
        PRect lg = rect(body.x, body.y, body.w, 22);
        frect(c, lg, 0xf8f9fb, 1);
        hline(c, lg.x, lg.x + lg.w, lg.y + 21, 0xe3e7ec, 1);
        double lx = lg.x + 10;
        if (no) { text(c, FONT_SMALL_BOLD, "LOCALS", lx, lg.y + 15, 0x8a94a6, 1); lx += 52; }
        char rg[96] = "";
        if (G.mem && G.mem_len) snprintf(rg, sizeof(rg), "0x%llx – 0x%llx%s", (unsigned long long)G.mem_addr, (unsigned long long)(G.mem_addr + (uint64_t)G.mem_len), mi->be ? " · big-endian" : "");
        double rw = rg[0] ? ui_text_width(FONT_SMALL, rg) + 16 : 0;
        for (int i = 0; i < no && lx < lg.x + lg.w - 60 - rw; i++) {
            uint64_t oa, os;
            const char *on = app_mem_owner_info(i, &oa, &os);
            if (!on || !os) continue;
            double w = ui_text_width(FONT_SMALL_BOLD, on) + 14;
            PRect chip = rect(lx, lg.y + 3, w, 16);
            CGPathRef chp = rrect(chip, 8);
            CGContextAddPath(c, chp);
            fillc(c, OWNC[i % 8], 1);
            CGContextFillPath(c);
            CGContextAddPath(c, chp);
            strokec(c, 0xb9c0cc, 1);
            CGContextStrokePath(c);
            CGPathRelease(chp);
            text(c, FONT_SMALL_BOLD, on, chip.x + 7, lg.y + 15, 0x2a3346, 1);
            hot_add(chip, HOT_MEM_OWNER, i, 1);
            lx += w + 6;
        }
        if (rg[0] && lx < lg.x + lg.w - rw) text(c, FONT_SMALL, rg, lg.x + lg.w - rw + 6, lg.y + 15, 0x8a94a6, 1);
        body.y += 22;
        body.h -= 22;
    }
    if (G.mem_err[0] || !G.mem_len) {
        G.mem_pitch = 0;
        if (G.mem_err[0]) text_trunc(c, FONT_UI, G.mem_err, body.x + 12, body.y + 22, body.w - 24, 0xb3261e, 1);
        else text_wrap(c, FONT_UI, "Memory — the raw bytes at a variable, a pointer or an address, in as many columns as you like (+ Column: hex, int, long long, float, binary, text…). Each local variable gets its own colour and its name on the right, struct padding is striped, the stack frames are marked, bytes that changed in the last step turn red and pointers are underlined (⌘-click follows them). Hover a byte to see what it belongs to and which line last changed it. Drag to select, double-click to change a value, right-click for watchpoints, View as Array and bookmarks. To start: stop in the debugger and hover a variable, then click the tooltip — or type a name in Go to.",
                       body.x + 12, body.y + 22, body.w - 30, 18, 0x8f8f8f);
        return;
    }
    int unit = PAP_CLAMP(G.mem_unit, 1, 8), cols = G.mem_cols >= 8 ? G.mem_cols : 16, be = mi->be;
    int has_sel = G.mem_sel >= (int64_t)G.mem_addr && G.mem_sel < (int64_t)G.mem_addr + G.mem_len;
    double insw = has_sel && body.w > 760 ? 270 : 0;
    PRect dump = rect(body.x, body.y, body.w - insw, body.h);
    char cell[80];
    uint8_t zero[8] = { 0 };
    double cw = G.cw, ax0 = dump.x + 10, cx0 = ax0 + 14 * cw;
    x = cx0 - G.mem_sx;
    for (int k = 0; k < G.mem_ncol; k++) {
        int sz = G.mem_col_size[k], kd = G.mem_col_kind[k];
        G.mem_colx[k] = x;
        if (kd >= MXK_ASCII) G.mem_colp[k] = cw;
        else {
            mem_cell(cell, sizeof(cell), zero, sz, kd, be);
            G.mem_colp[k] = ((double)strlen(cell) + 1) * cw;
        }
        G.mem_colw[k] = (double)(cols / sz) * G.mem_colp[k];
        x += G.mem_colw[k] + 2 * cw;
    }
    G.mem_lx = x;
    G.mem_sxmax = PAP_MAX(0.0, x + G.mem_sx + 220 - (dump.x + dump.w));
    G.mem_sx = PAP_CLAMP(G.mem_sx, 0, G.mem_sxmax);
    G.mem_pitch = G.mem_colp[0];
    PRect hdr = rect(dump.x, dump.y, dump.w, 20);
    vgrad(c, hdr, GR2(0xf9fafb, 0xeef1f4));
    hline(c, hdr.x, hdr.x + hdr.w, hdr.y + 19, 0xdde2e8, 1);
    text(c, FONT_SMALL_BOLD, "ADDRESS", ax0, hdr.y + 14, 0x8a94a6, 1);
    PRect cols_clip = rect(cx0 - cw, dump.y, dump.x + dump.w - cx0 + cw, dump.h);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(cols_clip));
    for (int k = 0; k < G.mem_ncol; k++) {
        const MxFmt *f = &MX_FMTS[mx_fmt_find(G.mem_col_size[k], G.mem_col_kind[k])];
        char t[48];
        snprintf(t, sizeof(t), "%s ▾", f->title);
        PRect hb = rect(G.mem_colx[k] - cw * 0.5, hdr.y + 1, PAP_MAX(G.mem_colw[k], ui_text_width(FONT_SMALL_BOLD, t) + 8), 18);
        if (is_pressed(HOT_MEM_COLHDR, k)) frect(c, hb, 0x3b74dc, 0.2);
        int act = G.mem_col_size[k] == unit && G.mem_col_kind[k] == G.mem_kind && G.mem_col_kind[k] < MXK_ASCII;
        text(c, FONT_SMALL_BOLD, t, G.mem_colx[k], hdr.y + 14, act ? 0x2f66d2 : 0x5a6478, 1);
        hot_add(hb, HOT_MEM_COLHDR, k, 1);
        if (G.drag == DRAG_COLMOVE && G.colm_tb < 0 && G.colm_i == k) frect(c, hb, 0x3a73e6, 0.16);
        if (k) vline(c, G.mem_colx[k] - cw * 1.2, dump.y + 3, dump.y + dump.h, 0xe8ebef, 1);
    }
    if (G.drag == DRAG_COLMOVE && G.colm_tb < 0 && G.colm_to >= 0 && G.mem_ncol > 0) {
        int msl = G.colm_to <= G.colm_i ? G.colm_to : G.colm_to + 1;
        double mkx = msl < G.mem_ncol ? G.mem_colx[msl] - cw * 1.2 : G.mem_colx[G.mem_ncol - 1] + G.mem_colw[G.mem_ncol - 1] + cw * 0.6;
        frect(c, rect(mkx - 1, dump.y, 2, dump.h), 0x3a73e6, 1);
    }
    CGContextRestoreGState(c);
    G.mem_gy = dump.y + 24;
    int64_t a0 = PAP_MIN(G.mem_sel, G.mem_sel0), a1 = PAP_MAX(G.mem_sel, G.mem_sel0) + unit - 1;
    int rows = (int)((G.mem_len + cols - 1) / cols);
    int fmatch = G.ov == OV_MEMFIND && mi->patn > 0;
    PRect rowsr = rect(dump.x, dump.y + 20, dump.w, dump.h - 20);
    G.mem_sy = PAP_CLAMP(G.mem_sy, 0, PAP_MAX(0.0, rows * G.lh - rowsr.h + G.lh));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(rowsr));
    for (int ri = (int)(G.mem_sy / G.lh); ri < rows; ri++) {
        double y = G.mem_gy + ri * G.lh - G.mem_sy;
        if (y > rowsr.y + rowsr.h) break;
        double bl = y + G.asc + 1;
        uint64_t ra = G.mem_addr + (uint64_t)ri * (uint64_t)cols;
        uint8_t fm[64] = { 0 };
        for (int64_t s = (int64_t)ri * cols - mi->patn + 1; fmatch && s < (int64_t)ri * cols + cols; s++) {
            if (s < 0 || s + mi->patn > G.mem_len || memcmp(G.mem + s, mi->pat, (size_t)mi->patn)) continue;
            for (int64_t q = PAP_MAX(s, (int64_t)ri * cols); q < s + mi->patn && q < (int64_t)ri * cols + cols; q++) fm[q - (int64_t)ri * cols] = 1;
        }
        for (int i = 0; i < mi->nfr; i++) if (i && mi->fr[i].lo >= ra && mi->fr[i].lo < ra + (uint64_t)cols) hline(c, dump.x + 4, dump.x + dump.w - 4, y, 0x9b6bd1, 0.7);
        if (mi->sp >= ra && mi->sp < ra + (uint64_t)cols) hline(c, dump.x + 4, dump.x + dump.w - 4, y, 0x9b6bd1, 0.35);
        char ad[32];
        int nad = snprintf(ad, sizeof(ad), "%012llx", (unsigned long long)ra);
        mono_draw(c, FONT_MONO, ax0, bl, ad, nad, NULL, ra <= G.mem_target && G.mem_target < ra + (uint64_t)cols ? 0x2f66d2 : 0x8a94a6, 0, 20, cw);
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(rect(cols_clip.x, rowsr.y, cols_clip.w, rowsr.h)));
        for (int k = 0; k < G.mem_ncol; k++) {
            int sz = G.mem_col_size[k], kd = G.mem_col_kind[k];
            double px = G.mem_colp[k], colx = G.mem_colx[k];
            if (colx > dump.x + dump.w || colx + G.mem_colw[k] < cx0 - cw) continue;
            if (kd >= MXK_ASCII) {
                for (int b = 0; b < cols; b++) {
                    int64_t off = (int64_t)ri * cols + b;
                    if (off >= G.mem_len) break;
                    uint64_t a = G.mem_addr + (uint64_t)off;
                    double tx = colx + b * cw;
                    if (has_sel && (int64_t)a >= a0 && (int64_t)a <= a1) frect(c, rect(tx, y + 1, cw, G.lh - 2), 0x3b74dc, 0.28);
                    else if (fm[b]) frect(c, rect(tx, y + 1, cw, G.lh - 2), 0xffe45c, 0.85);
                    uint32_t col = app_mem_changed(a) ? 0xd0352b : 0x007400;
                    if (kd == MXK_UTF8) {
                        uint32_t ucp;
                        int n8 = mx_utf8(G.mem + off, G.mem_len - off, &ucp);
                        if (n8 > 1 && b + n8 <= cols) {
                            char u8[8];
                            memcpy(u8, G.mem + off, (size_t)n8);
                            u8[n8] = 0;
                            text(c, FONT_MONO, u8, tx, bl, col, 1);
                            for (int q = 1; q < n8; q++) if (has_sel && (int64_t)a + q >= a0 && (int64_t)a + q <= a1) frect(c, rect(tx + q * cw, y + 1, cw, G.lh - 2), 0x3b74dc, 0.28);
                            b += n8 - 1;
                            continue;
                        }
                    }
                    uint8_t v = G.mem[off];
                    char ch1 = v >= 32 && v < 127 ? (char)v : '.';
                    mono_draw(c, FONT_MONO, tx, bl, &ch1, 1, NULL, col, 0, 2, cw);
                }
                continue;
            }
            mem_cell(cell, sizeof(cell), zero, sz, kd, be);
            int cdig = (int)strlen(cell);
            for (int u = 0; u < cols / sz; u++) {
                int64_t off = (int64_t)ri * cols + (int64_t)u * sz;
                if (off + sz > G.mem_len) break;
                uint64_t a = G.mem_addr + (uint64_t)off;
                double cx = colx + u * px;
                int sel = (int64_t)a <= a1 && (int64_t)a + sz - 1 >= a0 && has_sel;
                int ow = app_mem_owner(a), ch = 0, sd = 0, pad = 1, fr = 0, wp = -1, fnd = 0;
                for (int q = 0; q < sz; q++) {
                    ch |= app_mem_changed(a + (uint64_t)q);
                    sd |= mem_snapdiff(mi, a + (uint64_t)q);
                    pad &= mem_pad(mi, a + (uint64_t)q);
                    fnd |= fm[u * sz + q];
                    if (wp < 0) wp = mem_wp(mi, a + (uint64_t)q);
                    for (int i = 0; i < mi->nfr; i++) fr |= a + (uint64_t)q >= mi->fr[i].fp && a + (uint64_t)q < mi->fr[i].fp + 16;
                }
                PRect cr = rect(cx - cw * 0.5, y + 1, px, G.lh - 2);
                if (sel) frect(c, rect(cx - cw * 0.3, y + 1, cdig * cw + cw * 0.6, G.lh - 2), 0x3b74dc, 0.28);
                else if (fnd) frect(c, cr, 0xffe45c, 0.85);
                else if (sd) frect(c, cr, 0xffc98a, 0.9);
                else if (fr) frect(c, cr, 0xece3fa, 1);
                else if (pad && mi->nvar) hatch(c, cr);
                else if (ow >= 0) frect(c, cr, OWNC[ow % 8], 1);
                if (wp >= 0) {
                    CGContextAddRect(c, cgr(rect(cr.x + 0.5, cr.y + 0.5, cr.w - 1, cr.h - 1)));
                    strokec(c, 0xd0352b, 1);
                    CGContextSetLineWidth(c, 1.5);
                    CGContextStrokePath(c);
                }
                mem_cell(cell, sizeof(cell), G.mem + off, sz, kd, be);
                mono_draw(c, ch ? FONT_MONO_BOLD : FONT_MONO, cx, bl, cell, (int)strlen(cell), NULL, ch ? 0xd0352b : pad && mi->nvar ? 0x9aa3b2 : 0x1d1d1d, 0, 72, cw);
            }
            for (int b = 0; b + 8 <= cols; b += 8) {
                uint64_t pv;
                if (!mem_ptr(mi, ra + (uint64_t)b, &pv)) continue;
                double ux0 = colx + (b / sz) * px, ux1 = colx + ((b + 7) / sz) * px + cdig * cw;
                hline(c, ux0, ux1, y + G.lh - 3, 0x2f66d2, 0.8);
            }
        }
        if (G.mem_lx + 40 < dump.x + dump.w) mem_labels(c, mi, ra, cols, G.mem_lx, bl - 1, dump.x + dump.w - 6);
        CGContextRestoreGState(c);
    }
    sbar(c, rowsr, rows * G.lh + G.lh, &G.mem_sy);
    if (G.mem_sxmax > 0) sbar_core(c, rowsr, rect(dump.x, rowsr.y + rowsr.h - 11, dump.w - 11, 11), dump.w / (dump.w + G.mem_sxmax), &G.mem_sx, G.mem_sxmax, 0, 1);
    CGContextRestoreGState(c);
    if (insw > 0) mem_inspector(c, mi, rect(body.x + body.w - insw, body.y, insw, body.h), a0, a1, unit);
    if (G.mem_hover >= (int64_t)G.mem_addr && G.mem_hover < (int64_t)G.mem_addr + G.mem_len && !G.ov && G.drag != DRAG_MEM) mem_tip(c, mi, (uint64_t)G.mem_hover, r);
}
int draw_hover_mem(CGContextRef c) {
    const MemInfo *mi = app_meminfo();
    const MxHover *h = &mi->hov;
    size_t el = strlen(h->expr);
    if (!h->ok || !el || strncmp(G.hover_text, h->expr, el) || G.hover_text[el] != ' ' || !dap_active() || run_state() != RS_PAUSED) return 0;
    char ln[48][160];
    uint32_t lc[48];
    int lf[48], n = 0;
    const char *nl = strchr(G.hover_text, '\n');
    snprintf(ln[n], 160, "%.*s", nl ? (int)(nl - G.hover_text) : 159, G.hover_text);
    lc[n] = 0xffffff;
    lf[n++] = FONT_MONO;
    snprintf(ln[n], 160, "%llu byte%s at 0x%llx%s%s", (unsigned long long)h->size, h->size == 1 ? "" : "s", (unsigned long long)h->addr, h->where[0] ? " · " : "", h->where);
    lc[n] = 0xc5d0e0;
    lf[n++] = FONT_SMALL;
    int first_dump = n;
    for (int r0 = 0; r0 < h->nb && n < 40; r0 += 16) {
        size_t k = (size_t)snprintf(ln[n], 160, "+%02x ", r0);
        for (int i = r0; i < r0 + 16; i++) {
            if (i < h->nb) k += (size_t)snprintf(ln[n] + k, 160 - k, "%02x%s", h->b[i], i == r0 + 7 ? "  " : " ");
            else k += (size_t)snprintf(ln[n] + k, 160 - k, "  %s", i == r0 + 7 ? "  " : " ");
        }
        k += (size_t)snprintf(ln[n] + k, 160 - k, " ");
        for (int i = r0; i < r0 + 16 && i < h->nb && k + 2 < 160; i++) ln[n][k++] = h->b[i] >= 32 && h->b[i] < 127 ? (char)h->b[i] : '.';
        ln[n][k] = 0;
        lc[n] = 0xe8eef7;
        lf[n++] = FONT_MONO;
    }
    int last_dump = n;
    if (h->size > 64) { snprintf(ln[n], 160, "… %llu more bytes in Memory", (unsigned long long)(h->size - 64)); lc[n] = 0x9aa8bd; lf[n++] = FONT_SMALL; }
    if (h->ptr) {
        snprintf(ln[n], 160, "→ points to 0x%llx%s%s", (unsigned long long)h->ptr, h->pwhere[0] ? " · " : "", h->pwhere);
        lc[n] = 0x9fd0ff;
        lf[n++] = FONT_SMALL;
        for (int r0 = 0; r0 < h->npb && r0 < 32 && n < 40; r0 += 16) {
            size_t k = (size_t)snprintf(ln[n], 160, "+%02x ", r0);
            for (int i = r0; i < r0 + 16; i++) {
                if (i < h->npb) k += (size_t)snprintf(ln[n] + k, 160 - k, "%02x%s", h->pb[i], i == r0 + 7 ? "  " : " ");
                else k += (size_t)snprintf(ln[n] + k, 160 - k, "  %s", i == r0 + 7 ? "  " : " ");
            }
            k += (size_t)snprintf(ln[n] + k, 160 - k, " ");
            for (int i = r0; i < r0 + 16 && i < h->npb && k + 2 < 160; i++) ln[n][k++] = h->pb[i] >= 32 && h->pb[i] < 127 ? (char)h->pb[i] : '.';
            ln[n][k] = 0;
            lc[n] = 0xe8eef7;
            lf[n++] = FONT_MONO;
        }
    }
    if (h->nf > 1) {
        uint64_t base = h->f[0].addr, end = base, padt = 0;
        snprintf(ln[n], 160, "%s LAYOUT · sizeof %llu", h->pf ? "POINTEE" : "STRUCT", (unsigned long long)h->f[0].size);
        lc[n] = 0x9aa8bd;
        lf[n++] = FONT_SMALL_BOLD;
        int arr = h->f[1].name[strlen(h->f[0].name)] == '[';
        for (int i = 1; i < h->nf && n < 44; i++) {
            const MxVar *f = &h->f[i];
            if (!arr && f->addr > end) {
                snprintf(ln[n], 160, "+%-4llu %-14s %llu B", (unsigned long long)(end - base), "padding", (unsigned long long)(f->addr - end));
                padt += f->addr - end;
                lc[n] = 0xe0a96a;
                lf[n++] = FONT_MONO;
            }
            const char *nm = f->name + strlen(h->f[0].name);
            if (*nm == '.') nm++;
            else if (!strncmp(nm, "->", 2)) nm += 2;
            snprintf(ln[n], 160, "+%-4llu %-14.14s %llu B  %s", (unsigned long long)(f->addr - base), nm, (unsigned long long)f->size, f->type);
            lc[n] = 0xe8eef7;
            lf[n++] = FONT_MONO;
            end = f->addr + f->size;
        }
        if (!arr && h->f[0].size && base + h->f[0].size > end && n < 46) {
            snprintf(ln[n], 160, "+%-4llu %-14s %llu B", (unsigned long long)(end - base), "padding", (unsigned long long)(base + h->f[0].size - end));
            padt += base + h->f[0].size - end;
            lc[n] = 0xe0a96a;
            lf[n++] = FONT_MONO;
        }
        if (padt && n < 47) { snprintf(ln[n], 160, "%llu of %llu bytes are padding — ordering fields from largest to smallest can save it", (unsigned long long)padt, (unsigned long long)h->f[0].size); lc[n] = 0xe0a96a; lf[n++] = FONT_SMALL; }
    }
    snprintf(ln[n], 160, "Click to open in Memory");
    lc[n] = 0x8fa0b8;
    lf[n++] = FONT_SMALL;
    double w = 0;
    for (int i = 0; i < n; i++) w = PAP_MAX(w, lf[i] == FONT_MONO ? (double)strlen(ln[i]) * G.cw : ui_text_width(lf[i], ln[i]));
    w = PAP_MIN(w + 24, G.w - 40);
    double hh = 12 + n * 17, x = PAP_MIN(G.hover_x + 10, G.w - w - 10), y = G.hover_y + 18;
    if (y + hh > G.h - 8) y = PAP_MAX(8.0, G.hover_y - hh - 6);
    PRect pr = rect(x, y, w, hh);
    G.hover_r = pr;
    CGContextSaveGState(c);
    CGColorRef shc = CGColorCreateGenericRGB(0, 0, 0, 0.4);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 3), 8, shc);
    CGPathRef pp = rrect(pr, 6);
    CGContextAddPath(c, pp);
    fillc(c, 0x26334a, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(shc);
    vgrad_path(c, pp, pr, GR2(0x46566e, 0x1f2a3b));
    CGContextAddPath(c, pp);
    strokec(c, 0x0d131c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
    for (int i = 0; i < n; i++) {
        double by = y + 19 + i * 17;
        if (lf[i] != FONT_MONO) { text_trunc(c, lf[i], ln[i], x + 12, by, w - 24, lc[i], 1); continue; }
        mono_draw(c, FONT_MONO, x + 12, by, ln[i], (int)strlen(ln[i]), NULL, lc[i], 0, (int64_t)((w - 24) / G.cw), G.cw);
        if (i < first_dump || i >= last_dump) continue;
        int r0 = (i - first_dump) * 16;
        for (int b = r0; b < r0 + 16 && b < h->nb; b++) {
            const MxHist *hs = mx_hist(h->addr + (uint64_t)b);
            if (!hs || hs->step != mi->step) continue;
            char hx[4];
            snprintf(hx, sizeof(hx), "%02x", h->b[b]);
            int col = 4 + (b - r0) * 3 + (b - r0 >= 8 ? 1 : 0);
            mono_draw(c, FONT_MONO_BOLD, x + 12 + col * G.cw, by, hx, 2, NULL, 0xff7a6e, 0, 2, G.cw);
        }
    }
    return 1;
}
static void draw_problems(CGContextRef c, PRect r) {
    int ne, nw, nn;
    app_prob_counts(&ne, &nw, &nn);
    PRect tb = rect(r.x, r.y, r.w, 30);
    vgrad(c, tb, GR2(0xf4f5f7, 0xe2e5ea));
    hline(c, tb.x, tb.x + tb.w, tb.y + tb.h - 1, 0xc9ced6, 1);
    double x = r.x + 8, by = r.y + 4;
    int cnt[4] = { 0, ne, nw, nn };
    static const char *const nm[4] = { "", "Errors", "Warnings", "Notes" };
    for (int k = 1; k <= 3; k++) {
        char lb[48];
        snprintf(lb, sizeof(lb), "%d %s", cnt[k], cnt[k] == 1 ? (k == 1 ? "Error" : k == 2 ? "Warning" : "Note") : nm[k]);
        double w = ui_text_width(FONT_SMALL_BOLD, lb) + 34;
        PRect b = rect(x, by, w, 22);
        int on = !G.prob_hide[k];
        CGPathRef p = rrect(b, 5);
        if (is_pressed(HOT_PROB_SEV, k)) vgrad_path(c, p, b, GR2(0xbdbdbd, 0xa5a5a5));
        else if (on) vgrad_path(c, p, b, GR2(0xffffff, 0xeef1f5));
        else vgrad_path(c, p, b, GR2(0xdedede, 0xcfcfcf));
        CGContextAddPath(c, p);
        strokec(c, on ? 0x8d97a6 : 0xa8a8a8, 1);
        CGContextSetLineWidth(c, 1);
        CGContextStrokePath(c);
        CGPathRelease(p);
        CGContextSaveGState(c);
        if (!on) CGContextSetAlpha(c, 0.4);
        sev_icon(c, k, b.x + 8, b.y + 5);
        CGContextRestoreGState(c);
        text(c, FONT_SMALL_BOLD, lb, b.x + 25, b.y + 15, on ? 0x2a3346 : 0x8a8a8a, 1);
        hot_add(b, HOT_PROB_SEV, k, 1);
        x += w + 6;
    }
    x += 6;
    PRect sf = rect(x, by, PAP_CLAMP(r.w * 0.22, 120, 260), 22);
    CGPathRef sp = rrect(sf, 11);
    CGContextAddPath(c, sp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, sp);
    strokec(c, G.prob_filter[0] ? 0x2f66d2 : 0x9da6b1, 1);
    CGContextStrokePath(c);
    CGPathRelease(sp);
    strokec(c, 0x8a94a6, 1);
    CGContextSetLineWidth(c, 1.4);
    CGContextStrokeEllipseInRect(c, CGRectMake(sf.x + 9, sf.y + 6, 7, 7));
    CGContextMoveToPoint(c, sf.x + 15, sf.y + 12); CGContextAddLineToPoint(c, sf.x + 18, sf.y + 15);
    CGContextStrokePath(c);
    text_trunc(c, FONT_SMALL, G.prob_filter[0] ? G.prob_filter : "Filter", sf.x + 24, sf.y + 15, sf.w - (G.prob_filter[0] ? 50 : 32), G.prob_filter[0] ? 0x1d1d1d : 0x9a9a9a, 1);
    hot_add(sf, HOT_PROB_SEARCH, 0, 1);
    if (G.prob_filter[0]) {
        PRect xb = rect(sf.x + sf.w - 21, sf.y + 4, 14, 14);
        fillc(c, is_pressed(HOT_PROB_CLEAR, 0) ? 0x6b7280 : 0xa3abb8, 1);
        CGContextFillEllipseInRect(c, cgr(xb));
        strokec(c, 0xffffff, 1);
        CGContextSetLineWidth(c, 1.5);
        CGContextMoveToPoint(c, xb.x + 4.5, xb.y + 4.5); CGContextAddLineToPoint(c, xb.x + 9.5, xb.y + 9.5);
        CGContextMoveToPoint(c, xb.x + 9.5, xb.y + 4.5); CGContextAddLineToPoint(c, xb.x + 4.5, xb.y + 9.5);
        CGContextStrokePath(c);
        hot_add(rect(xb.x - 4, sf.y, 22, sf.h), HOT_PROB_CLEAR, 0, 1);
    }
    int done = 0, total = 0;
    double rx = r.x + r.w - 8;
    if (an_progress(&done, &total)) {
        char pg[64];
        snprintf(pg, sizeof(pg), "Analyzing… %d / %d", done, total);
        double pw = ui_text_width(FONT_SMALL_BOLD, pg);
        text(c, FONT_SMALL_BOLD, pg, rx - pw, by + 15, 0x2f66d2, 1);
    } else {
        static const char *const al[2] = { "Analyze File", "Analyze Project" };
        char rl[40];
        snprintf(rl, sizeof(rl), "Rules%s%s ▾", G.rules & 1 ? " · MISRA" : "", G.rules & 2 ? " · CERT" : "");
        double rw = ui_text_width(FONT_SMALL_BOLD, rl) + 22;
        rx -= rw;
        small_button(c, rect(rx, by, rw, 22), rl, HOT_PROB_RULES, 0);
        rx -= 12;
        int nfx = app_fix_count();
        if (nfx) {
            char fxl[40];
            snprintf(fxl, sizeof(fxl), "Fix All (%d)", nfx);
            double w = ui_text_width(FONT_SMALL_BOLD, fxl) + 22;
            rx -= w;
            small_button(c, rect(rx, by, w, 22), fxl, HOT_PROB_FIXALL, 0);
            rx -= 12;
        }
        for (int k = 1; k >= 0; k--) {
            double w = ui_text_width(FONT_SMALL_BOLD, al[k]) + 22;
            rx -= w;
            small_button(c, rect(rx, by, w, 22), al[k], HOT_PROB_ANALYZE, k);
            rx -= 6;
        }
    }
    PRect list = rect(r.x, r.y + 30, r.w, r.h - 30);
    const PRow *rows;
    int nr = app_prob_rows(&rows);
    const Problem *all;
    app_problems(&all);
    if (!nr && (G.prob_filter[0] || ne + nw + nn)) {
        char t[900];
        RuleRow rr;
        int mis = strcasestr(G.prob_filter, "MISRA") != NULL, nas = strcasestr(G.prob_filter, "NASA") != NULL, ru = G.prob_filter[0] && rules_find(G.prob_filter, &rr),
            on = (G.rules & (nas ? RU_NASA : mis ? RU_MISRA : RU_CERT)) != 0;
        if (!G.prob_filter[0]) snprintf(t, sizeof(t), "Every problem is hidden — turn Errors, Warnings or Notes back on with the buttons above.");
        else if (ru) snprintf(t, sizeof(t), "No problem matches “%s”.\n%s (%s): %s.\nFound by: %s, when you press Analyze File or Analyze Project%s.", G.prob_filter, rr.code, rr.sev, rr.what, rr.how,
                              on ? "" : nas ? " with NASA ticked in Rules ▾ (off now)" : mis ? " with MISRA ticked in Rules ▾ (off now)" : " with CERT ticked in Rules ▾ (off now)");
        else snprintf(t, sizeof(t), "No problem matches “%s”. The filter looks in the message, the file name and the rule code.", G.prob_filter);
        double ty = text_wrap(c, FONT_UI, t, list.x + 12, list.y + 22, list.w - 30, 18, 0x6b7280) + 4;
        if (G.prob_filter[0]) {
            double bw = ui_text_width(FONT_SMALL_BOLD, "Clear Filter") + 22;
            small_button(c, rect(list.x + 12, ty, bw, 22), "Clear Filter", HOT_PROB_CLEAR, 0);
            if (ru) small_button(c, rect(list.x + 24 + bw, ty, ui_text_width(FONT_SMALL_BOLD, "Check This File for It") + 22, 22), "Check This File for It", HOT_PROB_ANALYZE, 2);
        }
        return;
    }
    if (!nr) {
        text_wrap(c, FONT_UI, "Problems — errors and warnings in your code, from the compiler when you Run or Debug, from clangd while you type, from Analyze (clang static analyzer and clang-tidy, when installed) and from the sanitizers while the program runs. Click one to jump to its line; ⌘' goes to the next one; Fix applies clangd's correction.",
                  list.x + 12, list.y + 22, list.w - 30, 18, 0x8f8f8f);
        return;
    }
    const double RH = 22;
    G.prob_sy = PAP_CLAMP(G.prob_sy, 0, PAP_MAX(0.0, nr * RH - list.h + RH));
    static const char *const src[] = { "build", "clangd", "analyzer", "clang-tidy", "sanitizer", "runtime", "MISRA", "CERT", "NASA" };
    static const uint32_t srcc[] = { 0x6b7280, 0x2f66d2, 0x8e44ad, 0x0f8f7f, 0xc0392b, 0x8a5a00, 0x0b6e4f, 0xb4530a, 0x1f4e9c };
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int i = (int)(G.prob_sy / RH); i < nr; i++) {
        double y = list.y + i * RH - G.prob_sy;
        if (y > list.y + list.h) break;
        const PRow *w = &rows[i];
        const Problem *p = &all[w->idx];
        PRect row = rect(list.x, y, list.w, RH);
        double b = y + 15.5;
        hot_add(row, HOT_PROB_ROW, i, 1);
        if (w->kind == 0) {
            vgrad(c, row, GR2(0xf3f5f8, 0xe8ecf1));
            hline(c, row.x, row.x + row.w, y + RH - 1, 0xd5dae1, 1);
            disclosure(c, list.x + 8, y + 5, app_prob_open(-1 - w->idx));
            const char *bn = strrchr(p->path, '/');
            double nw0 = text_trunc(c, FONT_UI_BOLD, p->path[0] ? (bn ? bn + 1 : p->path) : "(no file)", list.x + 24, b, list.w * 0.4, 0x1d2433, 1);
            if (bn && p->path[0]) {
                char dir[1024];
                snprintf(dir, sizeof(dir), "%.*s", (int)(bn - p->path), p->path);
                text_trunc(c, FONT_SMALL, dir, list.x + 32 + nw0, b, list.w * 0.45, 0x8a94a6, 1);
            }
            char cn[32];
            snprintf(cn, sizeof(cn), "%d", w->n);
            double cw = ui_text_width(FONT_SMALL_BOLD, cn) + 14;
            PRect pill = rect(list.x + list.w - cw - 10, y + 4, cw, 14);
            CGPathRef pp = rrect(pill, 7);
            CGContextAddPath(c, pp);
            fillc(c, 0x9aa5b8, 1);
            CGContextFillPath(c);
            CGPathRelease(pp);
            text(c, FONT_SMALL_BOLD, cn, pill.x + 7, y + 15, 0xffffff, 1);
            continue;
        }
        if (w->kind == 1) {
            frect(c, row, w->idx == G.prob_sel ? 0xdce8fb : 0xffffff, 1);
            double x0 = list.x + 22;
            if (w->n) { disclosure(c, x0, y + 5, app_prob_open(w->idx)); hot_add(rect(x0 - 4, y, 18, RH), HOT_PROB_TOGGLE, i, 1); }
            sev_icon(c, p->severity, x0 + 16, y + 5);
            double tx = x0 + 34;
            if (p->line >= 0) {
                char lc[32];
                snprintf(lc, sizeof(lc), "%d:%d", p->line + 1, p->col + 1);
                text(c, FONT_SMALL, lc, tx, b, 0x8a94a6, 1);
                tx += 52;
            }
            double right = list.x + list.w - 10;
            const char *sname = p->src >= 0 && p->src <= PS_NASA ? src[p->src] : "";
            double bw = ui_text_width(FONT_SMALL_BOLD, sname) + 12;
            right -= bw;
            PRect bd = rect(right, y + 4, bw, 14);
            CGPathRef bp = rrect(bd, 3);
            CGContextAddPath(c, bp);
            strokec(c, srcc[p->src <= PS_NASA ? p->src : 0], 1);
            CGContextSetLineWidth(c, 1);
            CGContextStrokePath(c);
            CGPathRelease(bp);
            text(c, FONT_SMALL_BOLD, sname, bd.x + 6, y + 15, srcc[p->src <= PS_NASA ? p->src : 0], 1);
            if (app_prob_fixable(p)) {
                double fw = ui_text_width(FONT_SMALL_BOLD, "Fix") + 18;
                right -= fw + 8;
                small_button(c, rect(right, y + 2, fw, 18), "Fix", HOT_PROB_FIX, i);
            }
            double cw = p->code[0] ? PAP_MIN(ui_text_width(FONT_SMALL, p->code) + 10, 220.0) : 0;
            double mw = text_trunc(c, FONT_UI, p->msg, tx, b, PAP_MAX(30.0, right - tx - cw - 14), 0x1d1d1d, 1);
            if (cw > 0) text_trunc(c, FONT_SMALL, p->code, tx + mw + 8, b, cw, 0x8a94a6, 1);
            continue;
        }
        frect(c, row, 0xfafbfc, 1);
        double x0 = list.x + 66;
        if (p->path[0] && p->line >= 0) {
            if (p->src != PS_SAN) sev_icon(c, 3, x0 - 16, y + 5);
            double fw = text_trunc(c, p->src == PS_SAN ? FONT_MONO : FONT_UI, p->msg, x0, b, list.w * 0.55, p->sys ? 0x9aa3b2 : 0x2a3346, 1);
            const char *bn = strrchr(p->path, '/');
            char loc[1100];
            snprintf(loc, sizeof(loc), "%s:%d", bn ? bn + 1 : p->path, p->line + 1);
            text_trunc(c, FONT_SMALL, loc, x0 + fw + 12, b, list.w - (x0 + fw + 12 - list.x) - 10, p->sys ? 0x9aa3b2 : 0x2f66d2, 1);
        } else text_trunc(c, p->msg[0] == '#' ? FONT_MONO : FONT_UI, p->msg, x0, b, list.w - (x0 - list.x) - 10, p->msg[0] == '#' ? 0x9aa3b2 : 0x6b7280, 1);
    }
    sbar(c, list, nr * RH + RH, &G.prob_sy);
    CGContextRestoreGState(c);
}
static void perf_chart(CGContextRef c, PRect r, const char *title, const char *val, const char *peak, const float *d, int n, int head, double maxv, uint32_t col) {
    text(c, FONT_SMALL_BOLD, title, r.x, r.y + 12, 0x5a6478, 1);
    double tw = ui_text_width(FONT_SMALL_BOLD, title);
    text(c, FONT_UI_BOLD, val, r.x + tw + 8, r.y + 13, 0x1d1d1d, 1);
    double pw = ui_text_width(FONT_SMALL, peak);
    text(c, FONT_SMALL, peak, r.x + r.w - pw, r.y + 12, 0x8a94a6, 1);
    PRect g = rect(r.x, r.y + 20, r.w, r.h - 20);
    frect(c, g, 0xf6f8fb, 1);
    for (int k = 1; k < 4; k++) hline(c, g.x, g.x + g.w, g.y + g.h * k / 4, 0xe3e7ec, 1);
    int m = PAP_MIN(n, (int)g.w);
    if (m < 2 || maxv <= 0) return;
    CGMutablePathRef p = CGPathCreateMutable();
    for (int i = 0; i < m; i++) {
        int idx = (head - m + i + PERF_N) % PERF_N;
        double x = g.x + g.w - (m - 1 - i) * (g.w / PAP_MAX(m - 1, 1)) , y = g.y + g.h - PAP_MIN(1.0, d[idx] / maxv) * (g.h - 2);
        if (!i) CGPathMoveToPoint(p, NULL, x, g.y + g.h);
        CGPathAddLineToPoint(p, NULL, x, y);
    }
    CGPathAddLineToPoint(p, NULL, g.x + g.w, g.y + g.h);
    CGPathCloseSubpath(p);
    CGContextAddPath(c, p);
    fillc(c, col, 0.18);
    CGContextFillPath(c);
    CGMutablePathRef q = CGPathCreateMutable();
    for (int i = 0; i < m; i++) {
        int idx = (head - m + i + PERF_N) % PERF_N;
        double x = g.x + g.w - (m - 1 - i) * (g.w / PAP_MAX(m - 1, 1)), y = g.y + g.h - PAP_MIN(1.0, d[idx] / maxv) * (g.h - 2);
        if (!i) CGPathMoveToPoint(q, NULL, x, y);
        else CGPathAddLineToPoint(q, NULL, x, y);
    }
    CGContextAddPath(c, q);
    strokec(c, col, 1);
    CGContextSetLineWidth(c, 1.5);
    CGContextStrokePath(c);
    CGPathRelease(p);
    CGPathRelease(q);
}
static void perf_marks(CGContextRef c, PRect r, const Perf *pf) {
    PRect g = rect(r.x, r.y + 20, r.w, r.h - 20);
    int m = PAP_MIN(pf->n, (int)g.w);
    if (m < 2) return;
    for (int i = 0; i < m; i++) {
        int idx = (pf->head - m + i + PERF_N) % PERF_N;
        if (!pf->mark[idx]) continue;
        double x = floor(g.x + g.w - (m - 1 - i) * (g.w / PAP_MAX(m - 1, 1))) + 0.5;
        uint32_t col = pf->mark[idx] == 2 ? 0xd0352b : 0xe08a00;
        vline(c, x, g.y, g.y + g.h, col, 0.8);
        fillc(c, col, 1);
        CGContextMoveToPoint(c, x - 4, g.y);
        CGContextAddLineToPoint(c, x + 4, g.y);
        CGContextAddLineToPoint(c, x, g.y + 5);
        CGContextClosePath(c);
        CGContextFillPath(c);
    }
}
static void stat_tile(CGContextRef c, PRect t, const char *label, const char *val, const char *sub) {
    CGPathRef p = rrect(t, 6);
    CGContextAddPath(c, p);
    fillc(c, 0xf6f8fb, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, p);
    strokec(c, 0xe0e4ea, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    text_trunc(c, FONT_SMALL_BOLD, label, t.x + 8, t.y + 14, t.w - 16, 0x8a94a6, 1);
    text_trunc(c, FONT_UI_BOLD, val, t.x + 8, t.y + 32, t.w - 16, 0x1d1d1d, 1);
    text_trunc(c, FONT_SMALL, sub, t.x + 8, t.y + 47, t.w - 16, 0x6b7280, 1);
}
static void perf_cpu(CGContextRef c, PRect r, const void *ctx) {
    const Perf *pf = ctx;
    int last = (pf->head + PERF_N - 1) % PERF_N;
    char v[64], pk[96];
    snprintf(v, sizeof(v), "%.0f%%", pf->n ? pf->cpu[last] : 0);
    snprintf(pk, sizeof(pk), "peak %.0f%% · %.2f s of CPU time", pf->peak_cpu, pf->cpu_secs);
    PRect g = rect(r.x + 12, r.y + 6, r.w - 24, r.h - 12);
    perf_chart(c, g, "", v, pk, pf->cpu, pf->n, pf->head, PAP_MAX(100.0, pf->peak_cpu * 1.1), 0x2f66d2);
    perf_marks(c, g, pf);
}
static void perf_mem(CGContextRef c, PRect r, const void *ctx) {
    const Perf *pf = ctx;
    int last = (pf->head + PERF_N - 1) % PERF_N;
    char v[64], pk[96], pb[32];
    fmt_bytes(v, sizeof(v), pf->n ? pf->mem[last] : 0);
    fmt_bytes(pb, sizeof(pb), pf->peak_mem);
    snprintf(pk, sizeof(pk), "peak %s", pb);
    PRect g = rect(r.x + 12, r.y + 6, r.w - 24, r.h - 12);
    perf_chart(c, g, "", v, pk, pf->mem, pf->n, pf->head, PAP_MAX(1e6, pf->peak_mem * 1.15), 0x3d9a4c);
    perf_marks(c, g, pf);
}
static void perf_counters(CGContextRef c, PRect r, const void *ctx) {
    const Perf *pf = ctx;
    char a[6][64], b[6][64];
    fmt_bytes(a[0], 64, pf->disk_r);
    fmt_bytes(b[0], 64, pf->r_disk_r);
    strncat(b[0], "/s", 63 - strlen(b[0]));
    fmt_bytes(a[1], 64, pf->disk_w);
    fmt_bytes(b[1], 64, pf->r_disk_w);
    strncat(b[1], "/s", 63 - strlen(b[1]));
    snprintf(a[2], 64, "%.0f", pf->faults);
    snprintf(b[2], 64, "%.0f/s · %.0f page-ins", pf->r_faults, pf->pageins);
    snprintf(a[3], 64, "%.0f", pf->csw);
    snprintf(b[3], 64, "%.0f/s", pf->r_csw);
    snprintf(a[4], 64, "%.0f", pf->syscalls);
    snprintf(b[4], 64, "%.0f/s", pf->r_sys);
    snprintf(a[5], 64, "%d", pf->threads);
    snprintf(b[5], 64, "%s", pf->alive ? "running" : "finished");
    static const char *const lab[6] = { "DISK READ", "DISK WRITE", "PAGE FAULTS", "CONTEXT SWITCHES", "SYSTEM CALLS", "THREADS" };
    int nt = PAP_CLAMP((int)((r.w - 16) / 150), 1, 6), rows = PAP_CLAMP((int)((r.h - 8) / 62), 1, 6);
    double tw = (r.w - 24 - (nt - 1) * 8) / nt;
    for (int k = 0; k < 6 && k < nt * rows; k++) {
        int i = G.card_order[k];
        PRect t = rect(r.x + 12 + (k % nt) * (tw + 8), r.y + 8 + (k / nt) * 62, tw, 54);
        stat_tile(c, t, lab[i], a[i], b[i]);
        hot_add(t, HOT_PERF_CARD, i, 1);
    }
}
static void perf_threads(CGContextRef c, PRect r, const void *ctx) {
    const Perf *pf = ctx;
    double ty = r.y - 20;
    static const char *const states[] = { "?", "running", "stopped", "waiting", "uninterruptible", "halted" };
    double cx[4] = { r.x + 12, r.x + r.w * 0.40, r.x + r.w * 0.58, r.x + r.w * 0.74 };
    static const char *const heads[] = { "Thread", "State", "CPU now", "CPU time" };
    for (int k = 0; k < 4; k++) text(c, FONT_SMALL_BOLD, heads[k], cx[k], ty + 34, 0x8a94a6, 1);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(r.x, ty + 40, r.w, r.y + r.h - ty - 40));
    for (int i = 0; i < pf->nth; i++) {
        const PerfThread *t = &pf->th[i];
        double y = ty + 40 + i * 19;
        if (y > r.y + r.h) break;
        if (i & 1) frect(c, rect(r.x, y, r.w, 19), 0xf6f8fb, 1);
        char nm[96], cu[32], ct[32];
        snprintf(nm, sizeof(nm), "#%d %s", i + 1, t->name);
        snprintf(cu, sizeof(cu), "%.1f%%", t->cpu);
        snprintf(ct, sizeof(ct), "%.2f s", t->secs);
        text_trunc(c, FONT_UI, nm, cx[0], y + 14, cx[1] - cx[0] - 10, 0x1d1d1d, 1);
        text(c, FONT_SMALL, states[t->state >= 1 && t->state <= 5 ? t->state : 0], cx[1], y + 14, t->state == 1 ? 0x2a8a1f : 0x6b6b6b, 1);
        frect(c, rect(cx[2], y + 6, PAP_MIN(t->cpu, 100.0) * 0.5, 8), 0x2f66d2, 0.5);
        text(c, FONT_SMALL, cu, cx[2] + 56, y + 14, 0x1d1d1d, 1);
        text(c, FONT_SMALL, ct, cx[3], y + 14, 0x1d1d1d, 1);
    }
    CGContextRestoreGState(c);
}
static void perf_live(CGContextRef c, PRect r, const Perf *pf) {
    if (!pf->pid) {
        text_wrap(c, FONT_UI, "Live — CPU and memory of your running program, measured twice a second, with disk traffic, page faults, context switches and system calls. Orange marks show where the debugger paused it, red where it crashed. Profile finds the functions that use the CPU, Leaks finds memory that is never freed, and Memory Map shows how memory is split into heap, stack, code and globals.\nStart the program with Run (⌘R) or Debug (⌘Y).",
                  r.x + 12, r.y + 22, r.w - 30, 18, 0x8f8f8f);
        return;
    }
    static Sect S[4] = { { "CPU", perf_cpu }, { "MEMORY", perf_mem }, { "COUNTERS", perf_counters }, { "THREADS", perf_threads } };
    snprintf(S[3].title, sizeof(S[3].title), "THREADS — %d", pf->threads);
    dock_draw(c, r, DOCK_PERF, S, pf);
}
static int user_module(const char *m, const char *prog) {
    return m && *m && prog && *prog && !strcmp(m, prog);
}
static void perf_profile(CGContextRef c, PRect r, const Prof *pr, const Perf *pf) {
    if (pr->busy[PJ_SAMPLE]) {
        double el = (now_ms() - pr->started[PJ_SAMPLE]) / 1000.0;
        char t[96];
        snprintf(t, sizeof(t), "Sampling the program 1000 times a second… %.0f / %d s", PAP_MIN(el, (double)pr->secs), pr->secs);
        text(c, FONT_UI_BOLD, t, r.x + 14, r.y + 26, 0x2f66d2, 1);
        frect(c, rect(r.x + 14, r.y + 38, 300, 6), 0xe3e7ec, 1);
        frect(c, rect(r.x + 14, r.y + 38, 300 * PAP_MIN(1.0, el / PAP_MAX(1, pr->secs)), 6), 0x2f66d2, 1);
        plat_redraw();
        return;
    }
    if (!pr->ntree) {
        text_wrap(c, FONT_UI, pr->err[PJ_SAMPLE][0] ? pr->err[PJ_SAMPLE] : "Profile — finds where your program spends its time. While it runs, press Profile: macOS's own sampler (sample, part of the system) records the call stack of every thread 1000 times a second. Hot Functions lists the functions that were running most often; the Call Tree shows who called them. Click a line with a file name to open it.",
                  r.x + 12, r.y + 22, r.w - 30, 18, pr->err[PJ_SAMPLE][0] ? 0xb3261e : 0x8f8f8f);
        return;
    }
    const char *prog = pf->name;
    Cols prc;
    const double pdef[2] = { PAP_CLAMP(r.w * 0.36, 260, 460), 0 };
    cols_init(&prc, TB_PROF, r.x, r.x + r.w, pdef, 2, 0);
    double lw = colw_of(&prc, 0);
    PRect L = rect(r.x, r.y, lw, r.h), R = rect(r.x + lw + 1, r.y, r.w - lw - 1, r.h);
    Cols hc;
    double hfm = 0;
    for (int i = 0; i < pr->nhot && i < 200; i++) hfm = PAP_MAX(hfm, ui_text_width(FONT_UI_BOLD, pr->hot[i].func));
    const double hdef[2] = { PAP_CLAMP(hfm + 14, 60, (L.w - 122) * 0.75), 0 };
    cols_init(&hc, TB_HOT, L.x + 122, L.x + L.w, hdef, 2, 2);
    vline(c, r.x + lw, r.y, r.y + r.h, 0xd5dae1, 1);
    char hh[96];
    snprintf(hh, sizeof(hh), "HOT FUNCTIONS — %d samples", pr->total);
    const char *hl[2] = { hh, "LIBRARY" };
    cols_header(c, &hc, L, hl);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(L.x, L.y + 20, L.w, L.h - 20));
    G.phot_sy = PAP_CLAMP(G.phot_sy, 0.0, PAP_MAX(0.0, pr->nhot * 20.0 + 20 - (L.h - 20)));
    for (int i = (int)(G.phot_sy / 20); i < pr->nhot; i++) {
        double y = L.y + 20 + i * 20 - G.phot_sy;
        if (y > L.y + L.h) break;
        const PHot *h = &pr->hot[i];
        double pct = pr->total ? 100.0 * h->count / pr->total : 0;
        PRect row = rect(L.x, y, L.w, 20);
        frect(c, row, (i & 1) ? 0xf6f8fb : 0xffffff, 1);
        frect(c, rect(L.x + 8, y + 6, PAP_MIN(1.0, pct / 100.0) * 60, 8), 0xe0453a, 0.6);
        char pc[32];
        snprintf(pc, sizeof(pc), "%.1f%%", pct);
        text(c, FONT_SMALL_BOLD, pc, L.x + 74, y + 14, 0x1d1d1d, 1);
        int mine = user_module(h->module, prog);
        double fw = text_trunc(c, mine ? FONT_UI_BOLD : FONT_UI, h->func, hc.l[0], y + 14.5, colw_of(&hc, 0) - 8, mine ? 0x1d1d1d : 0x6b7280, 1);
        double fend = hc.l[0] + TT_NAT;
        col_fit(&hc, 0, fend);
        double mx = hc.l[1];
        (void)fw;
        text_trunc(c, FONT_SMALL, h->module, mx, y + 14, hc.r[1] - mx - 10, 0x9aa3b2, 1);
        col_fit(&hc, 1, hc.l[1] + TT_NAT);
        G.colfit[TB_PROF][0] = PAP_MAX(G.colfit[TB_PROF][0], PAP_MAX(fend, mx + TT_NAT) + 14 - L.x);
        hot_add(row, HOT_PROF_HOT, i, 1);
    }
    sbar(c, rect(L.x, L.y + 20, L.w, L.h - 20), pr->nhot * 20.0 + 20, &G.phot_sy);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(L));
    cols_edges(c, &hc, L.y, PAP_MIN(L.y + L.h, L.y + 20 + pr->nhot * 20.0 - G.phot_sy), 0);
    CGContextRestoreGState(c);
    Cols tc;
    double tfm = 0;
    for (int i = 0; i < pr->ntree && i < 400; i++) tfm = PAP_MAX(tfm, 116 + PAP_MIN(pr->tree[i].depth, 40) * 12 + ui_text_width(FONT_UI_BOLD, pr->tree[i].func));
    const double tdef[2] = { PAP_CLAMP(tfm + 12, 120, R.w - 120), 0 };
    cols_init(&tc, TB_TREE, R.x, R.x + R.w, tdef, 2, 2);
    static const char *const tl[2] = { "CALL TREE — inclusive time", "FILE · click to open" };
    cols_header(c, &tc, R, tl);
    PRect list = rect(R.x, R.y + 20, R.w, R.h - 20);
    int skip = -1, row = 0;
    double sy = G.pv_sy[1];
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int i = 0; i < pr->ntree; i++) {
        const PNode *n = &pr->tree[i];
        if (skip >= 0 && n->depth > skip) continue;
        skip = -1;
        double y = list.y + row * 20 - sy;
        row++;
        int kids = i + 1 < pr->ntree && pr->tree[i + 1].depth > n->depth;
        if (!n->open && kids) skip = n->depth;
        if (y + 20 < list.y || y > list.y + list.h) continue;
        PRect rr = rect(list.x, y, list.w, 20);
        frect(c, rr, (row & 1) ? 0xffffff : 0xf8f9fb, 1);
        hot_add(rr, HOT_PROF_NODE, i, 1);
        double x = tc.l[0] + 8 + PAP_MIN(n->depth, 40) * 12;
        if (kids) {
            fillc(c, 0x6a7690, 1);
            if (n->open) { CGContextMoveToPoint(c, x, y + 7); CGContextAddLineToPoint(c, x + 9, y + 7); CGContextAddLineToPoint(c, x + 4.5, y + 13); }
            else { CGContextMoveToPoint(c, x + 2, y + 5); CGContextAddLineToPoint(c, x + 2, y + 15); CGContextAddLineToPoint(c, x + 8, y + 10); }
            CGContextClosePath(c);
            CGContextFillPath(c);
            hot_add(rect(x - 4, y, 18, 20), HOT_PROF_TOG, i, 1);
        }
        double pct = pr->total ? 100.0 * n->count / pr->total : 0;
        char pc[48];
        snprintf(pc, sizeof(pc), "%.1f%%", pct);
        double px = x + 14;
        frect(c, rect(px, y + 6, PAP_MIN(1.0, pct / 100.0) * 34, 8), 0x2f66d2, 0.45);
        text(c, FONT_SMALL_BOLD, pc, px + 38, y + 14, 0x1d1d1d, 1);
        int mine = user_module(n->module, prog);
        double fx = px + 86;
        double fw = text_trunc(c, mine ? FONT_UI_BOLD : FONT_UI, n->func, fx, y + 14.5, PAP_MAX(30.0, tc.r[0] - fx - 10), mine || !n->module[0] ? 0x1d1d1d : 0x6b7280, 1);
        col_fit(&tc, 0, fx + TT_NAT);
        char loc[200];
        if (n->file[0]) snprintf(loc, sizeof(loc), "%s:%d", n->file, n->line);
        else snprintf(loc, sizeof(loc), "%s", n->module);
        double lx = tc.l[1];
        (void)fw;
        text_trunc(c, FONT_SMALL, loc, lx, y + 14, PAP_MAX(20.0, tc.r[1] - lx - 10), n->file[0] ? 0x2f66d2 : 0x9aa3b2, 1);
        col_fit(&tc, 1, tc.l[1] + TT_NAT);
    }
    sbar(c, list, row * 20.0 + 20, &G.pv_sy[1]);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(R));
    cols_edges(c, &tc, R.y, PAP_MIN(list.y + list.h, list.y + row * 20.0 - sy), 0);
    CGContextRestoreGState(c);
    split_edge(TB_PROF, r.x + lw, r.y, r.y + r.h);
    G.pv_sy[1] = PAP_CLAMP(G.pv_sy[1], 0, PAP_MAX(0.0, row * 20 - list.h + 20));
}
static void perf_leaks(CGContextRef c, PRect r, const Prof *pr) {
    if (pr->busy[PJ_LEAKS]) { text(c, FONT_UI_BOLD, "Looking for leaked memory…", r.x + 14, r.y + 26, 0x2f66d2, 1); plat_redraw(); return; }
    if (!pr->leak_done || pr->err[PJ_LEAKS][0]) {
        text_wrap(c, FONT_UI, pr->err[PJ_LEAKS][0] ? pr->err[PJ_LEAKS] : "Leaks — memory your program allocated (malloc, new) and can no longer reach, so it can never be freed. Run with Leak Check (⌥⇧⌘L) runs the program under macOS's own leaks tool and reports at exit, with the line that allocated each leaked block. Check Now looks at the running program right now.",
                  r.x + 12, r.y + 22, r.w - 30, 18, pr->err[PJ_LEAKS][0] ? 0xb3261e : 0x8f8f8f);
        return;
    }
    char hd[160], bb[32];
    fmt_bytes(bb, sizeof(bb), (double)pr->leak_bytes);
    if (pr->leak_count) snprintf(hd, sizeof(hd), "%d LEAK%s — %s NEVER FREED%s", pr->leak_count, pr->leak_count == 1 ? "" : "S", bb, pr->leak_stacks ? "" : " · run with Leak Check to see where they were allocated");
    else snprintf(hd, sizeof(hd), "NO LEAKS — every allocation was freed or is still reachable");
    section_header(c, r, hd);
    if (!pr->leak_count) {
        sev_icon(c, 3, r.x + 14, r.y + 34);
        text(c, FONT_UI, "No leaked memory found.", r.x + 34, r.y + 44, 0x2a8a1f, 1);
        return;
    }
    PRect list = rect(r.x, r.y + 20, r.w, r.h - 20);
    double sy = G.pv_sy[2];
    int row = 0;
    Cols lc;
    const double ldef[2] = { list.w * 0.5 + 12, 0 };
    cols_init(&lc, TB_LEAK, list.x + 50, list.x + list.w, ldef, 2, 0);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int i = 0; i < pr->nleaks; i++) {
        const PLeak *l = &pr->leaks[i];
        double y = list.y + row++ * 22 - sy;
        PRect rr = rect(list.x, y, list.w, 22);
        frect(c, rr, 0xffffff, 1);
        hot_add(rr, HOT_LEAK_ROW, i, 1);
        if (l->nframes) disclosure(c, list.x + 8, y + 5, l->open);
        sev_icon(c, 1, list.x + 24, y + 5);
        char t[300], lb[32];
        fmt_bytes(lb, sizeof(lb), (double)l->bytes);
        snprintf(t, sizeof(t), "%s · %d block%s · %s", lb, l->instances, l->instances == 1 ? "" : "s", l->desc);
        text_trunc(c, FONT_UI, t, list.x + 44, y + 15.5, list.w - 56, 0x1d1d1d, 1);
        if (!l->open) continue;
        for (int k = 0; k < l->nframes; k++) {
            const PNode *f = &pr->lframes[l->frames + k];
            y = list.y + row++ * 20 - sy;
            PRect fr = rect(list.x, y, list.w, 20);
            frect(c, fr, 0xfafbfc, 1);
            if (f->file[0]) hot_add(fr, HOT_LEAK_FRAME, l->frames + k, 1);
            char fn[220];
            snprintf(fn, sizeof(fn), "#%d %s", k, f->func);
            double fw = text_trunc(c, FONT_MONO, fn, lc.l[0], y + 14, colw_of(&lc, 0) - 12, f->file[0] ? 0x2a3346 : 0x9aa3b2, 1);
            col_fit(&lc, 0, lc.l[0] + TT_NAT);
            char loc[200];
            if (f->file[0]) snprintf(loc, sizeof(loc), "%s:%d", f->file, f->line);
            else snprintf(loc, sizeof(loc), "%s", f->module);
            double lx = lc.l[0] + PAP_MIN(fw + 12, colw_of(&lc, 0));
            text_trunc(c, FONT_SMALL, loc, lx, y + 14, list.x + list.w - lx - 18, f->file[0] ? 0x2f66d2 : 0x9aa3b2, 1);
        }
    }
    cols_edges(c, &lc, list.y, PAP_MIN(list.y + list.h, list.y + row * 21.0 - sy), 0);
    sbar(c, list, row * 22.0 + 22, &G.pv_sy[2]);
    CGContextRestoreGState(c);
}
static void perf_vmmap(CGContextRef c, PRect r, const Prof *pr) {
    if (pr->busy[PJ_VMMAP]) { text(c, FONT_UI_BOLD, "Reading the memory map…", r.x + 14, r.y + 26, 0x2f66d2, 1); plat_redraw(); return; }
    if (!pr->nreg) {
        text_wrap(c, FONT_UI, pr->err[PJ_VMMAP][0] ? pr->err[PJ_VMMAP] : "Memory Map — how your running program's memory is split: heap (malloc/new), stacks, code, global variables and shared libraries, with how much of each is really in RAM (resident) and written to (dirty). Take a Snapshot while it runs; a second snapshot shows what grew.",
                  r.x + 12, r.y + 22, r.w - 30, 18, pr->err[PJ_VMMAP][0] ? 0xb3261e : 0x8f8f8f);
        return;
    }
    static const char *const cn[6] = { "Heap", "Stack", "Code", "Globals", "Libraries", "Other" };
    static const uint32_t cc[6] = { 0x2f66d2, 0x3d9a4c, 0x8e44ad, 0xe08a00, 0x9aa3b2, 0xc8ced8 };
    double cat[6] = { 0 }, tot = 0;
    for (int i = 0; i < pr->nreg; i++) { cat[pr->reg[i].cat] += pr->reg[i].resident; tot += pr->reg[i].resident; }
    char hb[32], hd[200], dn[64] = "";
    fmt_bytes(hb, sizeof(hb), pr->heap_bytes);
    if (pr->prev_nodes || pr->prev_bytes) {
        char db[32];
        fmt_bytes(db, sizeof(db), fabs(pr->heap_bytes - pr->prev_bytes));
        snprintf(dn, sizeof(dn), "  (%s%d blocks, %s%s since last snapshot)", pr->heap_nodes >= pr->prev_nodes ? "+" : "−", abs(pr->heap_nodes - pr->prev_nodes), pr->heap_bytes >= pr->prev_bytes ? "+" : "−", db);
    }
    snprintf(hd, sizeof(hd), "HEAP — %d blocks, %s allocated%s", pr->heap_nodes, hb, dn);
    section_header(c, r, hd);
    PRect bar = rect(r.x + 12, r.y + 30, r.w - 24, 14);
    double bx = bar.x;
    for (int k = 0; k < 6 && tot > 0; k++) {
        double w = bar.w * cat[k] / tot;
        frect(c, rect(bx, bar.y, w, bar.h), cc[k], 0.85);
        bx += w;
    }
    double lx = r.x + 12;
    for (int k = 0; k < 6; k++) {
        char t[64], b[32];
        fmt_bytes(b, sizeof(b), cat[k]);
        snprintf(t, sizeof(t), "%s %s", cn[k], b);
        frect(c, rect(lx, r.y + 52, 10, 10), cc[k], 1);
        lx += text(c, FONT_SMALL, t, lx + 14, r.y + 61, 0x2a3346, 1) + 30;
    }
    Cols mc;
    const double mdef[2] = { r.w * 0.55, 0 };
    cols_init(&mc, TB_VM, r.x, r.x + r.w, mdef, 2, 0);
    double tw = colw_of(&mc, 0);
    PRect T = rect(r.x, r.y + 72, tw, r.h - 72), H = rect(r.x + tw + 1, r.y + 72, r.w - tw - 1, r.h - 72);
    Cols rc;
    const double rdef[5] = { T.w * 0.46 - 22, T.w * 0.14, T.w * 0.12, T.w * 0.14, 0 };
    cols_init(&rc, TB_REGION, T.x + 22, T.x + T.w, rdef, 5, 5);
    static const char *const rl[5] = { "REGIONS", "DIRTY — written by the program", "RESIDENT — in RAM", "VIRTUAL", "CHANGE" };
    cols_header(c, &rc, T, rl);
    static int ord[256];
    int n = PAP_MIN(pr->nreg, 256);
    for (int i = 0; i < n; i++) ord[i] = i;
    for (int a = 1; a < n; a++) { int t = ord[a], b = a; while (b > 0 && pr->reg[ord[b - 1]].dirty * 64 + pr->reg[ord[b - 1]].resident < pr->reg[t].dirty * 64 + pr->reg[t].resident) { ord[b] = ord[b - 1]; b--; } ord[b] = t; }
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(T.x, T.y + 20, T.w, T.h - 20));
    double sy = G.pv_sy[3];
    for (int i = 0; i < n; i++) {
        const PRegion *g = &pr->reg[ord[i]];
        double y = T.y + 20 + i * 19 - sy;
        if (y > T.y + T.h) break;
        if (i & 1) frect(c, rect(T.x, y, T.w, 19), 0xf6f8fb, 1);
        frect(c, rect(T.x + 8, y + 5, 8, 8), cc[g->cat], 1);
        text_trunc(c, FONT_SMALL, g->type, rc.l[0], y + 13.5, colw_of(&rc, 0) - 10, 0x1d1d1d, 1);
        col_fit(&rc, 0, rc.l[0] + TT_NAT);
        char a1[32], a2[32], a3[32], dl[48] = "";
        fmt_bytes(a1, sizeof(a1), g->dirty);
        fmt_bytes(a2, sizeof(a2), g->resident);
        fmt_bytes(a3, sizeof(a3), g->virt);
        for (int k = 0; k < pr->nprev; k++)
            if (!strcmp(pr->prev[k].type, g->type) && fabs(pr->prev[k].dirty - g->dirty) >= 1024) {
                char db[32];
                fmt_bytes(db, sizeof(db), fabs(g->dirty - pr->prev[k].dirty));
                snprintf(dl, sizeof(dl), "%s%s", g->dirty > pr->prev[k].dirty ? "+" : "−", db);
            }
        text_trunc(c, FONT_SMALL_BOLD, a1, rc.l[1], y + 13.5, colw_of(&rc, 1) - 6, 0x1d1d1d, 1);
        col_fit(&rc, 1, rc.l[1] + TT_NAT);
        text_trunc(c, FONT_SMALL, a2, rc.l[2], y + 13.5, colw_of(&rc, 2) - 6, 0x6b7280, 1);
        col_fit(&rc, 2, rc.l[2] + TT_NAT);
        text_trunc(c, FONT_SMALL, a3, rc.l[3], y + 13.5, colw_of(&rc, 3) - 6, 0x9aa3b2, 1);
        col_fit(&rc, 3, rc.l[3] + TT_NAT);
        if (dl[0]) text_trunc(c, FONT_SMALL_BOLD, dl, rc.l[4], y + 13.5, colw_of(&rc, 4) - 6, dl[0] == '+' ? 0xd0352b : 0x2a8a1f, 1);
    }
    sbar(c, rect(T.x, T.y + 20, T.w, T.h - 20), n * 19.0 + 19, &G.pv_sy[3]);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(T));
    cols_edges(c, &rc, T.y, PAP_MIN(T.y + T.h, T.y + 20 + n * 19.0 - sy), 1);
    CGContextRestoreGState(c);
    vline(c, H.x - 1, H.y, H.y + H.h, 0xd5dae1, 1);

    Cols kc;
    const double kdef[3] = { 50, 70, 0 };
    cols_init(&kc, TB_HEAPKIND, H.x + 10, H.x + H.w, kdef, 3, 3);
    static const char *const kl[3] = { "BLOCKS", "BYTES", "HEAP BY KIND" };
    cols_header(c, &kc, H, kl);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(H.x, H.y + 20, H.w, H.h - 20));
    G.vmh_sy = PAP_CLAMP(G.vmh_sy, 0.0, PAP_MAX(0.0, pr->nheap * 19.0 + 19 - (H.h - 20)));
    for (int i = (int)(G.vmh_sy / 19); i < pr->nheap; i++) {
        const PHeapRow *h = &pr->heap[i];
        double y = H.y + 20 + i * 19 - G.vmh_sy;
        if (y > H.y + H.h) break;
        if (i & 1) frect(c, rect(H.x, y, H.w, 19), 0xf6f8fb, 1);
        char a1[32], a2[32];
        snprintf(a1, sizeof(a1), "%d", h->count);
        fmt_bytes(a2, sizeof(a2), h->bytes);
        text_trunc(c, FONT_SMALL_BOLD, a1, kc.l[0], y + 13.5, colw_of(&kc, 0) - 6, 0x1d1d1d, 1);
        col_fit(&kc, 0, kc.l[0] + TT_NAT);
        text_trunc(c, FONT_SMALL, a2, kc.l[1], y + 13.5, colw_of(&kc, 1) - 6, 0x1d1d1d, 1);
        col_fit(&kc, 1, kc.l[1] + TT_NAT);
        text_trunc(c, FONT_SMALL, h->name, kc.l[2], y + 13.5, colw_of(&kc, 2) - 10, strstr(h->name, "non-object") ? 0x2f66d2 : 0x6b7280, 1);
        col_fit(&kc, 2, kc.l[2] + TT_NAT);
    }
    sbar(c, rect(H.x, H.y + 20, H.w, H.h - 20), pr->nheap * 19.0 + 19, &G.vmh_sy);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(H));
    cols_edges(c, &kc, H.y, PAP_MIN(H.y + H.h, H.y + 20 + pr->nheap * 19.0 - G.vmh_sy), 1);
    CGContextRestoreGState(c);
    split_edge(TB_VM, r.x + tw, T.y, r.y + r.h);
}
static void draw_perf(CGContextRef c, PRect r) {
    const Perf *pf = perf_get();
    const Prof *pr = prof_get();
    PRect tb = rect(r.x, r.y, r.w, 30);
    vgrad(c, tb, GR2(0xf4f5f7, 0xe2e5ea));
    hline(c, tb.x, tb.x + tb.w, tb.y + tb.h - 1, 0xc9ced6, 1);
    double x = r.x + 8, by = r.y + 4;
    static const char *const vl[4] = { "Live", "Profile", "Leaks", "Memory Map" };
    static const int va[4] = { 0, 1, 2, 3 };
    int view = PAP_CLAMP(G.perf_view, 0, 3);
    seg_buttons(c, &x, by, vl, va, 4, view, HOT_PERF_VIEW);
    double rx = r.x + r.w - 8;
    int running = pf->alive && run_state() != RS_IDLE;
    if (view == 1) {
        double w = ui_text_width(FONT_SMALL_BOLD, "Profile") + 24;
        rx -= w;
        small_button(c, rect(rx, by, w, 22), "Profile", HOT_PROF_START, PJ_SAMPLE);
        static const char *const sl[3] = { "2 s", "5 s", "10 s" };
        static const int sa[3] = { 2, 5, 10 };
        double sw = 0;
        for (int i = 0; i < 3; i++) sw += ui_text_width(FONT_SMALL_BOLD, sl[i]) + 16;
        double sx = rx - sw - 8;
        seg_buttons(c, &sx, by, sl, sa, 3, G.prof_secs ? G.prof_secs : 5, HOT_PROF_SECS);
        rx -= sw + 8;
    } else if (view == 2) {
        double w1 = ui_text_width(FONT_SMALL_BOLD, "Run with Leak Check") + 24, w2 = ui_text_width(FONT_SMALL_BOLD, "Check Now") + 24;
        rx -= w1;
        small_button(c, rect(rx, by, w1, 22), "Run with Leak Check", HOT_LEAK_RUN, 0);
        rx -= w2 + 6;
        small_button(c, rect(rx, by, w2, 22), "Check Now", HOT_PROF_START, PJ_LEAKS);
    } else if (view == 3) {
        double w = ui_text_width(FONT_SMALL_BOLD, "Snapshot") + 24;
        rx -= w;
        small_button(c, rect(rx, by, w, 22), "Snapshot", HOT_PROF_START, PJ_VMMAP);
    }
    char info[200];
    if (pf->pid) snprintf(info, sizeof(info), "“%s” · process %d · %s · %.1f s", pf->name, pf->pid, running ? "running" : "finished", (pf->t_last - pf->t0) / 1000.0);
    else snprintf(info, sizeof(info), "no program running");
    double iw = PAP_MIN(ui_text_width(FONT_SMALL, info), rx - x - 16);
    if (iw > 40) text_trunc(c, FONT_SMALL, info, rx - 10 - iw, by + 15, iw, 0x6b7280, 1);
    PRect body = rect(r.x, r.y + 30, r.w, r.h - 30);
    if (view == 0) perf_live(c, body, pf);
    else if (view == 1) perf_profile(c, body, pr, pf);
    else if (view == 2) perf_leaks(c, body, pr);
    else perf_vmmap(c, body, pr);
}
static uint32_t lane_col(int i) {
    static const uint32_t LANEC[] = { 0x2f66d2, 0x2a8a1f, 0xd9534f, 0x8e44ad, 0xe08a00, 0x17a2b8, 0xc2185b, 0x6d8a00 };
    return LANEC[(unsigned)i % PAP_COUNTOF(LANEC)];
}
void git_glyph(CGContextRef c, double x, double y, uint32_t col) {
    strokec(c, col, 1);
    CGContextSetLineWidth(c, 1.4);
    CGContextMoveToPoint(c, x - 3, y - 4.5);
    CGContextAddLineToPoint(c, x - 3, y + 4.5);
    CGContextMoveToPoint(c, x + 3, y - 2.5);
    CGContextAddCurveToPoint(c, x + 3, y + 1, x - 3, y, x - 3, y + 2.5);
    CGContextStrokePath(c);
    fillc(c, col, 1);
    CGContextFillEllipseInRect(c, CGRectMake(x - 5, y - 6.5, 4, 4));
    CGContextFillEllipseInRect(c, CGRectMake(x - 5, y + 2.5, 4, 4));
    CGContextFillEllipseInRect(c, CGRectMake(x + 1, y - 4.5, 4, 4));
}
static void git_ago(long long t, char *out, size_t cap) {
    long long d = (long long)time(NULL) - t;
    if (d < 60) snprintf(out, cap, "now");
    else if (d < 3600) snprintf(out, cap, "%lld min ago", d / 60);
    else if (d < 86400) snprintf(out, cap, "%lld h ago", d / 3600);
    else if (d < 86400 * 31) snprintf(out, cap, "%lld d ago", d / 86400);
    else if (d < 86400 * 365) snprintf(out, cap, "%lld mo ago", d / (86400 * 30));
    else snprintf(out, cap, "%lld y ago", d / (86400 * 365));
}
static double git_pill(CGContextRef c, const char *s, double x, double y, double maxw, uint32_t bg, uint32_t fg, uint32_t bd, int bold) {
    int f = bold ? FONT_SMALL_BOLD : FONT_SMALL;
    double w = PAP_MIN(ui_text_width(f, s) + 12, maxw);
    if (w < 24) return 0;
    PRect p = rect(x, y, w, 15);
    CGPathRef pp = rrect(p, 7.5);
    CGContextAddPath(c, pp);
    fillc(c, bg, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, pp);
    strokec(c, bd, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
    text_trunc(c, f, s, x + 6, y + 11, w - 12, fg, 1);
    return w;
}
static void git_curve(CGContextRef c, double x0, double y0, double x1, double y1) {
    CGContextMoveToPoint(c, x0, y0);
    if (fabs(x0 - x1) < 0.5) CGContextAddLineToPoint(c, x1, y1);
    else {
        double my = (y0 + y1) / 2;
        CGContextAddCurveToPoint(c, x0, my, x1, my, x1, y1);
    }
    CGContextStrokePath(c);
}
static int log_match(const GitCommit *k, const char *q) {
    return !strncasecmp(k->hash, q, strlen(q)) || strcasestr(k->subject, q) || strcasestr(k->author, q) || strcasestr(k->refs, q);
}
static void git_log_bar(CGContextRef c, PRect b, const GitInfo *g) {
    vgrad(c, b, GR2(0xfafbfc, 0xeef0f3));
    hline(c, b.x, b.x + b.w, b.y + b.h - 0.5, 0xd5d9df, 1);
    char bl[300], pl[120];
    snprintf(bl, sizeof(bl), "Branch: %.60s ▾", g->fbranch[0] ? g->fbranch : "All");
    double bw = ui_text_width(FONT_SMALL_BOLD, bl) + 22, x = b.x + b.w - 8 - bw;
    small_button(c, rect(x, b.y + 3, bw, 20), bl, HOT_GIT_BTN, 12);
    if (g->fpath[0]) {
        const char *bn = strrchr(g->fpath, '/');
        snprintf(pl, sizeof(pl), "Path: %.60s  ✕", bn ? bn + 1 : g->fpath);
        double pw = ui_text_width(FONT_SMALL_BOLD, pl) + 22;
        x -= pw + 6;
        small_button(c, rect(x, b.y + 3, pw, 20), pl, HOT_GIT_BTN, 13);
    }
    PRect f = rect(b.x + 8, b.y + 3, PAP_MAX(40.0, x - b.x - 16), 20);
    CGPathRef fp = rrect(f, 10);
    CGContextAddPath(c, fp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, fp);
    strokec(c, G.ov == OV_GITASK && G.git_ask == GQ_FILTER ? 0x4a8af4 : 0xb9c0ca, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(fp);
    draw_icon(c, IC_SEARCH, f.x + 12, f.y + 10, 11, 0x7d8794, 1);
    text_trunc(c, FONT_SMALL, G.git_q[0] ? G.git_q : "Text, author or hash", f.x + 24, f.y + 14, f.w - 32, G.git_q[0] ? 0x1d1d1d : 0x9a9a9a, 1);
    hot_add(f, HOT_GIT_BTN, 11, 1);
}
static void draw_git_branches(CGContextRef c, PRect r, const void *ctx) {
    const GitInfo *g = git_info();
    const double RH = 21;
    int nloc = 0;
    for (int i = 0; i < g->nbr; i++) nloc += !g->br[i].remote;
    int nrow = g->nbr + 2 + (g->nbr > nloc);
    frect(c, r, 0xf7f8fa, 1);
    PRect list = r;
    G.r_git_br = list;
    G.gitb_sy = PAP_CLAMP(G.gitb_sy, 0, PAP_MAX(0.0, nrow * RH - list.h + RH));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int k = (int)(G.gitb_sy / RH); k < nrow; k++) {
        double y = list.y + k * RH - G.gitb_sy;
        if (y > list.y + list.h) break;
        int bi = k == 0 ? -1 : k == 1 || k == nloc + 2 ? -2 : k <= nloc + 1 ? k - 2 : k - 3;
        const char *nm = bi >= 0 ? g->br[bi].name : bi == -1 ? "HEAD (Current Branch)" : k == 1 ? "Local" : "Remote";
        if (bi == -2) { text(c, FONT_SMALL_BOLD, nm, list.x + 10, y + 15, 0x7d8794, 1); continue; }
        int sel = !strcmp(g->fbranch, bi < 0 ? "HEAD" : nm), cur = bi >= 0 && g->br[bi].current;
        PRect row = rect(list.x, y, list.w, RH);
        if (sel) frect(c, row, 0xdce8fb, 1);
        double x = list.x + (bi < 0 ? 10 : 22);
        if (bi < 0 || cur) { git_glyph(c, x + 4, y + RH / 2, cur ? 0x1f6b14 : 0x3b4a63); x += 14; }
        text_trunc(c, cur || bi < 0 ? FONT_SMALL_BOLD : FONT_SMALL, nm, x, y + 15, list.x + list.w - x - 8, bi >= 0 && g->br[bi].remote ? 0x1c4fa8 : 0x1d1d1d, 1);
        hot_add(row, HOT_GIT_BRANCH, bi, 1);
    }
    sbar(c, list, nrow * RH + RH, &G.gitb_sy);
    CGContextRestoreGState(c);
}
static void draw_git_log(CGContextRef c, PRect r, const void *ctx) {
    const GitInfo *g = git_info();
    git_log_bar(c, rect(r.x, r.y, r.w, 26), g);
    r = rect(r.x, r.y + 26, r.w, r.h - 26);
    int vis[512], nv = 0, flt = G.git_q[0] != 0;
    for (int i = 0; i < g->nlog && nv < 512; i++) if (!flt || log_match(&g->log[i], G.git_q)) vis[nv++] = i;
    char hdr[400];
    if (flt || g->fpath[0]) snprintf(hdr, sizeof(hdr), "HISTORY — %d commit%s%s%.200s", nv, nv == 1 ? "" : "s", g->fpath[0] ? " that change " : " match", g->fpath[0] ? g->fpath : "");
    else snprintf(hdr, sizeof(hdr), g->nlog ? "HISTORY — %d commits, %s" : "HISTORY", g->nlog, g->fbranch[0] ? g->fbranch : "all branches");
    PRect list = rect(r.x, r.y + 20, r.w, r.h - 20);
    G.r_git_log = list;
    if (!nv) { section_header(c, r, hdr); text(c, FONT_UI, g->nlog ? "No commit matches the filter" : "No commits yet — stage files and Commit", list.x + 14, list.y + 24, 0x8f8f8f, 1); return; }
    const double RH = 22, LW = 12;
    G.git_sy = PAP_CLAMP(G.git_sy, 0, PAP_MAX(0.0, nv * RH - list.h + RH));
    double gw = PAP_MIN(g->lanes, 16) * LW + 8;
    double aw = list.w > 460 ? 120 : 60, gx0 = list.x;
    Cols gc;
    const double gdef[3] = { PAP_MAX(80.0, list.x + list.w - 10 - gx0 - aw - 78), aw, 78 };
    cols_init(&gc, TB_GITLOG, gx0, list.x + list.w - 10, gdef, 3, 3);
    double gx = gc.l[0] + 8;
    const char *gl[3] = { hdr, "AUTHOR", "DATE" };
    cols_header(c, &gc, r, gl);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int v = (int)(G.git_sy / RH); v < nv; v++) {
        double y = list.y + v * RH - G.git_sy;
        if (y > list.y + list.h) break;
        int i = vis[v];
        const GitCommit *k = &g->log[i];
        PRect row = rect(list.x, y, list.w, RH);
        frect(c, row, i == G.git_sel ? 0xdce8fb : (v & 1) ? 0xf7f9fc : 0xffffff, 1);
        CGContextSaveGState(c);
        CGContextClipToRect(c, CGRectMake(gx - 4, y, PAP_MIN(gw, colw_of(&gc, 0) - 4), RH));
        CGContextSetLineWidth(c, 1.6);
        CGContextSetLineCap(c, kCGLineCapRound);
        double cy = y + RH / 2, dx = gx + 6 + k->col * LW;
        for (int s = 0; s < k->nseg && !flt; s++) {
            const GitSeg *q = &k->seg[s];
            double xa = gx + 6 + q->a * LW, xb = gx + 6 + q->b * LW;
            strokec(c, lane_col(q->k == 2 ? q->b : q->a), 1);
            if (q->k == 0) git_curve(c, xa, y, xb, y + RH);
            else if (q->k == 1) git_curve(c, xa, y, dx, cy);
            else git_curve(c, dx, cy, xb, y + RH);
        }
        double rad = k->head ? 4.5 : 3.6;
        fillc(c, k->head ? 0xffffff : lane_col(k->col), 1);
        CGContextFillEllipseInRect(c, CGRectMake(dx - rad, cy - rad, rad * 2, rad * 2));
        strokec(c, k->head ? lane_col(k->col) : 0xffffff, 1);
        CGContextSetLineWidth(c, k->head ? 2 : 1.2);
        CGContextStrokeEllipseInRect(c, CGRectMake(dx - rad, cy - rad, rad * 2, rad * 2));
        CGContextRestoreGState(c);
        double x = gx + gw + 4, right = gc.r[0] - 8;
        char refs[512];
        snprintf(refs, sizeof(refs), "%s", k->refs);
        for (char *p = refs; *p && x < right - 60;) {
            size_t l = strcspn(p, ",");
            char one[256];
            snprintf(one, sizeof(one), "%.*s", (int)PAP_MIN(l, 255u), p);
            p += l;
            while (*p == ',' || *p == ' ') p++;
            if (strstr(one, "/HEAD")) continue;
            double w = 0, mw = PAP_MIN(160.0, right - 60 - x);
            if (!strncmp(one, "HEAD -> ", 8)) w = git_pill(c, one + 8, x, y + 3.5, mw, 0xc9ecc0, 0x175c0e, 0x6fbf60, 1);
            else if (!strcmp(one, "HEAD")) w = git_pill(c, "HEAD", x, y + 3.5, mw, 0xffe2b8, 0x8a4b00, 0xe8a64a, 1);
            else if (!strncmp(one, "tag: ", 5)) w = git_pill(c, one + 5, x, y + 3.5, mw, 0xfbefd0, 0x8a5a00, 0xe2c16e, 0);
            else {
                int remote = 0;
                for (int b = 0; b < g->nbr; b++) if (g->br[b].remote && !strcmp(g->br[b].name, one)) remote = 1;
                w = remote ? git_pill(c, one, x, y + 3.5, mw, 0xdbe7fb, 0x1c4fa8, 0x9db8e8, 0) : git_pill(c, one, x, y + 3.5, mw, 0xe3f3df, 0x1f6b14, 0x8cc785, 0);
            }
            if (w > 0) x += w + 4;
        }
        text_trunc(c, k->head ? FONT_UI_BOLD : FONT_UI, k->subject, x + 2, y + 15.5, PAP_MAX(20.0, right - x), 0x1d1d1d, 1);
        col_fit(&gc, 0, x + 2 + TT_NAT);
        text_trunc(c, FONT_SMALL, k->author, gc.l[1], y + 15, colw_of(&gc, 1) - 8, 0x6b6b6b, 1);
        col_fit(&gc, 1, gc.l[1] + TT_NAT);
        char ago[32];
        git_ago(k->t, ago, sizeof(ago));
        double agw = ui_text_width(FONT_SMALL, ago);
        text_trunc(c, FONT_SMALL, ago, PAP_MAX(gc.l[2], gc.r[2] - agw - 6), y + 15, colw_of(&gc, 2) - 6, 0x8a8a8a, 1);
        col_fit(&gc, 2, gc.l[2] + agw + 6);
        hot_add(row, HOT_GIT_COMMIT, i, 1);
    }
    sbar(c, list, nv * RH + RH, &G.git_sy);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(r));
    cols_edges(c, &gc, r.y, PAP_MIN(list.y + list.h, list.y + nv * RH - G.git_sy), 0);
    CGContextRestoreGState(c);
}
static void git_check(CGContextRef c, double x, double y, int on) {
    PRect b = rect(x, y, 13, 13);
    CGPathRef p = rrect(b, 3);
    if (on) vgrad_path(c, p, b, GR2(0x6c9ff0, 0x2f66d2));
    else vgrad_path(c, p, b, GR2(0xffffff, 0xe6e6e6));
    CGContextAddPath(c, p);
    strokec(c, on ? 0x2552a8 : 0x8f8f8f, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    if (!on) return;
    strokec(c, 0xffffff, 1);
    CGContextSetLineWidth(c, 1.8);
    CGContextMoveToPoint(c, x + 3, y + 6.5);
    CGContextAddLineToPoint(c, x + 5.5, y + 9.5);
    CGContextAddLineToPoint(c, x + 10, y + 3.5);
    CGContextStrokePath(c);
}
static void draw_commit_files(CGContextRef c, PRect r) {
    const CommitView *v = commit_view();
    const double RH = 20;
    char h[400];
    snprintf(h, sizeof(h), v->hash[0] ? "%.7s · %s" : "%.0s%s", v->hash, v->subject);
    section_header(c, rect(r.x, r.y, r.w, RH), "");
    double bw = ui_text_width(FONT_SMALL_BOLD, "‹ Changes") + 12;
    text(c, FONT_SMALL_BOLD, "‹ Changes", r.x + 8, r.y + 14, is_pressed(HOT_GIT_CFILE, -1) ? 0x1c3f80 : 0x2f66d2, 1);
    hot_add(rect(r.x, r.y, bw + 4, RH), HOT_GIT_CFILE, -1, 1);
    text_trunc(c, FONT_SMALL_BOLD, h, r.x + bw + 8, r.y + 14, r.w - bw - 16, 0x5a6478, 1);
    PRect list = rect(r.x, r.y + RH, r.w, r.h - RH);
    G.r_git_files = list;
    G.gitf_sy = PAP_CLAMP(G.gitf_sy, 0, PAP_MAX(0.0, v->n * RH - list.h + RH));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    if (!v->n) text(c, FONT_UI, v->hash[0] ? "This commit changes no files" : "No files differ", list.x + 14, list.y + 22, 0x8f8f8f, 1);
    for (int i = (int)(G.gitf_sy / RH); i < v->n; i++) {
        double y = list.y + i * RH - G.gitf_sy;
        if (y > list.y + list.h) break;
        char code = v->f[i].x, cs[2] = { code, 0 };
        frect(c, rect(list.x, y, list.w, RH), i == v->sel ? 0xdce8fb : 0xffffff, 1);
        text(c, FONT_SMALL_BOLD, cs, list.x + 10, y + 14.5, code == 'A' ? 0x2a8a1f : code == 'D' ? 0xd0352b : 0xc07a00, 1);
        text_trunc(c, FONT_UI, v->f[i].path, list.x + 28, y + 14.5, list.w - 38, 0x1d1d1d, 1);
        hot_add(rect(list.x, y, list.w, RH), HOT_GIT_CFILE, i, 1);
    }
    sbar(c, list, v->n * RH + RH, &G.gitf_sy);
    CGContextRestoreGState(c);
}
static void draw_git_files(CGContextRef c, PRect r, const void *ctx) {
    if (commit_view()->on) { draw_commit_files(c, r); return; }
    const GitInfo *g = git_info();
    const int *fi;
    const char *st;
    int nst, n = app_git_rows(&fi, &st, &nst), nun = n - nst;
    double bh = PAP_MIN(r.h, PAP_MAX(80.0, PAP_MIN(PAP_CLAMP(floor(r.h * 0.45), 80.0, 170.0), r.h - 100))), ftop = bh >= 80 ? 24 : 4;
    PRect cb = rect(r.x, r.y + r.h - bh, r.w, bh);
    vgrad(c, cb, GR2(0xf4f5f7, 0xe6e9ee));
    hline(c, cb.x, cb.x + cb.w, cb.y, 0xc9ced6, 1);
    double cx = cb.x + 10;
    const char *ck[2] = { "Amend", "No message" };
    for (int k = 0; k < 2 && ftop > 4; k++) {
        double tw = ui_text_width(FONT_SMALL, ck[k]);
        git_check(c, cx, cb.y + 6, k ? G.git_nomsg : G.git_amend);
        text(c, FONT_SMALL, ck[k], cx + 18, cb.y + 16.5, 0x2a2a2a, 1);
        hot_add(rect(cx - 2, cb.y + 3, tw + 22, 18), HOT_GIT_BTN, 16 + k, 1);
        cx += tw + 34;
    }
    PRect field = rect(cb.x + 8, cb.y + ftop, cb.w - 16, PAP_MAX(0.0, bh - ftop - 34));
    int foc = G.ov == OV_GITCOMMIT;
    CGContextSaveGState(c);
    if (field.h < 18) CGContextClipToRect(c, CGRectMake(0, 0, 0, 0));
    CGPathRef fp = rrect(field, 5);
    CGContextAddPath(c, fp);
    fillc(c, G.git_nomsg ? 0xf2f2f2 : 0xffffff, 1);
    CGContextFillPath(c);
    CGContextAddPath(c, fp);
    strokec(c, foc ? 0x4a8af4 : 0x9da6b1, 1);
    CGContextSetLineWidth(c, foc ? 2 : 1);
    CGContextStrokePath(c);
    CGPathRelease(fp);
    const char *ms = G.git_nomsg ? "" : G.git_msg;
    if (!ms[0] && !foc) text_trunc(c, FONT_UI, G.git_nomsg ? "No message — the commit gets an empty message" : G.git_amend ? "Amend — the new message of the last commit" : "Commit Message",
                                   field.x + 8, field.y + 16, field.w - 16, 0x9a9a9a, 1);
    else {
        const double LH = 16;
        int nl = 1;
        for (const char *q = ms; *q; q++) nl += *q == '\n';
        double top = field.y + 4 - PAP_MAX(0.0, nl * LH - (field.h - 8));
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(rect(field.x + 2, field.y + 2, field.w - 4, field.h - 4)));
        for (int ln = 0;; ln++) {
            size_t l = strcspn(ms, "\n");
            char one[512];
            snprintf(one, sizeof(one), "%.*s", (int)PAP_MIN(l, 511u), ms);
            double y = top + ln * LH, w = text_trunc(c, FONT_UI, one, field.x + 8, y + 12, field.w - 16, 0x1d1d1d, 1);
            if (!ms[l]) { if (foc) frect(c, rect(field.x + 8 + w + 1, y + 1, 1.5, 14), 0x2f66d2, 1); break; }
            ms += l + 1;
        }
        CGContextRestoreGState(c);
    }
    CGContextRestoreGState(c);
    if (!G.git_nomsg && field.h >= 18) hot_add(field, HOT_GIT_BTN, 5, 1);
    const char *cl = G.git_amend ? "Amend Commit" : "Commit", *pl = G.git_amend ? "Amend Commit and Push" : "Commit and Push";
    double bw = ui_text_width(FONT_SMALL_BOLD, cl) + 24, pw = ui_text_width(FONT_SMALL_BOLD, pl) + 24, by = cb.y + bh - 29;
    small_button(c, rect(cb.x + 8, by, bw, 22), cl, HOT_GIT_BTN, 14);
    if (cb.w > bw + pw + 30) small_button(c, rect(cb.x + 16 + bw, by, pw, 22), pl, HOT_GIT_BTN, 15);
    if (cb.w > bw + pw + 150) text_trunc(c, FONT_SMALL, "⌘⏎ commit · ⇧⌘⏎ and push", cb.x + 26 + bw + pw, by + 15, cb.w - bw - pw - 36, 0x8a8a8a, 1);
    PRect list = rect(r.x, r.y, r.w, r.h - bh);
    G.r_git_files = list;
    if (!n) {
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(list));
        section_header(c, list, "CHANGES");
        text(c, FONT_UI, "No changes — the working tree is clean", list.x + 14, list.y + 42, 0x8f8f8f, 1);
        CGContextRestoreGState(c);
        return;
    }
    const double RH = 20;
    int total = n + 2;
    G.gitf_sy = PAP_CLAMP(G.gitf_sy, 0, PAP_MAX(0.0, total * RH - list.h + RH));
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(list));
    for (int v = (int)(G.gitf_sy / RH); v < total; v++) {
        double y = list.y + v * RH - G.gitf_sy;
        if (y > list.y + list.h) break;
        if (v == 0 || v == nst + 1) {
            int stg = v == 0;
            char h[64];
            snprintf(h, sizeof(h), stg ? "STAGED · %d" : "CHANGES · %d", stg ? nst : nun);
            section_header(c, rect(list.x, y, list.w, RH), h);
            const char *lab = stg ? "Unstage All" : "Stage All";
            double lw = ui_text_width(FONT_SMALL_BOLD, lab);
            if ((stg ? nst : nun) > 0) {
                PRect lb = rect(list.x + list.w - lw - 16, y + 1, lw + 10, RH - 3);
                text(c, FONT_SMALL_BOLD, lab, lb.x + 5, y + 14, is_pressed(HOT_GIT_BTN, stg ? 9 : 8) ? 0x1c3f80 : 0x2f66d2, 1);
                hot_add(lb, HOT_GIT_BTN, stg ? 9 : 8, 1);
            }
            continue;
        }
        int row = v <= nst ? v - 1 : v - 2;
        const GitFile *f = &g->files[fi[row]];
        PRect rr = rect(list.x, y, list.w, RH);
        frect(c, rr, row == G.gitf_sel ? 0xdce8fb : 0xffffff, 1);
        int conf = !st[row] && (f->x == 'U' || f->y == 'U' || (f->x == 'A' && f->y == 'A') || (f->x == 'D' && f->y == 'D'));
        char code = conf ? '!' : st[row] ? f->x : f->x == '?' ? '?' : f->y;
        uint32_t cc = conf ? 0xd0352b : code == 'M' ? 0xc07a00 : code == 'A' || code == '?' ? 0x2a8a1f : code == 'D' ? 0xd0352b : code == 'R' ? 0x8e44ad : 0x5a6478;
        git_check(c, list.x + 10, y + 3.5, st[row]);
        hot_add(rect(list.x + 4, y, 24, RH), HOT_GIT_CHECK, row, 1);
        char cs[2] = { code == '?' ? 'U' : code, 0 };
        if (code == '?') cs[0] = '+';
        text(c, FONT_SMALL_BOLD, cs, list.x + 32, y + 14.5, cc, 1);
        const char *bn = strrchr(f->path, '/');
        int isdir = bn && !bn[1];
        char name[PATH_MAX], dir[PATH_MAX];
        if (isdir) { snprintf(name, sizeof(name), "%s", f->path); dir[0] = 0; }
        else {
            snprintf(name, sizeof(name), "%s", bn ? bn + 1 : f->path);
            snprintf(dir, sizeof(dir), "%.*s", bn ? (int)(bn - f->path) : 0, f->path);
        }
        double nw = text_trunc(c, FONT_UI, name, list.x + 46, y + 14.5, list.w - 56, conf ? 0xd0352b : code == 'D' ? 0x8a8a8a : code == '?' ? 0xa8461c : code == 'A' ? 0x2a8a1f : 0x2565c7, 1);
        if (dir[0] && list.w - nw - 66 > 30) text_trunc(c, FONT_SMALL, dir, list.x + 54 + nw, y + 14, list.w - nw - 66, 0x8f8f8f, 1);
        hot_add(rect(list.x + 28, y, list.w - 28, RH), HOT_GIT_FILE, row, 1);
    }
    sbar(c, list, total * RH + RH, &G.gitf_sy);
    CGContextRestoreGState(c);
}
static void draw_git(CGContextRef c, PRect r) {
    G.r_git_files = G.r_git_log = G.r_git_br = rect(0, 0, 0, 0);
    const GitInfo *g = git_info();
    PRect tb = rect(r.x, r.y, r.w, 30);
    vgrad(c, tb, GR2(0xf4f5f7, 0xe2e5ea));
    hline(c, tb.x, tb.x + tb.w, tb.y + 29, 0xc9ced6, 1);
    if (!g->loaded) { text(c, FONT_UI, "Reading the repository…", r.x + 14, r.y + 20, 0x8f8f8f, 1); return; }
    if (!g->have_git) {
        text_wrap(c, FONT_UI, "Git was not found. Rosetta Stoned never installs anything itself — install Apple's Command Line Tools from Terminal with:  xcode-select --install",
                  r.x + 14, r.y + 20, r.w - 30, 18, 0x6b6b6b);
        return;
    }
    if (!g->repo) {
        text(c, FONT_UI, "This folder is not a Git repository.", r.x + 14, r.y + 20, 0x5a5a5a, 1);
        double w = ui_text_width(FONT_SMALL_BOLD, "Create Repository") + 24;
        small_button(c, rect(r.x + 14, r.y + 40, w, 22), "Create Repository", HOT_GIT_BTN, 7);
        return;
    }
    double x = r.x + 8, by = r.y + 4, bh = 22;
    char bl[300], pl[32], ps[32];
    snprintf(bl, sizeof(bl), "%s  ▾", g->branch);
    snprintf(pl, sizeof(pl), g->behind ? "↓ Pull %d" : "↓ Pull", g->behind);
    snprintf(ps, sizeof(ps), g->ahead ? "↑ Push %d" : "↑ Push", g->ahead);
    const char *labs[5] = { bl, pl, ps, "Fetch", "⋯" };
    for (int k = 0; k < 5; k++) {
        int i = G.git_order[k];
        if (i == 0) {
            double bw = PAP_MIN(ui_text_width(FONT_SMALL_BOLD, bl) + 36, 260.0);
            PRect bb = rect(x, by, bw, bh);
            small_button(c, bb, "", HOT_GIT_BTN, 0);
            git_glyph(c, bb.x + 13, bb.y + bh / 2, 0x3b4a63);
            text_emb(c, FONT_SMALL_BOLD, bl, bb.x + 24, bb.y + 15, bw - 30, 0x2a2a2a, 0xffffff, 0.9, 1);
            x += bw + 8;
            continue;
        }
        double w = ui_text_width(FONT_SMALL_BOLD, labs[i]) + (i == 4 ? 18 : 22);
        small_button(c, rect(x, by, w, bh), labs[i], HOT_GIT_BTN, i);
        x += w + 6;
    }
    if (g->merging) {
        double w = ui_text_width(FONT_SMALL_BOLD, "Abort Merge") + 22;
        small_button(c, rect(x, by, w, bh), "Abort Merge", HOT_GIT_BTN, 10);
        x += w + 6;
    }
    double rx = r.x + r.w - 10;
    char info[1200] = "";
    uint32_t ic = 0x5a5a5a;
    if (g->busy) {
        double w = ui_text_width(FONT_SMALL_BOLD, "Cancel") + 22;
        rx -= w;
        small_button(c, rect(rx, by, w, bh), "Cancel", HOT_GIT_BTN, 6);
        rx -= 8;
        snprintf(info, sizeof(info), "%s", g->op);
        ic = 0x2f66d2;
    } else if (g->result[0]) {
        snprintf(info, sizeof(info), "%s", g->result);
        ic = g->err ? 0xd0352b : 0x2a8a1f;
    } else if (g->upstream[0]) snprintf(info, sizeof(info), "tracking %s", g->upstream);
    else if (!g->detached) snprintf(info, sizeof(info), "no upstream — Push publishes it");
    if (info[0] && rx - x > 60) {
        double iw = PAP_MIN(ui_text_width(FONT_SMALL, info), rx - x - 10);
        text_trunc(c, FONT_SMALL, info, rx - iw, by + 15, iw, ic, 1);
    }
    static const Sect S[3] = { { "COMMIT", draw_git_files }, { "BRANCHES", draw_git_branches }, { "LOG", draw_git_log } };
    dock_draw(c, rect(r.x, r.y + 30, r.w, r.h - 30), DOCK_GIT, S, NULL);
}
void draw_panel(CGContextRef c) {
    PRect r = G.r_panel;
    if (r.h <= 0) return;
    PRect h = G.r_panel_hdr;
    vgrad(c, h, GR2(0xdedede, 0xbdbdbd));
    hline(c, h.x, h.x + h.w, h.y, 0x7b7b7b, 1);
    hline(c, h.x, h.x + h.w, h.y + 1, 0xf6f6f6, 0.9);
    hline(c, h.x, h.x + h.w, h.y + h.h - 1, 0x8f8f8f, 1);
    int pe, pwn, pn;
    app_prob_counts(&pe, &pwn, &pn);
    int np = pe + pwn + pn;
    char plabel[32];
    snprintf(plabel, sizeof(plabel), np ? "Problems %d" : "Problems", np);
    const char *names[] = { "Output", "Debugger", "Debugger Console", "Terminal", "Watches", "Memory", plabel, "CPU & Memory", "Git" };
    const char *labels[PT_COUNT];
    int ids[PT_COUNT], nv = 0;
    for (int i = 0; i < PT_COUNT; i++) {
        int t = G.tab_order[i];
        if ((G.tab_hide >> t & 1) && t != G.panel_tab) continue;
        labels[nv] = names[t];
        ids[nv++] = t;
    }
    double tabs_w = segmented_tabs(c, h.x + 10, h.y + 4, 22, labels, ids, nv, G.panel_tab, HOT_PANEL_TAB, h.w - 170);
    int tt = G.panel_tab == PT_CONSOLE || G.panel_tab == PT_LLDB || G.panel_tab == PT_TERM, st = run_state();
    double pw[2] = { tt ? btn_width(0, "Clear") : 0, 26 }, tot = 0;
    for (int k = 0, v = 0; k < 2; k++) if (pw[G.phdr_order[k]] > 0) { tot += (v++ ? 6 : 0) + pw[G.phdr_order[k]]; }
    double bx = h.x + h.w - 8 - tot, px = bx;
    for (int k = 0; k < 2; k++) {
        int it = G.phdr_order[k];
        if (pw[it] <= 0) continue;
        PRect br = rect(px, h.y + 4, pw[it], 22);
        if (it == 0) small_button(c, br, "Clear", HOT_CLEAR, 0);
        else {
            small_button(c, br, "", HOT_PANEL_CLOSE, 0);
            double ax = br.x + br.w / 2, ay = br.y + br.h / 2;
            fillc(c, 0x4a4a4a, 1);
            if (G.panel_right) { CGContextMoveToPoint(c, ax - 2.5, ay - 4.5); CGContextAddLineToPoint(c, ax - 2.5, ay + 4.5); CGContextAddLineToPoint(c, ax + 3, ay); }
            else { CGContextMoveToPoint(c, ax - 4.5, ay - 2.5); CGContextAddLineToPoint(c, ax + 4.5, ay - 2.5); CGContextAddLineToPoint(c, ax, ay + 3); }
            CGContextClosePath(c);
            CGContextFillPath(c);
        }
        px += pw[it] + 6;
    }
    bx -= 4;
    char info[512] = "";
    int foc = G.focus == FOCUS_CONSOLE;
    if (G.panel_tab == PT_CONSOLE) {
        if (st != RS_IDLE) snprintf(info, sizeof(info), "%s — %s%s", run_title(), st == RS_PAUSED ? "paused" : "running", foc ? " · typing goes to the program" : "");
        else if (foc) snprintf(info, sizeof(info), "typing goes to the program · Escape returns to the editor");
    } else if (G.panel_tab == PT_LLDB) {
        snprintf(info, sizeof(info), "%s", dap_active() ? "type a debugger command or an expression" : "start debugging (Command+Y) to use it");
    } else if (G.panel_tab == PT_TERM) {
        Term *t = shell_term();
        term_lock(t);
        snprintf(info, sizeof(info), "%s%s", term_title(t)[0] ? term_title(t) : "your shell", foc ? " · Control+` returns to the editor" : "");
        term_unlock(t);
    }
    double ix = h.x + 10 + tabs_w + 14;
    if (info[0] && bx - ix - 10 > 60) text_emb(c, FONT_SMALL, info, ix, h.y + 19, bx - ix - 10, 0x4a4a4a, 0xffffff, 0.8, 1);
    switch (G.panel_tab) {
    case PT_DEBUG: draw_debug_view(c, G.r_con); break;
    case PT_WATCH: draw_watches(c, G.r_con); break;
    case PT_MEMORY: draw_memory(c, G.r_con); break;
    case PT_PROBLEMS: draw_problems(c, G.r_con); break;
    case PT_PERF: draw_perf(c, G.r_con); break;
    case PT_GIT: draw_git(c, G.r_con); break;
    default: draw_term(c, G.r_con, G.panel_tab); break;
    }
}
