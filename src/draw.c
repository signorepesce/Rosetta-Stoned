#include "ui.h"
static int tool_act(int t) { return t >= TI_RUN && t <= TI_STOP; }
static double tool_gap(int a, int b) { return tool_act(a) && tool_act(b) ? 4 : 10; }
static double tool_measure(double *iw, char *cb, size_t cap, int *pic, const char **lbl) {
    int st = run_state(), dbg = run_dbg(), steps = dbg != DBG_NONE && st == RS_PAUSED;
    double gap = 4;
    char cl[140];
    app_cfg_label(cl, sizeof(cl));
    snprintf(cb, cap, "%.32s  ▾", cl);
    *pic = st == RS_PAUSED ? IC_PLAY : IC_PAUSE;
    iw[TI_STEPS] = steps ? btn_width(IC_STEP_OVER, NULL) + btn_width(IC_STEP_INTO, NULL) + btn_width(IC_STEP_OUT, NULL) + 2 * gap : 0;
    iw[TI_CFG] = btn_width(0, cb);
    iw[TI_RUN] = btn_width(IC_PLAY, NULL);
    iw[TI_DEBUG] = btn_width(IC_BUG, NULL);
    iw[TI_PAUSE] = btn_width(*pic, NULL);
    iw[TI_STOP] = btn_width(IC_STOP, NULL);
    iw[TI_SIDE] = btn_width(IC_SIDEBAR, NULL);
    iw[TI_MAP] = btn_width(IC_MAP, NULL);
    iw[TI_MAPTOOLS] = app_doc() && app_doc()->tool == 6 ? btn_width(0, "Export .md") : 0;
    double w = 0;
    int prev = -1;
    for (int k = 0; k < TI_COUNT; k++) {
        int it = G.tool_order[k];
        if (iw[it] <= 0) continue;
        if (prev >= 0) w += tool_gap(prev, it);
        w += iw[it];
        prev = it;
    }
    *lbl = st == RS_IDLE ? NULL : st == RS_PAUSED ? (dbg ? "Paused in the debugger" : "Paused") : (dbg ? "Debugging" : "Running");
    return w;
}
double app_toolbar_w(void) {
    double iw[TI_COUNT];
    char cb[160];
    int pic;
    const char *lbl;
    double w = tool_measure(iw, cb, sizeof(cb), &pic, &lbl);
    return lbl ? w + 20 + ui_text_width(FONT_SMALL_BOLD, lbl) + 26 : w + 10;
}
static void draw_toolbar(CGContextRef c) {
    PRect r = G.r_tool;
    double ta = G.r_tabs.w > 0 ? G.r_tabs.x : r.w, tz = G.r_tabs.w > 0 ? G.r_tabs.x + G.r_tabs.w : r.w;
    if (ta > 0) vgrad(c, rect(0, r.y, ta, r.h), 3, (const uint32_t[]){ 0xebebeb, 0xd3d3d3, 0xb3b3b3 }, (const CGFloat[]){ 0, 0.55, 1 });
    if (tz < r.w) vgrad(c, rect(tz, r.y, r.w - tz, r.h), 3, (const uint32_t[]){ 0xebebeb, 0xd3d3d3, 0xb3b3b3 }, (const CGFloat[]){ 0, 0.55, 1 });
    hline(c, 0, r.w, r.y, 0xf7f7f7, 1);
    hline(c, 0, r.w, r.y + r.h - 1, 0x585858, 1);
    int st = run_state();
    double bh = 22, by = r.y + (r.h - bh) / 2, gap = 4, iw[TI_COUNT];
    char cb[160];
    int pic, prev;
    const char *lbl;
    double w = tool_measure(iw, cb, sizeof(cb), &pic, &lbl);
    double x = r.w - 10 - w;
    G.tool_w = w + 10;
    if (lbl) {
        double pw = ui_text_width(FONT_SMALL_BOLD, lbl) + 26;
        PRect pr = rect(x - 10 - pw, by + 2, pw, bh - 4);
        G.tool_w = w + 20 + pw;
        CGPathRef p = rrect(pr, (bh - 4) / 2);
        uint32_t top = st == RS_PAUSED ? 0xfff3d6 : 0xe9f8df, bot = st == RS_PAUSED ? 0xf3dc9d : 0xc9e9b2;
        uint32_t brd = st == RS_PAUSED ? 0xc9a24a : 0x7fb35f, fg = st == RS_PAUSED ? 0x6e4d00 : 0x285e10;
        vgrad_path(c, p, pr, GR2(top, bot));
        CGContextAddPath(c, p);
        strokec(c, brd, 1);
        CGContextStrokePath(c);
        CGPathRelease(p);
        fillc(c, st == RS_PAUSED ? 0xe0a100 : 0x3fae1a, 1);
        CGContextFillEllipseInRect(c, CGRectMake(pr.x + 8, pr.y + pr.h / 2 - 3, 6, 6));
        text_emb(c, FONT_SMALL_BOLD, lbl, pr.x + 19, pr.y + pr.h / 2 + 3.5, 0, fg, 0xffffff, 0.7, 1);
    }
    prev = -1;
    for (int k = 0; k < TI_COUNT; k++) {
        int it = G.tool_order[k];
        if (iw[it] <= 0) continue;
        if (prev >= 0) x += tool_gap(prev, it);
        switch (it) {
        case TI_STEPS:
            x += button(c, x, by, bh, IC_STEP_OVER, NULL, BS_NORMAL, 1, HOT_STEP_OVER, 0) + gap;
            x += button(c, x, by, bh, IC_STEP_INTO, NULL, BS_NORMAL, 1, HOT_STEP_INTO, 0) + gap;
            x += button(c, x, by, bh, IC_STEP_OUT, NULL, BS_NORMAL, 1, HOT_STEP_OUT, 0);
            break;
        case TI_CFG: {
            double cw2 = button(c, x, by, bh, 0, cb, BS_NORMAL, 1, HOT_CFGSEL, 0);
            G.r_cfgsel = rect(x, by, cw2, bh);
            x += cw2;
            break;
        }
        case TI_RUN: x += button(c, x, by, bh, IC_PLAY, NULL, BS_BLUE, st != RS_RUNNING, HOT_RUN, 0); break;
        case TI_DEBUG: x += button(c, x, by, bh, IC_BUG, NULL, BS_NORMAL, st == RS_IDLE, HOT_DEBUG, 0); break;
        case TI_PAUSE: x += button(c, x, by, bh, pic, NULL, BS_NORMAL, st != RS_IDLE, HOT_PAUSE, 0); break;
        case TI_STOP: x += button(c, x, by, bh, IC_STOP, NULL, st != RS_IDLE ? BS_RED : BS_NORMAL, st != RS_IDLE, HOT_STOP, 0); break;
        case TI_MAP: x += button(c, x, by, bh, IC_MAP, NULL, BS_NORMAL, 1, HOT_MAP, 0); break;
        case TI_MAPTOOLS:
            x += button(c, x, by, bh, 0, "Export .md", BS_NORMAL, 1, HOT_CMAP, 43);
            break;
        default: x += button(c, x, by, bh, IC_SIDEBAR, NULL, BS_NORMAL, 1, HOT_TOGGLE_SIDE, 0); break;
        }
        prev = it;
    }
}
static void draw_tabs(CGContextRef c) {
    PRect r = G.r_tabs;
    if (r.h <= 0 || r.w <= 0) return;
    vgrad(c, rect(r.x, G.r_tool.y, r.w, G.r_tool.h), 3, (const uint32_t[]){ 0xebebeb, 0xd3d3d3, 0xb3b3b3 }, (const CGFloat[]){ 0, 0.55, 1 });
    hline(c, r.x, r.x + r.w, r.y + r.h - 1, 0x585858, 1);
    hline(c, r.x, r.x + r.w, G.r_tool.y, 0xf7f7f7, 1);
    double tw = PAP_CLAMP((r.w - 8) / PAP_MAX(1, G.ndocs), 90, 180);
    double x = r.x;
    int vis = PAP_MAX(1, (int)((r.w - 8) / tw)), first = G.cur >= vis ? G.cur - vis + 1 : 0;
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(r));
    for (int i = first; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        if (x > r.x + r.w) break;
        PRect t = rect(x, r.y + 4, tw, r.h - 4);
        int act = i == G.cur, other = G.npane > 1 && G.pane[1 - G.fpane].doc == d && !act;
        if (other) {
            vgrad(c, rect(t.x, t.y, t.w, t.h), GR2(0xe2e2e2, 0xd0d0d0));
            vline(c, t.x, t.y, t.y + t.h, 0xa6a6a6, 1);
            vline(c, t.x + t.w - 1, t.y, t.y + t.h, 0xa6a6a6, 1);
        } else if (act) {
            CGPathRef tp = rrect(rect(t.x, t.y, t.w, t.h + 6), 5);
            vgrad_path(c, tp, t, GR2(0xfbfbfb, 0xf4f4f4));
            CGContextAddPath(c, tp);
            strokec(c, 0x8a8a8a, 1);
            CGContextSetLineWidth(c, 1);
            CGContextStrokePath(c);
            CGPathRelease(tp);
        } else {
            vline(c, t.x + t.w - 1, t.y + 5, t.y + t.h - 5, 0x9d9d9d, 1);
            vline(c, t.x + t.w, t.y + 5, t.y + t.h - 5, 0xe0e0e0, 0.8);
        }
        char name[300];
        snprintf(name, sizeof(name), "%s%s", doc_modified(d) ? "• " : "", d->name);
        double lw = PAP_MIN(ui_text_width(FONT_SMALL_BOLD, name), tw - 34);
        double lx = t.x + (t.w - lw) / 2 + 4;
        text_emb(c, FONT_SMALL_BOLD, name, lx, t.y + t.h / 2 + 4, tw - 34, act ? 0x2f2f2f : 0x505050, 0xffffff, 0.75, 1);
        PRect cr = rect(t.x + 7, t.y + (t.h - 14) / 2, 14, 14);
        if (act || is_pressed(HOT_TAB_CLOSE, i)) {
            fillc(c, 0x8a8a8a, is_pressed(HOT_TAB_CLOSE, i) ? 1 : 0.55);
            CGContextFillEllipseInRect(c, CGRectMake(cr.x, cr.y, cr.w, cr.h));
            strokec(c, 0xffffff, 1);
            CGContextSetLineWidth(c, 1.5);
            CGContextMoveToPoint(c, cr.x + 4.5, cr.y + 4.5); CGContextAddLineToPoint(c, cr.x + 9.5, cr.y + 9.5);
            CGContextMoveToPoint(c, cr.x + 9.5, cr.y + 4.5); CGContextAddLineToPoint(c, cr.x + 4.5, cr.y + 9.5);
            CGContextStrokePath(c);
        }
        PRect th = t;
        if (th.x + th.w > r.x + r.w) th.w = PAP_MAX(0.0, r.x + r.w - th.x);
        hot_add(th, HOT_TAB, i, 1);
        if (cr.x + cr.w <= r.x + r.w) hot_add(cr, HOT_TAB_CLOSE, i, 1);
        x += tw;
    }
    CGContextRestoreGState(c);
}
static void icon_folder(CGContextRef c, double x, double y) {
    CGPathRef tab = rrect(rect(x, y + 0.5, 6.5, 4), 1.2);
    CGPathRef body = rrect(rect(x, y + 2.5, 15, 10.5), 1.6);
    vgrad_path(c, tab, rect(x, y, 15, 13), GR2(0x8fa9cc, 0x7895bd));
    vgrad_path(c, body, rect(x, y + 2.5, 15, 10.5), GR2(0xa9c1df, 0x7393c0));
    CGContextAddPath(c, body);
    strokec(c, 0x52709a, 0.9);
    CGContextSetLineWidth(c, 0.8);
    CGContextStrokePath(c);
    hline(c, x + 1, x + 14, y + 4, 0xd8e4f2, 0.9);
    CGPathRelease(tab);
    CGPathRelease(body);
}
static void icon_file(CGContextRef c, double x, double y, uint32_t tag) {
    CGContextMoveToPoint(c, x + 1.5, y + 0.5);
    CGContextAddLineToPoint(c, x + 8.5, y + 0.5);
    CGContextAddLineToPoint(c, x + 11.5, y + 3.5);
    CGContextAddLineToPoint(c, x + 11.5, y + 13.5);
    CGContextAddLineToPoint(c, x + 1.5, y + 13.5);
    CGContextClosePath(c);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextMoveToPoint(c, x + 1.5, y + 0.5);
    CGContextAddLineToPoint(c, x + 8.5, y + 0.5);
    CGContextAddLineToPoint(c, x + 11.5, y + 3.5);
    CGContextAddLineToPoint(c, x + 11.5, y + 13.5);
    CGContextAddLineToPoint(c, x + 1.5, y + 13.5);
    CGContextClosePath(c);
    strokec(c, 0x8793a6, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    fillc(c, 0xd5dbe4, 1);
    CGContextFillRect(c, CGRectMake(x + 8.5, y + 0.5, 3, 3));
    if (tag) frect(c, rect(x + 2.5, y + 9.5, 8, 3), tag, 0.85);
    else for (int k = 0; k < 3; k++) hline(c, x + 3.5, x + 9.5, y + 5.5 + k * 2.5, 0xb9c1cd, 1);
}
static uint32_t lang_tag(int lang) { return lang_get(lang)->color; }
static void draw_sidebar(CGContextRef c) {
    PRect r = G.r_side;
    if (r.w <= 0) return;
    frect(c, r, 0xc5ccd4, 1);
    for (double x = r.x + 5; x < r.x + r.w; x += 7) frect(c, rect(x, r.y, 2, r.h), 0xcbd2d8, 1);
    Project *p = G.proj;
    char hdr[300];
    snprintf(hdr, sizeof(hdr), "%s", p ? p->name : "NO FOLDER");
    for (char *q = hdr; *q; q++) if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
    text_emb(c, FONT_SMALL_BOLD, hdr, r.x + 12, r.y + 18, r.w - 24, 0x4c566c, 0xffffff, 0.9, 1);
    if (!p) {
        text_emb(c, FONT_UI, "Open a folder with ⌘O", r.x + 12, r.y + 48, r.w - 24, 0x5d677b, 0xffffff, 0.8, 1);
        text_emb(c, FONT_SMALL, "or drop one on the Dock icon", r.x + 12, r.y + 66, r.w - 24, 0x6d778a, 0xffffff, 0.8, 1);
        return;
    }
    if (!proj_ready(p)) {
        char s[96];
        snprintf(s, sizeof(s), "Scanning… %u items", atomic_load(&p->progress));
        text_emb(c, FONT_UI, s, r.x + 12, r.y + 48, r.w - 24, 0x5d677b, 0xffffff, 0.8, 1);
        return;
    }
    PRect lr = rect(r.x, r.y + SIDE_HDR, r.w, r.h - SIDE_HDR);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(lr));
    uint32_t first = (uint32_t)(G.side_sy / SIDE_ROW);
    for (uint32_t k = first; k < p->nrows; k++) {
        double y = lr.y + k * SIDE_ROW - G.side_sy;
        if (y > lr.y + lr.h) break;
        uint32_t idx = p->rows[k];
        PEntry *e = &p->e[idx];
        int sel = (int64_t)idx == G.side_sel;
        if (sel) {
            vgrad(c, rect(r.x, y, r.w, SIDE_ROW), GR2(0x3f97f3, 0x1366e0));
            hline(c, r.x, r.x + r.w, y, 0x2b7de0, 1);
        }
        double x = r.x + 10 + e->depth * 14;
        if (e->is_dir) {
            fillc(c, sel ? 0xffffff : 0x657186, 1);
            double cx = x + 4, cy = y + SIDE_ROW / 2;
            if (e->expanded) {
                CGContextMoveToPoint(c, cx - 4, cy - 2.5); CGContextAddLineToPoint(c, cx + 4, cy - 2.5); CGContextAddLineToPoint(c, cx, cy + 3);
            } else {
                CGContextMoveToPoint(c, cx - 2.5, cy - 4); CGContextAddLineToPoint(c, cx + 3, cy); CGContextAddLineToPoint(c, cx - 2.5, cy + 4);
            }
            CGContextClosePath(c);
            CGContextFillPath(c);
            icon_folder(c, x + 12, y + 3.5);
            x += 32;
        } else {
            icon_file(c, x + 14, y + 3, lang_tag(lang_from_name(proj_basename(p, idx))));
            x += 32;
        }
        const char *nm = proj_basename(p, idx);
        uint32_t gs = git_path_col(proj_rel(p, idx), e->is_dir), gc = sel ? 0 : gs;
        double nw = r.x + r.w - x - (gs ? 24 : 6);
        if (sel) text_emb(c, FONT_UI, nm, x, y + 14.5, nw, 0xffffff, 0x0b3f8c, 0.6, -1);
        else text_emb(c, FONT_UI, nm, x, y + 14.5, nw, gc ? gc : 0x262c38, 0xffffff, 0.55, 1);
        if (gs) {
            fillc(c, 0xf28c1c, 1);
            CGContextFillEllipseInRect(c, CGRectMake(r.x + r.w - 19, y + SIDE_ROW / 2 - 3.5, 7, 7));
        }
    }
    sbar(c, lr, p->nrows * SIDE_ROW + SIDE_ROW, &G.side_sy);
    CGContextRestoreGState(c);
}
static void status_arrow(CGContextRef c, PRect ar) {
    CGPathRef ap = rrect(ar, 4);
    if (is_pressed(HOT_TOGGLE_PANEL, 0)) vgrad_path(c, ap, ar, GR2(0xbdbdbd, 0xa5a5a5));
    else if (G.show_panel) vgrad_path(c, ap, ar, GR4(0x7aa7ee, 0x4f86e3, 0x3b74dc, 0x2f66d2, 0.5));
    else vgrad_path(c, ap, ar, GR2(0xf7f7f7, 0xd9d9d9));
    CGContextAddPath(c, ap);
    strokec(c, G.show_panel ? 0x2552a8 : 0x8f8f8f, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(ap);
    double ax = ar.x + ar.w / 2, ay = ar.y + ar.h / 2;
    fillc(c, G.show_panel ? 0xffffff : 0x4a4a4a, 1);
    if (G.panel_right) { CGContextMoveToPoint(c, ax + 2.5, ay - 4.5); CGContextAddLineToPoint(c, ax + 2.5, ay + 4.5); CGContextAddLineToPoint(c, ax - 3, ay); }
    else { CGContextMoveToPoint(c, ax - 4.5, ay + 2.5); CGContextAddLineToPoint(c, ax + 4.5, ay + 2.5); CGContextAddLineToPoint(c, ax, ay - 3); }
    CGContextClosePath(c);
    CGContextFillPath(c);
    hot_add(rect(ar.x - 4, G.r_status.y + 1, ar.w + 8, G.r_status.h - 1), HOT_TOGGLE_PANEL, 0, 1);
}
static double status_git_w(char *gl, size_t cap) {
    const GitInfo *gi = git_info();
    gl[0] = 0;
    if (gi->repo) {
        int k = snprintf(gl, cap, "%s", gi->branch);
        if (gi->ahead && k > 0 && k < (int)cap) k += snprintf(gl + k, cap - (size_t)k, "  ↑%d", gi->ahead);
        if (gi->behind && k > 0 && k < (int)cap) snprintf(gl + k, cap - (size_t)k, "  ↓%d", gi->behind);
    }
    double gtw = gl[0] ? PAP_MIN(ui_text_width(FONT_SMALL_BOLD, gl), 180.0) + 6 : 0;
    return gtw + 24 + (gi->nfiles ? 10 : 0);
}
static void status_git(CGContextRef c, PRect gr, const char *gl) {
    const GitInfo *gi = git_info();
    int gon = G.show_panel && G.panel_tab == PT_GIT;
    CGPathRef gp = rrect(gr, 4);
    if (is_pressed(HOT_GIT_TOGGLE, 0)) vgrad_path(c, gp, gr, GR2(0xbdbdbd, 0xa5a5a5));
    else if (gon) vgrad_path(c, gp, gr, GR4(0x7aa7ee, 0x4f86e3, 0x3b74dc, 0x2f66d2, 0.5));
    else vgrad_path(c, gp, gr, GR2(0xf7f7f7, 0xd9d9d9));
    CGContextAddPath(c, gp);
    strokec(c, gon ? 0x2552a8 : 0x8f8f8f, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(gp);
    git_glyph(c, gr.x + 12, gr.y + gr.h / 2, gon ? 0xffffff : 0x3b4a63);
    if (gl[0]) text_trunc(c, FONT_SMALL_BOLD, gl, gr.x + 21, gr.y + 13, gr.w - 24 - (gi->nfiles ? 10 : 0) + 6, gon ? 0xffffff : 0x2a2a2a, 1);
    if (gi->nfiles) {
        fillc(c, gon ? 0xffffff : 0xe08a00, 1);
        CGContextFillEllipseInRect(c, CGRectMake(gr.x + gr.w - 11, gr.y + gr.h / 2 - 3, 6, 6));
    }
    hot_add(gr, HOT_GIT_TOGGLE, 0, 1);
}
static void draw_status(CGContextRef c) {
    PRect r = G.r_status;
    vgrad(c, r, GR2(0xe4e4e4, 0xc5c5c5));
    hline(c, 0, r.w, r.y, 0x8c8c8c, 1);
    hline(c, 0, r.w, r.y + 1, 0xf7f7f7, 0.8);
    Doc *d = app_doc();
    static char tx[ST_COUNT][300];
    for (int i = 0; i < ST_COUNT; i++) tx[i][0] = 0;
    int msg_on = G.msg[0] && (now_ms() < G.msg_until || G.headless);
    int hid[ST_COUNT];
    for (int i = 0; i < ST_COUNT; i++) hid[i] = HOT_STATUS;
    if (d && d->tool) {
        snprintf(tx[ST_POS], 300, "%s", d->name);
        ref_status(d, tx[ST_LANG], 300);
    } else if (d) {
        uint64_t L = doc_line_of(d, d->cur);
        int64_t col = col_of_off(d, d->cur);
        uint64_t a = PAP_MIN(d->cur, d->anchor), b = PAP_MAX(d->cur, d->anchor);
        char sel[64] = "";
        if (b > a) snprintf(sel, sizeof(sel), " (%llu selected)", (unsigned long long)(b - a));
        if (d->nx) snprintf(sel, sizeof(sel), " (%d cursors)", d->nx + 1);
        snprintf(tx[ST_POS], 300, "Line %llu, Column %lld%s", (unsigned long long)L + 1, (long long)col + 1, sel);
        snprintf(tx[ST_LANG], 300, "%s", lang_label(d->lang));
        snprintf(tx[ST_ENC], 300, "%s", doc_encoding_name(d));
        snprintf(tx[ST_INDENT], 300, "%s: %d", d->use_tabs ? "Tabs" : "Spaces", TABW);
        if (d->wrap) snprintf(tx[ST_WRAP], 300, "Wrap");
        const char *ls = lsp_status(d);
        const Diag *dg;
        int nd = lsp_diags(d, &dg), ne = 0, nw = 0;
        for (int i = 0; i < nd; i++) { if (dg[i].severity == 1) ne++; else if (dg[i].severity == 2) nw++; }
        if (ls && (ne || nw)) snprintf(tx[ST_LSP], 300, "%s  %d ✕  %d ⚠", ls, ne, nw);
        else if (ls) snprintf(tx[ST_LSP], 300, "%s", ls);
        else if (ne || nw) snprintf(tx[ST_LSP], 300, "%d ✕  %d ⚠", ne, nw);
        uint64_t n = doc_line_count(d);
        char ln[40], out[48];
        int k = snprintf(ln, sizeof(ln), "%llu", (unsigned long long)n), o = 0;
        for (int i = 0; i < k; i++) { if (i && (k - i) % 3 == 0) out[o++] = ','; out[o++] = ln[i]; }
        out[o] = 0;
        snprintf(tx[ST_LINES], 300, "%s lines", out);
        snprintf(tx[ST_SIZE], 300, "%.1f MB", d->len / 1048576.0);
        snprintf(tx[ST_TIME], 300, "opened in %.1f ms", d->load_ms);
        hid[ST_LANG] = HOT_LANG;
        hid[ST_ENC] = HOT_ENC;
    } else if (G.proj && proj_ready(G.proj)) {
        snprintf(tx[ST_POS], 300, "%s", G.proj->name);
        snprintf(tx[ST_LANG], 300, "%u files", G.proj->nfiles);
    }
    if (msg_on) tx[ST_LINES][0] = tx[ST_SIZE][0] = tx[ST_TIME][0] = 0;
    char gl[300];
    double wd[ST_COUNT];
    for (int i = 0; i < ST_COUNT; i++) wd[i] = tx[i][0] ? ui_text_width(FONT_SMALL, tx[i]) : 0;
    wd[ST_GIT] = status_git_w(gl, sizeof(gl));
    wd[ST_PANEL] = 20;
    wd[ST_SPACER] = 0;
    int sp = 0;
    while (sp < ST_COUNT && G.status_order[sp] != ST_SPACER) sp++;
    double rtot = 0;
    int prev = -1;
    for (int k = sp + 1; k < ST_COUNT; k++) {
        int it = G.status_order[k];
        if (wd[it] <= 0) continue;
        if (prev >= 0) rtot += prev < ST_GIT && it < ST_GIT ? 22 : 8;
        rtot += wd[it];
        prev = it;
    }
    double rstart = r.w - 20 - rtot, x = 10, limit = rstart - 24;
    prev = -1;
    for (int pass = 0; pass < 2; pass++) {
        int from = pass ? sp + 1 : 0, to = pass ? ST_COUNT : sp;
        if (pass) { x = rstart; prev = -1; }
        for (int k = from; k < to; k++) {
            int it = G.status_order[k];
            if (wd[it] <= 0) continue;
            double gap = prev >= 0 ? (prev < ST_GIT && it < ST_GIT ? 22 : 8) : 0;
            if (prev >= 0 && gap > 10) text(c, FONT_SMALL, "·", x + gap / 2 - 2, r.y + 15, 0x7a7a7a, 1);
            x += gap;
            if (!pass && x + PAP_MIN(wd[it], 40.0) > limit) break;
            double w = pass ? wd[it] : PAP_MIN(wd[it], limit - x);
            if (it == ST_GIT) status_git(c, rect(x, r.y + 2, w, r.h - 4), gl);
            else if (it == ST_PANEL) status_arrow(c, rect(x, r.y + 2, w, r.h - 4));
            else {
                text_emb(c, FONT_SMALL, tx[it], x, r.y + 15, w + 1, 0x3c3c3c, 0xffffff, 0.8, 1);
                hot_add(rect(x - 4, r.y + 2, w + 8, r.h - 4), hid[it], hid[it] == HOT_STATUS ? it : 0, 1);
            }
            x += w;
            prev = it;
        }
        if (!pass) {
            PRect spr = rect(x + 8, r.y + 2, PAP_MAX(0.0, rstart - x - 16), r.h - 4);
            hot_add(spr, HOT_STATUS, ST_SPACER, 0);
            if (msg_on && spr.w > 40) {
                double mw = PAP_MIN(ui_text_width(FONT_SMALL, G.msg), spr.w - 8);
                text_emb(c, FONT_SMALL, G.msg, spr.x + spr.w - mw, r.y + 15, mw, 0x3c3c3c, 0xffffff, 0.8, 1);
            }
        }
    }
}
static void draw_reorder_mark(CGContextRef c) {
    for (int i = 0; i < G.nhot; i++) {
        int k = 0;
        if (app_reorder_item(&G.hot[i], &k) != G.rd_item || k != G.rd_kind || (k == RS_STATUS && G.rd_item == ST_SPACER)) continue;
        CGPathRef p = rrect(G.hot[i].r, 4);
        CGContextAddPath(c, p);
        fillc(c, 0x000000, 0.16);
        CGContextFillPath(c);
        CGPathRelease(p);
    }
}
static void cfg_seg(CGContextRef c, double x, double y, const char *const *labels, int n, int sel, int base) {
    for (int i = 0; i < n; i++) {
        double w = ui_text_width(FONT_SMALL_BOLD, labels[i]) + 26;
        PRect s = rect(x, y, w, 24);
        CGPathRef p = rrect(s, 5);
        if (i == sel) vgrad_path(c, p, s, GR4(0x7aa7ee, 0x4f86e3, 0x3b74dc, 0x2f66d2, 0.5));
        else vgrad_path(c, p, s, GR2(0xfdfdfd, 0xdcdcdc));
        CGContextAddPath(c, p);
        strokec(c, i == sel ? 0x2a5aa8 : 0x8f8f8f, 1);
        CGContextSetLineWidth(c, 1);
        CGContextStrokePath(c);
        CGPathRelease(p);
        text(c, FONT_SMALL_BOLD, labels[i], x + 13, y + 16, i == sel ? 0xffffff : 0x444444, 1);
        hot_add(s, HOT_CFG, base + i, 1);
        x += w + 6;
    }
}
static void draw_cfg_dialog(CGContextRef c) {
    static const char *const labels[7] = { "Name", "Program arguments", "Working directory", "Environment", "Input file (stdin)", "Build command", "Run command" };
    static const char *const ph[7] = { "", "e.g. --verbose data.txt", "project or file folder", "e.g. DEBUG=1 NAME=\"two words\"", "none — type a path or Choose…",
                                       "language default — {file} {dir} {stem} {bin}", "language default — {bin} {file}" };
    frect(c, rect(0, 0, G.w, G.h), 0x000000, 0.22);
    double W = PAP_MIN(900.0, G.w - 40), H = PAP_MIN(780.0, G.h - 40), x0 = (G.w - W) / 2, y0 = PAP_MAX(30.0, (G.h - H) / 2 - 10);
    PRect pr = rect(x0, y0, W, H);
    G.r_ov = pr;
    G.r_ov_list = rect(0, 0, 0, 0);
    CGContextSaveGState(c);
    CGColorRef sh = CGColorCreateGenericRGB(0, 0, 0, 0.45);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 8), 24, sh);
    CGPathRef pp = rrect(pr, 8);
    CGContextAddPath(c, pp);
    fillc(c, 0xe9e9e9, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(sh);
    CGContextSaveGState(c);
    CGContextAddPath(c, pp);
    CGContextClip(c);
    vgrad(c, rect(x0, y0, W, 30), GR2(0xf2f2f2, 0xd2d2d2));
    hline(c, x0, x0 + W, y0 + 29, 0x9a9a9a, 1);
    const char *title = "Run / Debug Configurations";
    text_emb(c, FONT_UI_BOLD, title, x0 + (W - ui_text_width(FONT_UI_BOLD, title)) / 2, y0 + 20, 0, 0x333333, 0xffffff, 0.8, 1);
    PRect lr = rect(x0 + 14, y0 + 44, 210, H - 44 - 92);
    frect(c, lr, 0xffffff, 1);
    for (int i = 0; i < G.cfg_n; i++) {
        PRect row = rect(lr.x, lr.y + i * 24, lr.w, 24);
        if (row.y + row.h > lr.y + lr.h) break;
        int sel = i == G.cfg_sel;
        if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
        draw_icon(c, IC_PLAY, row.x + 14, row.y + 12, 9, sel ? 0xffffff : 0x3a9a3a, 1);
        text_trunc(c, FONT_UI, G.cfg_list[i].name[0] ? G.cfg_list[i].name : "Unnamed", row.x + 26, row.y + 16.5, lr.w - 34, sel ? 0xffffff : 0x1d1d1d, 1);
        hot_add(row, HOT_CFG, i, 1);
    }
    if (!G.cfg_n) text_trunc(c, FONT_SMALL, "No configurations — press +", lr.x + 10, lr.y + 20, lr.w - 20, 0x9a9a9a, 1);
    CGContextAddRect(c, CGRectMake(lr.x + 0.5, lr.y + 0.5, lr.w - 1, lr.h - 1));
    strokec(c, 0x9a9a9a, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    double by = lr.y + lr.h + 8;
    small_button(c, rect(lr.x, by, 30, 24), "+", HOT_CFG, 300);
    small_button(c, rect(lr.x + 34, by, 30, 24), "−", HOT_CFG, 301);
    small_button(c, rect(lr.x + 68, by, 60, 24), "Copy", HOT_CFG, 302);
    double fx = lr.x + lr.w + 22, lw = 132, tx = fx + lw + 10, tw = x0 + W - 16 - tx;
    RunCfg *r = G.cfg_sel >= 0 && G.cfg_sel < G.cfg_n ? &G.cfg_list[G.cfg_sel] : NULL;
    if (r) {
        double y = y0 + 44;
        static const int order[11] = { 0, -1, -2, 7, -3, 1, 2, 3, 4, 5, 6 };
        for (int oi = 0; oi < 11; oi++) {
            int f = order[oi];
            if (f == -1) {
                static const char *const bl[2] = { "Debug  -O0 -g", "Release  -O2" }, *const sl[3] = { "No sanitizers", "Address + UB", "Thread" };
                static const char *const bd[2] = { "Debug: no optimisation, with debug information — every line and variable can be inspected.",
                                                   "Release: optimised (-O2), assert() off (-DNDEBUG) — fast, harder to step through." };
                static const char *const sd[3] = { "No extra checks — normal speed.",
                                                   "Stops at out-of-bounds access, use after free, leaks, integer overflow, null misuse — about 2× slower.",
                                                   "Stops at data races between threads — 5–15× slower; not together with Address." };
                text(c, FONT_UI, "Build", fx + lw - ui_text_width(FONT_UI, "Build"), y + 16, 0x3a3a3a, 1);
                cfg_seg(c, tx, y, bl, 2, r->release, 200);
                y = text_wrap(c, FONT_SMALL, bd[r->release ? 1 : 0], tx, y + 38, tw, 14, 0x7a7a7a) + 2;
                text(c, FONT_UI, "Sanitizers", fx + lw - ui_text_width(FONT_UI, "Sanitizers"), y + 16, 0x3a3a3a, 1);
                cfg_seg(c, tx, y, sl, 3, r->san, 210);
                y = text_wrap(c, FONT_SMALL, sd[PAP_CLAMP(r->san, 0, 2)], tx, y + 38, tw, 14, 0x7a7a7a) + 6;
                continue;
            }
            if (f == -2) {
                text(c, FONT_UI, "Standard", fx + lw - ui_text_width(FONT_UI, "Standard"), y + 17, 0x3a3a3a, 1);
                char sv[64];
                snprintf(sv, sizeof(sv), "%s  ▾", r->std[0] ? r->std : "language default");
                double sw = ui_text_width(FONT_UI_BOLD, sv) + 26;
                small_button(c, rect(tx, y + 1, sw, 24), sv, HOT_CFG, 320);
                double lx = tx + sw + 24;
                text(c, FONT_UI, "Process limit", lx, y + 17, 0x3a3a3a, 1);
                lx += ui_text_width(FONT_UI, "Process limit") + 10;
                int foc = G.cfg_field == 8;
                char mp[16];
                snprintf(mp, sizeof(mp), "%d", r->maxproc);
                const char *v = foc ? G.ov_text : r->maxproc > 0 ? mp : "";
                PRect fr = rect(lx, y, 80, 26);
                frect(c, fr, 0xffffff, 1);
                CGContextAddRect(c, CGRectMake(fr.x + 0.5, fr.y + 0.5, fr.w - 1, fr.h - 1));
                strokec(c, foc ? 0x3a73e6 : 0x9a9a9a, 1);
                CGContextSetLineWidth(c, foc ? 2 : 1);
                CGContextStrokePath(c);
                double vw = 0;
                if (*v) vw = text_trunc(c, FONT_MONO, v, fr.x + 7, fr.y + 18, fr.w - 14, 0x1d1d1d, 1);
                else text_trunc(c, FONT_SMALL, "256", fr.x + 7, fr.y + 17.5, fr.w - 14, 0xa6a6a6, 1);
                if (foc) frect(c, rect(fr.x + 7 + vw + 1, fr.y + 5, 2, 16), 0x3a73e6, 1);
                hot_add(fr, HOT_CFG, 108, 1);
                text_trunc(c, FONT_SMALL, "processes at most — stops fork bombs", fr.x + fr.w + 8, y + 17, x0 + W - 16 - fr.x - fr.w - 8, 0x7a7a7a, 1);
                y += 36;
                continue;
            }
            if (f == -3) {
                const char *fv = G.cfg_field == 7 ? G.ov_text : r->f[RC_FLAGS];
                char ex[2400];
                int nf = flags_explain(fv, ex, sizeof(ex));
                if (!nf) snprintf(ex, sizeof(ex), "e.g. -Wall -Wextra -Wpedantic -O2 -Isrc -DDEBUG=1 -lm — each flag is explained here as you type");
                int shown = 0;
                for (char *ln = ex; ln && *ln && shown < 5; shown++) {
                    char *nl = strchr(ln, '\n');
                    if (nl) *nl = 0;
                    char *dash = nf ? strstr(ln, " — ") : NULL;
                    if (dash) {
                        *dash = 0;
                        double kw = text_trunc(c, FONT_MONO, ln, tx, y + 12, tw * 0.3, 0x2e0d6e, 1);
                        text_trunc(c, FONT_SMALL, dash + 5, tx + kw + 8, y + 12, tw - kw - 8, 0x5a6478, 1);
                    } else text_trunc(c, FONT_SMALL, ln, tx, y + 12, tw, 0x9a9a9a, 1);
                    y += 16;
                    ln = nl ? nl + 1 : NULL;
                }
                if (nf > 5) { char more[64]; snprintf(more, sizeof(more), "… and %d more — every flag is in Help → Manual", nf - 5); text(c, FONT_SMALL, more, tx, y + 12, 0x9a9a9a, 1); y += 16; }
                y += 8;
                continue;
            }
            const char *v = f == G.cfg_field ? G.ov_text : f == 0 ? r->name : r->f[f - 1];
            int foc = f == G.cfg_field, browse = f == 2 || f == 4;
            double fw = tw - (browse ? 84 : f == 7 ? 104 : 0);
            const char *lab = f == 7 ? "Compiler flags" : labels[f];
            text(c, FONT_UI, lab, fx + lw - ui_text_width(FONT_UI, lab), y + 17, 0x3a3a3a, 1);
            PRect fr = rect(tx, y, fw, 26);
            frect(c, fr, 0xffffff, 1);
            CGContextAddRect(c, CGRectMake(fr.x + 0.5, fr.y + 0.5, fr.w - 1, fr.h - 1));
            strokec(c, foc ? 0x3a73e6 : 0x9a9a9a, 1);
            CGContextSetLineWidth(c, foc ? 2 : 1);
            CGContextStrokePath(c);
            double vw = 0;
            if (*v) vw = text_trunc(c, f >= 1 ? FONT_MONO : FONT_UI, v, fr.x + 7, fr.y + 18, fr.w - 14, 0x1d1d1d, 1);
            else text_trunc(c, FONT_SMALL, f == 7 ? "-Wall -Wextra -O2 …" : ph[f], fr.x + 7, fr.y + 17.5, fr.w - 14, 0xa6a6a6, 1);
            if (foc) frect(c, rect(fr.x + 7 + vw + 1, fr.y + 5, 2, 16), 0x3a73e6, 1);
            hot_add(fr, HOT_CFG, 100 + f, 1);
            if (browse) small_button(c, rect(fr.x + fr.w + 8, y + 1, 76, 24), "Choose…", HOT_CFG, f == 2 ? 310 : 311);
            if (f == 7) small_button(c, rect(fr.x + fr.w + 8, y + 1, 96, 24), "Add Flag ▾", HOT_CFG, 330);
            y += f == 7 ? 30 : 34;
        }
        static const char *const fd[9] = {
            "Name — shown in the toolbar menu next to Stop, where you switch between configurations.",
            "Program arguments — the words given to main(argc, argv) after the program name. Put quotes around values with spaces: --out \"my file.txt\".",
            "Working directory — the folder the program starts in; relative paths such as fopen(\"data.txt\") are looked up here. Empty: the project folder, or the folder of the file.",
            "Environment — variables for the program, NAME=value separated by spaces; the program reads them with getenv(\"NAME\").",
            "Input file — the program reads this file as if it were typed on the keyboard (stdin). Empty: type the input in the Output tab.",
            "Build command — replaces how the file is compiled. {file} this file · {dir} its folder · {stem} name without extension · {bin} the program. Empty: the language default.",
            "Run command — replaces how the program is started, e.g. {bin} big.txt | head. Empty: runs the built program.",
            "Compiler flags — added to the build command: warnings (-Wall -Wextra), optimisation (-O2), include folders (-Iinclude), macros (-DDEBUG), libraries (-lcurl). The standard picked above replaces any -std=.",
            "Process limit — the most processes one run may start. A program that calls fork() in a loop (a fork bomb) hits the limit and Rosetta Stoned stops all of them. Empty: 256." };
        y = text_wrap(c, FONT_SMALL, fd[PAP_CLAMP(G.cfg_field, 0, 8)], tx, y + 6, tw, 15, 0x5a6478);
        char pv[1400];
        app_cfg_preview(pv, sizeof(pv));
        if (pv[0]) {
            text(c, FONT_SMALL_BOLD, "Build:", tx, y + 18, 0x5a6478, 1);
            text_wrap(c, FONT_MONO, pv, tx + 44, y + 6, tw - 44, 15, 0x1c4fa8);
        }
    } else text(c, FONT_UI, "Add a configuration with + to set arguments, environment, input and build type.", fx, y0 + 64, 0x7a7a7a, 1);
    double bw = 86;
    small_button(c, rect(x0 + W - 14 - bw, y0 + H - 38, bw, 26), "OK", HOT_CFG, 400);
    small_button(c, rect(x0 + W - 14 - bw * 2 - 10, y0 + H - 38, bw, 26), "Cancel", HOT_CFG, 401);
    CGContextRestoreGState(c);
    CGContextAddPath(c, pp);
    strokec(c, 0x6e6e6e, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
}
static void key_btn(CGContextRef c, PRect r, const char *label, int rec, int bad, int arg) {
    CGPathRef p = rrect(r, 4);
    if (rec) vgrad_path(c, p, r, GR2(0x5d97f0, 0x2f6fde));
    else vgrad_path(c, p, r, GR2(0xffffff, 0xeeeeee));
    CGContextAddPath(c, p);
    strokec(c, rec ? 0x2a5aa8 : bad ? 0xd0453a : 0xa0a0a0, 1);
    CGContextSetLineWidth(c, bad && !rec ? 1.5 : 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    const char *t = rec ? "Type the shortcut…" : label[0] ? label : "none";
    double tw = PAP_MIN(ui_text_width(rec ? FONT_SMALL_BOLD : FONT_UI_BOLD, t), r.w - 10);
    text_trunc(c, rec ? FONT_SMALL_BOLD : FONT_UI_BOLD, t, r.x + (r.w - tw) / 2, r.y + r.h / 2 + 4.5, r.w - 10, rec ? 0xffffff : bad ? 0xc0392b : label[0] ? 0x1d1d1d : 0xa6a6a6, 1);
    hot_add(r, HOT_KEYREC, arg, 1);
}
static void draw_settings(CGContextRef c) {
    frect(c, rect(0, 0, G.w, G.h), 0x000000, 0.22);
    double W = PAP_MIN(900.0, G.w - 40), H = PAP_MIN(640.0, G.h - 40), x0 = (G.w - W) / 2, y0 = PAP_MAX(40.0, (G.h - H) / 2 - 10);
    PRect pr = rect(x0, y0, W, H);
    G.r_ov = pr;
    CGContextSaveGState(c);
    CGColorRef sh = CGColorCreateGenericRGB(0, 0, 0, 0.45);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 8), 24, sh);
    CGPathRef pp = rrect(pr, 8);
    CGContextAddPath(c, pp);
    fillc(c, 0xececec, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(sh);
    CGContextSaveGState(c);
    CGContextAddPath(c, pp);
    CGContextClip(c);
    vgrad(c, rect(x0, y0, W, 30), GR2(0xf2f2f2, 0xd2d2d2));
    hline(c, x0, x0 + W, y0 + 29, 0x9a9a9a, 1);
    text_emb(c, FONT_UI_BOLD, "Settings", x0 + (W - ui_text_width(FONT_UI_BOLD, "Settings")) / 2, y0 + 20, 0, 0x333333, 0xffffff, 0.8, 1);
    int nconf = 0;
    for (int i = 0; i < keys_count(); i++) if (keys_conflict(i, NULL) >= 0) nconf++;
    char hdr[128];
    snprintf(hdr, sizeof(hdr), nconf ? "KEYBOARD SHORTCUTS — %d in conflict" : "KEYBOARD SHORTCUTS", nconf / 2 + nconf % 2);
    text(c, FONT_SMALL_BOLD, "INTERFACE SIZE — text, lists and buttons · code and terminal follow ⌘+ / ⌘−", x0 + 18, y0 + 52, 0x5a6478, 1);
    {
        const char *zl[UI_NZOOM] = { "90%", "100%", "110%", "125%", "150%" };
        int za[UI_NZOOM], zs = 101;
        double zw = 0, zx;
        for (int i = 0; i < UI_NZOOM; i++) { za[i] = 100 + i; if (fabs(UZ - UI_ZOOMS[i]) < 0.01) zs = za[i]; zw += ui_text_width(FONT_SMALL_BOLD, zl[i]) + 16; }
        zx = x0 + W - 18 - zw;
        seg_buttons(c, &zx, y0 + 38, zl, za, UI_NZOOM, zs, HOT_SETBTN);
    }
    y0 += 34;
    H -= 34;
    text(c, FONT_SMALL_BOLD, hdr, x0 + 18, y0 + 52, nconf ? 0xc0392b : 0x5a6478, 1);
    PRect sf = rect(x0 + W - 18 - 300, y0 + 38, 300, 24);
    frect(c, sf, 0xffffff, 1);
    CGContextAddRect(c, CGRectMake(sf.x + 0.5, sf.y + 0.5, sf.w - 1, sf.h - 1));
    strokec(c, G.key_rec < 0 ? 0x3a73e6 : 0xa0a0a0, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    draw_icon(c, IC_SEARCH, sf.x + 13, sf.y + 12, 11, 0x8a8a8a, 1);
    if (G.ov_len) {
        double tw = text_trunc(c, FONT_UI, G.ov_text, sf.x + 24, sf.y + 17, sf.w - 30, 0x1d1d1d, 1);
        if (G.key_rec < 0) frect(c, rect(sf.x + 25 + tw, sf.y + 5, 2, 14), 0x3a73e6, 1);
    } else text_trunc(c, FONT_SMALL, "Search a command or a shortcut", sf.x + 24, sf.y + 16.5, sf.w - 30, 0xa6a6a6, 1);
    PRect lr = rect(x0 + 14, y0 + 72, W - 28, H - 72 - 64);
    G.r_ov_list = lr;
    frect(c, lr, 0xffffff, 1);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(lr));
    double kw = 150, kx = lr.x + lr.w - kw - 74;
    for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
        double ry = lr.y + i * OV_ROW - G.ov_sy;
        if (ry > lr.y + lr.h) break;
        int idx = (int)G.ov_res[i];
        MenuCmd *m = keys_at(idx);
        const char *sys;
        int j = keys_conflict(idx, &sys);
        PRect row = rect(lr.x, ry, lr.w, OV_ROW);
        if (j >= 0 || sys) frect(c, row, 0xfdeceb, 1);
        else if (i == G.ov_sel) frect(c, row, 0xeaf1fd, 1);
        else if (i & 1) frect(c, row, 0xf7f8fa, 1);
        double mw = text_trunc(c, FONT_SMALL, m->menu, lr.x + 12, ry + OV_ROW / 2 + 4, 70, 0x9aa3b2, 1);
        (void)mw;
        double tw = text_trunc(c, FONT_UI, m->title, lr.x + 84, ry + OV_ROW / 2 + 4.5, kx - lr.x - 100, 0x1d1d1d, 1);
        char lb[64];
        keys_label(m->key, m->mods, lb, sizeof(lb));
        if (j >= 0) {
            MenuCmd *o = keys_at(j);
            char cl[64], msg2[200];
            keys_label(o->key, o->mods, cl, sizeof(cl));
            snprintf(msg2, sizeof(msg2), "⚠ same as “%s”", o->title);
            double cx2 = lr.x + 84 + tw + 14, cw3 = ui_text_width(FONT_SMALL_BOLD, msg2);
            if (cx2 + cw3 + 8 + kw * 0.8 < kx - 8) {
                text(c, FONT_SMALL_BOLD, msg2, cx2, ry + OV_ROW / 2 + 4, 0xc0392b, 1);
                key_btn(c, rect(cx2 + cw3 + 8, ry + 4, kw * 0.8, OV_ROW - 8), cl, G.key_rec == j, 1, j);
            }
        } else if (sys) text_trunc(c, FONT_SMALL_BOLD, sys, lr.x + 84 + tw + 14, ry + OV_ROW / 2 + 4, kx - (lr.x + 84 + tw + 28), 0xc0392b, 1);
        key_btn(c, rect(kx, ry + 4, kw, OV_ROW - 8), lb, G.key_rec == idx, j >= 0 || sys, idx);
        if (keys_modified(idx)) {
            PRect dr = rect(kx + kw + 8, ry + 5, 58, OV_ROW - 10);
            text(c, FONT_SMALL, "Default", dr.x + 6, ry + OV_ROW / 2 + 4, 0x2f66d2, 1);
            hot_add(dr, HOT_KEYRESET, idx, 1);
        }
    }
    CGContextRestoreGState(c);
    CGContextAddRect(c, CGRectMake(lr.x + 0.5, lr.y + 0.5, lr.w - 1, lr.h - 1));
    strokec(c, 0xa0a0a0, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    text_trunc(c, FONT_SMALL, G.key_rec >= 0 ? "Press the new keys now — Command, Control or Option with a key, or F1–F12 · Delete removes the shortcut · Escape cancels"
                                             : "Click a shortcut (or select a row and press Return), then press the new keys. Conflicts are red: change either one right there.",
               x0 + 18, y0 + H - 44, W - 260, 0x6b6b6b, 1);
    small_button(c, rect(x0 + W - 14 - 86, y0 + H - 40, 86, 26), "Done", HOT_SETBTN, 1);
    small_button(c, rect(x0 + W - 14 - 86 - 10 - 96, y0 + H - 40, 96, 26), "Reset All", HOT_SETBTN, 0);
    CGContextRestoreGState(c);
    CGContextAddPath(c, pp);
    strokec(c, 0x6e6e6e, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
}
static void draw_overlay(CGContextRef c) {
    if (G.ov == OV_GITCOMMIT) G.r_ov = G.r_ov_list = rect(0, 0, 0, 0);
    if (!G.ov || G.ov == OV_GITCOMMIT) return;
    if (G.ov == OV_RUNCFG) { draw_cfg_dialog(c); return; }
    if (G.ov == OV_SETTINGS) { draw_settings(c); return; }
    const SearchHit *sh = NULL;
    int nsh = G.ov == OV_PSEARCH && !strcmp(search_query(), G.ov_text) ? search_results(&sh) : 0;
    if (G.ov == OV_PSEARCH) G.ov_nres = PAP_MIN(nsh, 20000);
    double w = PAP_MIN(G.ov == OV_TOOLS ? 980.0 : 620.0, G.r_main.w - 40);
    double x = G.r_main.x + (G.r_main.w - w) / 2 + G.ov_dx;
    double y = G.r_main.y + (G.r_tabs.h ? G.r_tabs.h : 0) + 6 + G.ov_dy;
    x = PAP_CLAMP(x, 4.0, PAP_MAX(4.0, G.w - w - 4));
    y = PAP_CLAMP(y, 4.0, PAP_MAX(4.0, G.h - 80));
    int listy = G.ov == OV_FILE || G.ov == OV_REFS || G.ov == OV_TOOLS || G.ov == OV_SYMBOL || G.ov == OV_LANG || G.ov == OV_BPLIST || G.ov == OV_PSEARCH;
    int rows = listy ? (int)PAP_MIN(G.ov == OV_TOOLS ? 16 : 14, G.ov_nres) : 0;
    double hint_h = G.ov == OV_TOOLS ? 30 : listy ? (G.ov_nres ? 0 : 30) : 30;
    double hh = 44 + rows * OV_ROW + hint_h;
    PRect pr = rect(x, y, w, hh);
    G.r_ov = pr;
    G.r_ov_list = rect(x, y + 44, w, rows * OV_ROW);
    CGContextSaveGState(c);
    static CGColorRef ovsh;
    if (!ovsh) ovsh = CGColorCreateGenericRGB(0, 0, 0, 0.45);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 6), 18, ovsh);
    CGPathRef p = rrect(pr, 7);
    CGContextAddPath(c, p);
    fillc(c, 0xfafafa, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    PRect bar = rect(x, y, w, 44);
    vgrad(c, bar, GR2(0xd9dee4, 0xb3bcc7));
    hline(c, x, x + w, y + 43, 0x828c99, 1);
    hline(c, x, x + w, y + 1, 0xeef1f4, 1);
    PRect fr = rect(x + 10, y + 8, w - 20, 28);
    CGPathRef fp = rrect(fr, 14);
    CGContextAddPath(c, fp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextSaveGState(c);
    CGContextAddPath(c, fp);
    CGContextClip(c);
    hline(c, fr.x, fr.x + fr.w, fr.y, 0x9da6b1, 0.7);
    hline(c, fr.x, fr.x + fr.w, fr.y + 1, 0xd3d8de, 0.6);
    CGContextRestoreGState(c);
    CGContextAddPath(c, fp);
    strokec(c, 0x8c96a2, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(fp);
    const char *ph = G.ov == OV_BPLIST ? "Breakpoints — filter by file · ⏎ go to · Tab enable/disable · ⌫ remove"
                   : G.ov == OV_EVAL ? "Evaluate Expression — result goes to the LLDB tab"
                   : G.ov == OV_SETVAL ? "Set Value — new value for the variable"
                   : G.ov == OV_FILE ? "Go to File — type part of a file name"
                   : G.ov == OV_LINE ? "Go to Line — line or line:column"
                   : G.ov == OV_FIND ? (app_doc() && app_doc()->tool == 1 ? "Toolkit — a number, \"text\" or bytes" : app_doc() && app_doc()->tool ? "Find — shows only the rows that match" : "Find in document")
                   : G.ov == OV_ARRAY ? "View as Array — number of elements"
                   : G.ov == OV_WATCH ? "Add Watch — any expression, or “ptr, N” for an array"
                   : G.ov == OV_MEMORY ? "View Memory — variable, pointer or 0x address"
                   : G.ov == OV_TOOLS ? "Language Tools — filter by language or tool"
                   : G.ov == OV_SYMBOL ? "Go to Symbol — functions, classes, structs in this file"
                   : G.ov == OV_REFS ? "Type to filter the places · ⏎ goes there"
                   : G.ov == OV_NEWFILE ? "New File — name, e.g. main.c"
                   : G.ov == OV_NEWDIR ? "New Folder — name"
                   : G.ov == OV_FRENAME ? "Rename — new name"
                   : G.ov == OV_MEMSET ? "Change Memory — bytes like 2a 00 ff, or one number for the selected cell"
                   : G.ov == OV_MEMFIND ? "Find in Memory — bytes 2a 00 ff, text \"hello\", or a number 42 · 0x2A · -1 · 2.5"
                   : G.ov == OV_MEMMARK ? "Bookmark — a name for this address (type it in Go to later)"
                   : G.ov == OV_PFILTER ? "Filter Problems — text in the message, the file name or the warning flag"
                   : G.ov == OV_LANG ? "Language — ⏎ this file · ⇧⏎ every file with this extension"
                   : G.ov == OV_PSEARCH ? "Find in Project — text in every file of the folder, or /regular expression/"
                   : G.ov == OV_REPLACE ? "Replace All — replacement text"
                   : G.ov == OV_RENAME ? "Rename — the new name"
                   : G.ov == OV_GITASK ? git_ask_text(0)
                   : G.ov == OV_GITBRANCH ? "New Branch — name"
                   : "Breakpoint condition — e.g. i == 7 · log: value is {x} · hit: 10";
    int ic = IC_SEARCH;
    draw_icon(c, ic, fr.x + 16, fr.y + 14, 13, 0x7d8794, 1);
    double tx = fr.x + 32;
    if (G.ov_len) {
        double nat = ui_text_width(FONT_UI, G.ov_text), cnw = 0;
        char cnt[64] = "";
        if (G.ov == OV_FIND) app_find_status(cnt, sizeof(cnt));
        if (cnt[0]) cnw = ui_text_width(FONT_SMALL_BOLD, cnt) + 16;
        if (G.ov_all) frect(c, rect(tx - 1, fr.y + 5, PAP_MIN(nat, fr.w - 44 - cnw) + 2, 18), 0xb5d5ff, 1);
        double tw = text_trunc(c, FONT_UI, G.ov_text, tx, fr.y + 18.5, fr.w - 44 - cnw, 0x1d1d1d, 1);
        if (!G.ov_all) frect(c, rect(tx + tw + 1, fr.y + 6, 2, 16), 0x3a73e6, 1);
        if (cnt[0]) text(c, FONT_SMALL_BOLD, cnt, fr.x + fr.w - cnw - 4, fr.y + 18, strncmp(cnt, "No", 2) ? 0x2f66d2 : 0xc0392b, 1);
    } else {
        frect(c, rect(tx, fr.y + 6, 2, 16), 0x3a73e6, 1);
        text_trunc(c, FONT_UI, ph, tx + 4, fr.y + 18.5, fr.w - 48, 0xa3a3a3, 1);
    }
    if (G.ov == OV_TOOLS) {
        const ToolRow *tr;
        int nt = tools_rows(&tr);
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        double cw4 = (w - 200) / 3;
        for (int i = (int)(G.ov_sy / OV_ROW); nt > 0 && i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            const ToolRow *r = &tr[G.ov_res[i]];
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            text_trunc(c, FONT_UI_BOLD, lang_label(r->lang), x + 14, ry + 19.5, 170, sel ? 0xffffff : 0x1d1d1d, 1);
            const char *names[3] = { r->run, r->dbg, r->lsp };
            const char *paths[3] = { r->run_path, r->dbg_path, r->lsp_path };
            const char *heads[3] = { "run", "debug", "lsp" };
            for (int k = 0; k < 3; k++) {
                double cx = x + 190 + k * cw4;
                if (!names[k][0]) { text(c, FONT_SMALL, "—", cx, ry + 19, sel ? 0xdbe8ff : 0xb0b0b0, 1); continue; }
                int okk = paths[k][0] != 0;
                fillc(c, okk ? 0x3fae1a : 0xe0453a, 1);
                CGContextFillEllipseInRect(c, CGRectMake(cx, ry + 10, 9, 9));
                char lbl[160];
                snprintf(lbl, sizeof(lbl), "%s %s", heads[k], names[k]);
                text_trunc(c, FONT_SMALL, lbl, cx + 14, ry + 19, cw4 - 20, sel ? 0xffffff : (okk ? 0x2d2d2d : 0xb3261e), 1);
            }
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (G.ov == OV_PSEARCH && G.ov_len) {
        char st[160];
        int files = 0;
        double ms = 0;
        search_stats(&files, &ms);
        if (search_busy()) snprintf(st, sizeof(st), "searching…");
        else if (!strcmp(search_query(), G.ov_text)) snprintf(st, sizeof(st), "%d match%s · %d files · %.0f ms", nsh, nsh == 1 ? "" : "es", files, ms);
        else snprintf(st, sizeof(st), "%s", G.ov_len < 2 ? "type 2 or more characters" : "Return searches");
        double sw2 = ui_text_width(FONT_SMALL, st);
        text(c, FONT_SMALL, st, x + w - 22 - sw2, y + 26, 0x8a94a6, 1);
    }
    if (G.ov == OV_PSEARCH && nsh) {
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            const char *pth = search_path(sh[i].file), *base = strrchr(pth, '/');
            char loc[300];
            snprintf(loc, sizeof(loc), "%s:%d", base ? base + 1 : pth, sh[i].line + 1);
            double lw = text_trunc(c, FONT_UI_BOLD, loc, x + 14, ry + 19.5, 200, sel ? 0xffffff : 0x1d1d1d, 1);
            double px = x + PAP_MAX(lw + 28, 150.0);
            int pn = (int)strlen(sh[i].preview);
            int64_t pc = cols_in(sh[i].preview, (size_t)PAP_MIN(sh[i].pcol, pn), 0), pe = cols_in(sh[i].preview, (size_t)PAP_MIN(sh[i].pcol + sh[i].len, pn), 0);
            frect(c, rect(px + pc * G.cw - 1, ry + 6, (pe - pc) * G.cw + 2, OV_ROW - 12), sel ? 0x0d4fb8 : 0xffe58a, 1);
            mono_draw(c, FONT_MONO, px, ry + 19.5, sh[i].preview, pn, NULL, sel ? 0xffffff : 0x3a3a3a, 0, (int64_t)((x + w - px - 10) / G.cw), G.cw);
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (G.ov == OV_BPLIST) {
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            char where[300], code[200];
            const char *cond;
            int off;
            if (!app_bplist_row(i, where, sizeof(where), code, sizeof(code), &cond, &off)) continue;
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            CGRect dr = CGRectMake(x + 14, ry + OV_ROW / 2 - 5, 10, 10);
            uint32_t dc = sel ? 0xffffff : cond ? 0xe08a1e : 0xe0453a;
            if (off) { CGContextSetLineWidth(c, 1.5); strokec(c, dc, 1); CGContextStrokeEllipseInRect(c, CGRectInset(dr, 0.75, 0.75)); }
            else { fillc(c, dc, 1); CGContextFillEllipseInRect(c, dr); }
            double ww = text_trunc(c, FONT_UI_BOLD, where, x + 34, ry + 19.5, 220, sel ? 0xffffff : off ? 0x9a9a9a : 0x1d1d1d, 1);
            double cx2 = x + 34 + PAP_MAX(ww, 150.0) + 14;
            text_trunc(c, FONT_MONO, code, cx2, ry + 19.5, w - (cx2 - x) - (cond ? 190 : 14), sel ? 0xdbe8ff : 0x6b6b6b, 1);
            if (cond) text_trunc(c, FONT_SMALL, cond, x + w - 180, ry + 19.5, 170, sel ? 0xffffff : 0xb06a10, 1);
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (G.ov == OV_LANG) {
        Doc *cd = app_doc();
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            const Lang *L = lang_get((int)G.ov_res[i]);
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            if (cd && cd->lang == (int)G.ov_res[i]) text(c, FONT_UI_BOLD, "✓", x + 14, ry + 19.5, sel ? 0xffffff : 0x1366e0, 1);
            double nw = text_trunc(c, FONT_UI_BOLD, L->name ? L->name : L->id, x + 34, ry + 19.5, w * 0.5, sel ? 0xffffff : 0x1d1d1d, 1);
            char meta[256] = "";
            int m = 0;
            for (int k = 0; k < L->nexts && m < 200; k++) m += snprintf(meta + m, sizeof(meta) - (size_t)m, "%s.%s", k ? " " : "", L->exts[k]);
            text_trunc(c, FONT_SMALL, meta, x + 46 + nw, ry + 19.5, w - nw - 70, sel ? 0xdbe8ff : 0x8a8a8a, 1);
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (G.ov == OV_REFS) {
        const RefRow *rr;
        int callers = 0;
        const char *word = "";
        int nr = refs_rows(&rr, &callers, &word);
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            if ((int)G.ov_res[i] >= nr) continue;
            const RefRow *r1 = &rr[G.ov_res[i]];
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            const char *bn = strrchr(r1->path, '/');
            char loc[200];
            snprintf(loc, sizeof(loc), "%s%s%s:%d", callers && r1->name[0] ? r1->name : "", callers && r1->name[0] ? " · " : "", bn ? bn + 1 : r1->path, r1->line + 1);
            double nw = text_trunc(c, FONT_UI_BOLD, loc, x + 14, ry + 19.5, w * 0.42, sel ? 0xffffff : 0x1d1d1d, 1);
            text_trunc(c, FONT_MONO, r1->text, x + 28 + nw, ry + 19.5, w - nw - 44, sel ? 0xdbe8ff : 0x4a5363, 1);
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (G.ov == OV_SYMBOL) {
        const Sym *sy;
        app_symbols(&sy);
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            const Sym *s1 = &sy[G.ov_res[i]];
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            PRect badge = rect(x + 12, ry + 7, 16, 16);
            CGPathRef bp = rrect(badge, 3);
            CGContextAddPath(c, bp);
            uint32_t kc = s1->kind[0] == 'c' || s1->kind[0] == 's' || s1->kind[0] == 'e' || s1->kind[0] == 'i' || s1->kind[0] == 't' ? 0xd47a14 : s1->kind[0] == 'h' ? 0x083fa1 : 0x6c3fb5;
            fillc(c, sel ? 0xffffff : kc, 1);
            CGContextFillPath(c);
            CGPathRelease(bp);
            char letter[2] = { (char)toupper((unsigned char)s1->kind[0]), 0 };
            double lw = ui_text_width(FONT_SMALL_BOLD, letter);
            text(c, FONT_SMALL_BOLD, letter, badge.x + (16 - lw) / 2, ry + 19, sel ? kc : 0xffffff, 1);
            double nw = text_trunc(c, FONT_UI_BOLD, s1->name, x + 38, ry + 19.5, w * 0.6, sel ? 0xffffff : 0x1d1d1d, 1);
            char meta[64];
            snprintf(meta, sizeof(meta), "%s · line %lld", s1->kind, (long long)s1->line + 1);
            text_trunc(c, FONT_SMALL, meta, x + 48 + nw, ry + 19.5, w - nw - 70, sel ? 0xdbe8ff : 0x8a8a8a, 1);
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (G.ov == OV_FILE && G.proj) {
        PRect lr = G.r_ov_list;
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(lr));
        for (int i = (int)(G.ov_sy / OV_ROW); i < G.ov_nres; i++) {
            double ry = lr.y + i * OV_ROW - G.ov_sy;
            if (ry > lr.y + lr.h) break;
            PRect row = rect(x, ry, w, OV_ROW);
            int sel = i == G.ov_sel;
            if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
            else hline(c, x, x + w, ry + OV_ROW - 1, 0xe3e3e3, 1);
            uint32_t idx = G.ov_res[i];
            const char *nm = proj_basename(G.proj, idx);
            const char *rel = proj_rel(G.proj, idx);
            icon_file(c, x + 14, ry + 8, lang_tag(lang_from_name(nm)));
            double nw = text_trunc(c, FONT_UI_BOLD, nm, x + 36, ry + 19.5, w * 0.45, sel ? 0xffffff : 0x1d1d1d, 1);
            text_trunc(c, FONT_SMALL, rel, x + 36 + nw + 10, ry + 19.5, w - nw - 60, sel ? 0xdbe8ff : 0x8a8a8a, 1);
            hot_add(row, HOT_OV_ROW, i, 1);
        }
        CGContextRestoreGState(c);
    }
    if (hint_h > 0) {
        char hint[256];
        if (G.ov == OV_FILE) snprintf(hint, sizeof(hint), "%s", !G.proj ? "Open a folder first (⌘O)" : !proj_ready(G.proj) ? "Still scanning the project…" : "No matching files");
        else if (G.ov == OV_LINE) snprintf(hint, sizeof(hint), "Return to jump · Esc to cancel");
        else if (G.ov == OV_TOOLS) {
            const ToolRow *tr;
            int nt = tools_rows(&tr), miss = 0;
            for (int i = 0; i < nt; i++) miss += (tr[i].run[0] && !tr[i].run_path[0]) || (tr[i].lsp[0] && !tr[i].lsp_path[0]);
            if (nt < 0) snprintf(hint, sizeof(hint), "Checking which tools are installed…");
            else snprintf(hint, sizeof(hint), "%d languages · %d missing something · Return copies the install command · Rosetta Stoned never downloads anything", nt, miss);
        }
        else if (G.ov == OV_SYMBOL) snprintf(hint, sizeof(hint), "No symbols found");
        else if (G.ov == OV_REFS) snprintf(hint, sizeof(hint), "Nothing matches the filter");
        else if (G.ov == OV_PSEARCH) snprintf(hint, sizeof(hint), "Searches all %u files in parallel · results appear as you type", G.proj ? G.proj->nfiles : 0);
        else if (G.ov == OV_REPLACE) snprintf(hint, sizeof(hint), "Replaces every “%s” in this document (one undo step)", G.find);
        else if (G.ov == OV_FIND && app_doc() && app_doc()->tool) snprintf(hint, sizeof(hint), "%s", app_doc()->tool == 1 ? "Every form updates as you type · Return or Esc closes this window" : "Return or Esc closes this window — the rows stay filtered · ✕ Show All on the page shows everything");
        else if (G.ov == OV_FIND) snprintf(hint, sizeof(hint), "Return finds next · ⌘G / ⇧⌘G from the editor · drag to move this window · Esc closes");
        else if (G.ov == OV_ARRAY) snprintf(hint, sizeof(hint), "The variable opens as [0], [1], … in the Debug tree, and stays that way at every stop");
        else if (G.ov == OV_WATCH) snprintf(hint, sizeof(hint), "Watches are re-evaluated every time the program stops");
        else if (G.ov == OV_MEMORY) snprintf(hint, sizeof(hint), "A variable, a pointer, an address such as 0x16fdff488, $sp for the stack, or a bookmark name");
        else if (G.ov == OV_ARRAY && G.va_hint[0]) snprintf(hint, sizeof(hint), "%s", G.va_hint);
        else if (G.ov == OV_MEMFIND) {
            const MemInfo *fmi = app_meminfo();
            if (!G.ov_len) snprintf(hint, sizeof(hint), "Searches the %lld bytes loaded in the Memory tab · numbers use the cell size you picked (1 2 4 8)", (long long)G.mem_len);
            else if (!fmi->patn) snprintf(hint, sizeof(hint), "Not a number, text or byte list");
            else snprintf(hint, sizeof(hint), "%lld match%s for %d byte%s · Return = next · ⇧Return = previous · Esc closes", (long long)fmi->nmatch, fmi->nmatch == 1 ? "" : "es", fmi->patn, fmi->patn == 1 ? "" : "s");
        } else if (G.ov == OV_MEMMARK) snprintf(hint, sizeof(hint), "Bookmark at 0x%llx", (unsigned long long)PAP_MIN(G.mem_sel, G.mem_sel0));
        else if (G.ov == OV_GITASK) snprintf(hint, sizeof(hint), "%s", git_ask_text(1));
        else if (G.ov == OV_GITBRANCH) snprintf(hint, sizeof(hint), G.git_at[0] ? "Starts at commit %s and switches to it" : "Starts at the current commit%s and switches to it", G.git_at);
        else if (G.ov == OV_RENAME)
            snprintf(hint, sizeof(hint), lsp_can_rename(G.rename_doc) ? "“%s” · every reference, in every file, by the language server · ⌥⌫ clears"
                                         : lsp_starting(G.rename_doc) ? "“%s” · the language server is still starting — wait a moment before Return"
                                                                      : "“%s” · no language server: the whole word everywhere in this file · ⌥⌫ clears", G.rename_old);
        else snprintf(hint, sizeof(hint), "Empty = plain breakpoint · condition · log: message (logpoint) · hit: count");
        text_trunc(c, FONT_SMALL, hint, x + 14, y + 44 + rows * OV_ROW + 19, w - 28, 0x7a7a7a, 1);
    }
    CGContextRestoreGState(c);
    CGContextAddPath(c, p);
    strokec(c, 0x6d7682, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
}
static int touches(PRect a, PRect b) {
    return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
void draw_all(CGContextRef c) {
    PRect all = rect(0, 0, G.w, G.h);
    int nd = G.ndirty, full = nd == 0 || G.ov || G.comp_open || G.hover_visible || G.tip_on || G.qf_open || G.sig_open || G.drag == DRAG_REORDER;
    for (int i = 0; i < nd && !full; i++)
        if (G.dirty[i].x <= 0 && G.dirty[i].y <= 0 && G.dirty[i].x + G.dirty[i].w >= G.w && G.dirty[i].y + G.dirty[i].h >= G.h) full = 1;
    if (full) { G.dirty[0] = all; nd = 1; }
    PRect part[PART_FLOAT + 1] = { { 0 } };
    part[PART_EDIT] = pane_full(0); part[PART_EDIT2] = G.npane > 1 ? pane_full(1) : rect(0, 0, 0, 0); part[PART_TABS] = G.r_tabs; part[PART_SIDE] = G.r_side;
    part[PART_PANEL] = G.r_panel; part[PART_TOOL] = G.r_tool; part[PART_STATUS] = G.r_status;
    int redo[PART_FLOAT + 1];
    for (int i = 0; i <= PART_FLOAT; i++) {
        redo[i] = full || i == 0 || i == PART_FLOAT;
        for (int j = 0; j < nd && !redo[i]; j++) redo[i] = touches(part[i], G.dirty[j]);
    }
    int k = 0;
    for (int i = 0; i < G.nhot; i++) if (!redo[G.hot[i].owner]) G.hot[k++] = G.hot[i];
    G.nhot = k;
    k = 0;
    for (int i = 0; i < G.nsb; i++) {
        PRect o = part[G.sb[i].owner], t = G.sb[i].tr;
        if (!redo[G.sb[i].owner] && t.x >= o.x && t.y >= o.y && t.x + t.w <= o.x + o.w + 0.5 && t.y + t.h <= o.y + o.h + 0.5) G.sb[k++] = G.sb[i];
    }
    G.nsb = k;
    trunc_retain(redo);
    CGContextSaveGState(c);
    CGRect clip[8];
    for (int j = 0; j < nd; j++) clip[j] = cgr(G.dirty[j]);
    CGContextClipToRects(c, clip, (size_t)nd);
    CGContextSetTextMatrix(c, CGAffineTransformMakeScale(1, -1));
    CGContextSetShouldSmoothFonts(c, true);
    for (int j = 0; j < nd; j++) frect(c, G.dirty[j], 0xffffff, 1);
    if (redo[PART_EDIT]) { G.hot_owner = PART_EDIT; draw_pane(c, 0); }
    if (redo[PART_EDIT2] && G.npane > 1) { G.hot_owner = PART_EDIT2; draw_pane(c, 1); }
    if (G.npane > 1) {
        PRect b = G.pane[1].hdr;
        if (G.split_stack) hline(c, b.x, b.x + b.w, b.y - 0.5, 0x8a8a8a, 1);
        else vline(c, b.x - 0.5, b.y, G.r_editors.y + G.r_editors.h, 0x8a8a8a, 1);
    }
    if (redo[PART_TOOL]) { G.hot_owner = PART_TOOL; draw_toolbar(c); redo[PART_TABS] = 1; }
    if (redo[PART_TABS]) { G.hot_owner = PART_TABS; draw_tabs(c); }
    if (redo[PART_SIDE]) { G.hot_owner = PART_SIDE; draw_sidebar(c); }
    if (G.r_side.w > 0) vline(c, G.side_right ? G.r_side.x - 1 : G.r_side.w, G.r_side.y, G.r_side.y + G.r_side.h, 0x7c8796, 1);
    if (G.panel_right && G.r_panel.w > 0) vline(c, G.r_panel.x - 1, G.r_panel.y, G.r_panel.y + G.r_panel.h, 0x7c8796, 1);
    if (redo[PART_PANEL]) { G.hot_owner = PART_PANEL; draw_panel(c); }
    if (redo[PART_STATUS]) { G.hot_owner = PART_STATUS; draw_status(c); }
    if (G.drag == DRAG_REORDER) draw_reorder_mark(c);
    xsel_draw(c);
    G.hot_owner = PART_FLOAT;
    draw_completion(c);
    draw_quickfix(c);
    draw_signature(c);
    trunc_mute(1);
    if (G.hover_visible && G.hover_text[0] && !G.ov && !draw_hover_mem(c)) {
        G.hover_r = rect(0, 0, 0, 0);
        const char *ln[4];
        int nl = 0, ll[4];
        double w = 0;
        for (const char *p = G.hover_text; *p && nl < 4;) {
            const char *e = strchr(p, '\n');
            ll[nl] = e ? (int)(e - p) : (int)strlen(p);
            ln[nl] = p;
            char tmp[1024];
            snprintf(tmp, sizeof(tmp), "%.*s", ll[nl], p);
            w = PAP_MAX(w, ui_text_width(nl ? FONT_SMALL : FONT_MONO, tmp) + 24);
            nl++;
            p = e ? e + 1 : p + ll[nl - 1];
        }
        w = PAP_MIN(w, G.w - 40);
        double x = PAP_MIN(G.hover_x + 10, G.w - w - 10), y = G.hover_y + 18, hh = 26 + (nl - 1) * 17;
        if (y + hh > G.h - 8) y = G.hover_y - hh - 6;
        PRect pr = rect(x, y, w, hh);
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
        mono_draw(c, FONT_MONO, x + 12, y + 17, ln[0], ll[0], NULL, 0xffffff, 0, (int64_t)((w - 24) / G.cw), G.cw);
        for (int i = 1; i < nl; i++) {
            char tmp[1024];
            snprintf(tmp, sizeof(tmp), "%.*s", ll[i], ln[i]);
            text_trunc(c, FONT_SMALL, tmp, x + 12, y + 17 + i * 17, w - 24, 0xc5d0e0, 1);
        }
    }
    trunc_mute(0);
    draw_overlay(c);
    if (G.ov && G.r_ov_list.h > 0) sbar(c, G.r_ov_list, G.ov_nres * OV_ROW, &G.ov_sy);
    if (G.tip_on && G.tip_text[0] && !G.hover_visible) draw_tip(c);
    CGContextRestoreGState(c);
    G.ndirty = 0;
}
