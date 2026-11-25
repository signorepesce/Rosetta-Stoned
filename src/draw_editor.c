#include "ui.h"
static char LB[LINE_CAP];
static uint8_t LC[LINE_CAP];
static int lex_state_before(Doc *d, uint64_t top) {
    if (d->lang == LANG_NONE || top == 0) return 0;
    uint64_t from = top > 400 ? top - 400 : 0;
    int st = 0;
    uint64_t budget = 256 * 1024;
    char buf[4096];
    for (uint64_t L = from; L < top; L++) {
        uint64_t ls = doc_line_start(d, L), le = doc_line_end(d, L);
        uint64_t n = doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)sizeof(buf)), buf);
        st = lex_line(d->lang, buf, (int)n, NULL, st);
        if (n >= budget) break;
        budget -= n;
    }
    return st;
}
static void draw_editor(CGContextRef c) {
    PRect R = G.r_edit;
    if (R.h <= 0 || R.w <= 0) return;
    Doc *d = app_doc();
    if (!d) { draw_empty(c, R); return; }
    if (d->tool) { if (d->tool == 1) draw_toolkit(c, d, R); else if (d->tool == 5) draw_diff(c, R); else if (d->tool == 6) cmap_draw(c, R); else draw_ref(c, d, R); return; }
    app_issues_begin(d);
    uint64_t nlines = doc_line_count(d);
    int64_t top = (int64_t)(d->sy / G.lh);
    double yoff = -(d->sy - (double)top * G.lh);
    int vis = (int)(R.h / G.lh) + 2;
    int seg = 0;
    uint64_t L = (uint64_t)app_row_to_lineseg(d, top, &seg);
    int state = lex_state_before(d, L);
    uint64_t ba = 0, bb = 0;
    int bok = app_bracket_pair(d, &ba, &bb);
    uint64_t prevL = UINT64_MAX;
    uint64_t a = PAP_MIN(d->cur, d->anchor), b = PAP_MAX(d->cur, d->anchor);
    uint64_t curL = doc_line_of(d, d->cur);
    int dbgL = app_debug_line_for(d);
    const Diag *dg = NULL;
    int ndg = lsp_diags(d, &dg);
    double tx = G.r_text.x, cw = G.cw;
    int64_t col0 = (int64_t)(d->sx / cw);
    double x0 = tx - (d->sx - (double)col0 * cw);
    int64_t ncols = (int64_t)(G.r_text.w / cw) + 2;
    int64_t maxcols = 0;
    int focused = G.focus == FOCUS_EDITOR && !G.ov && !G.pane_inactive;
    uint64_t fa = 0, fb = 0;
    int fhl = app_find_hl(d, &fa, &fb);
    size_t fl = fhl == 2 ? strlen(G.find) : 0;
    int wrapping = d->wrap && d->wrap_cols;
    uint64_t spa[32], spb[32];
    int spact[32];
    int nsp = app_snippet_stops(d, spa, spb, spact, 32);
    static int BRK[LINE_CAP + 2];
    int nseg = 1, ind = 0, n = 0, loaded = 0, curseg = -1;
    uint64_t ls = 0, le = 0;
    int64_t lc = 0;
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(G.r_gutter.x + G.r_gutter.w, R.y, R.x + R.w - G.r_gutter.x - G.r_gutter.w, R.h));
    for (int i = 0; i < vis; i++) {
        if (loaded && seg >= nseg) {
            int64_t fi = d->nfold ? app_fold_at(d, (int64_t)L) : -1;
            L = fi >= 0 ? (uint64_t)d->fe[fi] + 1 : L + 1;
            seg = 0;
            loaded = 0;
        }
        if (L >= nlines) break;
        if (!loaded) {
            ls = doc_line_start(d, L);
            le = doc_line_end(d, L);
            n = (int)doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)LINE_CAP), LB);
            if (prevL != UINT64_MAX && L != prevL + 1) state = 0;
            prevL = L;
            state = lex_line(d->lang, LB, n, LC, state);
            nseg = wrapping && wrap_extra(d, (int64_t)L) ? wrap_breaks(LB, n, d->wrap_cols, BRK, LINE_CAP + 2, &ind) : 1;
            if (nseg == 1) { BRK[0] = 0; BRK[1] = n; ind = 0; }
            if (seg >= nseg) seg = nseg - 1;
            lc = cols_in(LB, (size_t)n, 0);
            if (lc > maxcols) maxcols = lc;
            curseg = -1;
            if (L == curL) {
                int rel = (int)PAP_MIN(d->cur - ls, (uint64_t)n);
                curseg = 0;
                while (curseg + 1 < nseg && BRK[curseg + 1] <= rel) curseg++;
            }
            loaded = 1;
        }
        int sb = BRK[seg], se = BRK[seg + 1], first = seg == 0, lastseg = seg + 1 == nseg;
        uint64_t ra = ls + (uint64_t)sb, rb = lastseg ? le : ls + (uint64_t)se;
        int64_t C0 = col0;
        double X0 = x0;
        if (nseg > 1) { C0 = cols_in(LB, (size_t)sb, 0); X0 = tx + (first ? 0 : ind) * cw; }
        #define CX(col) (X0 + (double)((col) - C0) * cw)
        #define IN_ROW(off) ((off) >= ra && ((off) < rb || (lastseg && (off) == rb)))
        double y = R.y + yoff + i * G.lh;
        double base = y + G.asc + (G.lh - G.asc - G.desc) / 2;
        PRect lr = rect(G.r_gutter.x + G.r_gutter.w, y, R.x + R.w - G.r_gutter.x - G.r_gutter.w, G.lh);
        uint32_t tbar = 0, tbg = 0;
        int tint = app_line_tint(d, (int64_t)L, &tbar, &tbg);
        int cvl = cov_line(d, (int64_t)L);
        if ((int64_t)L == dbgL) frect(c, lr, 0xdcf2cf, 1);
        else if (tint == 2) frect(c, lr, tbg, 1);
        else if (!cvl && first) frect(c, lr, 0xfdecea, 1);
        else if (L == curL && a == b) frect(c, lr, 0xedf3fc, 1);
        if (tint) frect(c, rect(lr.x, y, 3, G.lh), tbar, 1);
        if (fhl == 2 && fl > 0) {
            for (int o = sb; o + (int)fl <= (lastseg ? n : se + (int)fl - 1) && o + (int)fl <= n; o++) {
                if (memcmp(LB + o, G.find, fl)) continue;
                int64_t c0 = cols_in(LB, (size_t)o, 0), c1 = cols_in(LB, (size_t)o + fl, 0);
                frect(c, rect(CX(c0), y + 1, CX(c1) - CX(c0), G.lh - 2), 0xffe7c7, 1);
                o += (int)fl - 1;
            }
        }
        if (a < b && (lastseg ? a <= rb : a < rb) && b > ra) {
            uint64_t s0 = PAP_MAX(a, ra), s1 = PAP_MIN(b, rb);
            int64_t c0 = cols_in(LB, (size_t)PAP_MIN(s0 - ls, (uint64_t)n), 0);
            int64_t c1 = cols_in(LB, (size_t)PAP_MIN(s1 - ls, (uint64_t)n), 0);
            if (lastseg && b > le) c1++;
            frect(c, rect(CX(c0), y, CX(c1) - CX(c0), G.lh), fhl && a == fa && b == fb ? 0xffc983 : focused ? 0xb5d5ff : 0xd4d4d4, 1);
        }
        for (int q = 0; q < d->nx; q++) {
            uint64_t xa = PAP_MIN(d->xc[q], d->xa[q]), xb = PAP_MAX(d->xc[q], d->xa[q]);
            if (xa < xb && (lastseg ? xa <= rb : xa < rb) && xb > ra) {
                uint64_t s0 = PAP_MAX(xa, ra), s1 = PAP_MIN(xb, rb);
                int64_t c0 = cols_in(LB, (size_t)PAP_MIN(s0 - ls, (uint64_t)n), 0);
                int64_t c1 = cols_in(LB, (size_t)PAP_MIN(s1 - ls, (uint64_t)n), 0);
                if (lastseg && xb > le) c1++;
                frect(c, rect(CX(c0), y, (double)(c1 - c0) * cw, G.lh), 0xb5d5ff, 1);
            }
            if (IN_ROW(d->xc[q])) {
                int64_t cc = cols_in(LB, (size_t)PAP_MIN(d->xc[q] - ls, (uint64_t)n), 0);
                frect(c, rect(CX(cc) - 1, y + 1, 2, G.lh - 2), focused ? 0x3a73e6 : 0xa0a0a0, 1);
            }
        }
        for (int q = 0; q < ndg; q++) {
            if (dg[q].line != (int)L) continue;
            int c0b = PAP_MIN(dg[q].col, n), c1b = dg[q].eline > dg[q].line ? n : PAP_MIN(dg[q].ecol, n);
            if (c1b <= c0b) c1b = c0b + 1;
            int r0 = PAP_MAX(c0b, sb), r1 = lastseg ? c1b : PAP_MIN(c1b, se);
            if (r1 <= r0 && !(lastseg && c0b >= n && first)) continue;
            int64_t sc0 = cols_in(LB, (size_t)PAP_MIN(r0, n), 0), sc1 = cols_in(LB, (size_t)PAP_MIN(r1, n), 0);
            if (sc1 <= sc0) sc1 = sc0 + 1;
            double ux0 = CX(sc0), ux1 = CX(sc1);
            uint32_t col = dg[q].severity == 1 ? 0xe0453a : dg[q].severity == 2 ? 0xd99a00 : 0x4a86e8;
            strokec(c, col, 0.95);
            CGContextSetLineWidth(c, 1.1);
            double uy = base + 2.5;
            CGContextMoveToPoint(c, ux0, uy);
            for (double ux = ux0; ux < ux1; ux += 2) CGContextAddLineToPoint(c, PAP_MIN(ux + 2, ux1), uy + (((int)((ux - ux0) / 2)) & 1 ? -1.5 : 1.5));
            CGContextStrokePath(c);
        }
        if (bok) {
            uint64_t bpos[2] = { ba, bb };
            for (int q = 0; q < 2; q++) {
                if (bpos[q] < ra || bpos[q] >= ls + (uint64_t)n || (!lastseg && bpos[q] >= rb)) continue;
                int64_t bc = cols_in(LB, (size_t)(bpos[q] - ls), 0);
                PRect br = rect(CX(bc) - 0.5, y + 1, cw + 1, G.lh - 2);
                CGPathRef bpp = rrect(br, 2.5);
                CGContextAddPath(c, bpp);
                fillc(c, 0xd5deec, 1);
                CGContextFillPath(c);
                CGContextAddPath(c, bpp);
                strokec(c, 0x9aaccc, 1);
                CGContextSetLineWidth(c, 1);
                CGContextStrokePath(c);
                CGPathRelease(bpp);
            }
        }
        if ((int64_t)L == dbgL && G.dbg_col >= sb && G.dbg_col < (lastseg ? n : se)) {
            int64_t dc = cols_in(LB, (size_t)G.dbg_col, 0);
            CGPathRef bp = rrect(rect(CX(dc) - 1, y + 1, cw + 2, G.lh - 2), 3);
            CGContextAddPath(c, bp);
            fillc(c, 0x7cc95b, 0.55);
            CGContextFillPath(c);
            CGPathRelease(bp);
        }
        for (int q = 0; q < nsp; q++) {
            if (spact[q] || spb[q] < ra || spa[q] > rb || (!lastseg && spa[q] >= rb)) continue;
            uint64_t s0 = PAP_MAX(spa[q], ra), s1 = PAP_MIN(spb[q], rb);
            int64_t c0 = cols_in(LB, (size_t)PAP_MIN(s0 - ls, (uint64_t)n), 0), c1 = cols_in(LB, (size_t)PAP_MIN(s1 - ls, (uint64_t)n), 0);
            if (c1 <= c0) { frect(c, rect(CX(c0) - 0.5, y + 3, 1, G.lh - 6), 0x8fa3c4, 1); continue; }
            CGPathRef sp = rrect(rect(CX(c0) - 1, y + 1.5, (double)(c1 - c0) * cw + 2, G.lh - 3), 3);
            CGContextAddPath(c, sp);
            fillc(c, 0xeef3fb, 1);
            CGContextFillPath(c);
            CGContextAddPath(c, sp);
            strokec(c, 0x8fa3c4, 1);
            CGContextSetLineWidth(c, 1);
            CGContextStrokePath(c);
            CGPathRelease(sp);
        }
        mono_draw(c, FONT_MONO, X0, base, LB, lastseg ? n : se, LC, 0, C0, ncols, cw);
        int64_t fi = lastseg && d->nfold ? app_fold_at(d, (int64_t)L) : -1;
        if (fi >= 0) {
            char lbl[48];
            snprintf(lbl, sizeof(lbl), "⋯ %lld lines", (long long)(d->fe[fi] - d->fs[fi]));
            double pw = ui_text_width(FONT_SMALL_BOLD, lbl) + 16;
            PRect pr = rect(CX(lc + 1), y + 2, pw, G.lh - 4);
            CGPathRef fp = rrect(pr, (G.lh - 4) / 2);
            vgrad_path(c, fp, pr, GR2(0xf1f4f8, 0xdde3ea));
            CGContextAddPath(c, fp);
            strokec(c, 0xa5b0bf, 1);
            CGContextStrokePath(c);
            CGPathRelease(fp);
            text(c, FONT_SMALL_BOLD, lbl, pr.x + 8, base - 1, 0x5a6478, 1);
            hot_add(pr, HOT_FOLD, (int)fi, 1);
        }
        double tail = CX(lc + 3);
        if (lastseg && dbgL >= 0 && dap_active() && (int64_t)L <= dbgL && (int64_t)L + 60 >= dbgL) {
            double ix = tail;
            const char *seen[6];
            int nseen = 0;
            for (int u = 0; u < n && nseen < 5; u++) {
                unsigned char ch = (unsigned char)LB[u];
                if (!(isalpha(ch) || ch == '_') || (u && (isalnum((unsigned char)LB[u - 1]) || LB[u - 1] == '_'))) continue;
                int j = u;
                while (j < n && (isalnum((unsigned char)LB[j]) || LB[j] == '_')) j++;
                if (LC[u] == TK_TEXT || LC[u] == TK_CONST) {
                    int changed = 0;
                    const char *val = dap_local(LB + u, j - u, &changed);
                    int dup = 0;
                    for (int q = 0; q < nseen; q++) if (seen[q] == val) dup = 1;
                    if (val && !dup) {
                        char item[160];
                        snprintf(item, sizeof(item), "%.*s = %.60s", j - u, LB + u, val);
                        double w = text_trunc(c, FONT_SMALL, item, ix, base - 1, 340, changed ? 0xc86a00 : 0x8a8f9a, 1);
                        ix += w + 14;
                        seen[nseen++] = val;
                    }
                }
                u = j - 1;
            }
            if ((int64_t)L == dbgL && G.crash[0] && run_state() == RS_PAUSED) {
                char cr[300];
                snprintf(cr, sizeof(cr), "⚡ %s", G.crash);
                double pw = PAP_MIN(ui_text_width(FONT_SMALL_BOLD, cr) + 18, 560.0);
                PRect pr = rect(ix, y + 1, pw, G.lh - 2);
                CGPathRef fp = rrect(pr, (G.lh - 2) / 2);
                vgrad_path(c, fp, pr, GR2(0xf0605a, 0xc92b24));
                CGPathRelease(fp);
                text_trunc(c, FONT_SMALL_BOLD, cr, pr.x + 9, base - 1, pw - 16, 0xffffff, 1);
                ix += pw + 10;
            }
            tail = ix;
        }
        const char *imsg = NULL;
        int isev = lastseg ? app_line_issue((int64_t)L, &imsg) : 0;
        double iav = G.r_text.x + G.r_text.w - 12 - tail;
        if (isev && imsg && iav > 90) {
            char it[400];
            snprintf(it, sizeof(it), "%s %s", isev == 1 ? "✕" : "⚠", imsg);
            double tw = PAP_MIN(ui_text_width(FONT_SMALL, it) + 18, iav);
            PRect pr = rect(tail, y + 2, tw, G.lh - 4);
            CGPathRef ip = rrect(pr, 4);
            CGContextAddPath(c, ip);
            fillc(c, isev == 1 ? 0xfdeceb : 0xfff5df, 1);
            CGContextFillPath(c);
            CGContextAddPath(c, ip);
            strokec(c, isev == 1 ? 0xe8aaa4 : 0xe7c98a, 1);
            CGContextSetLineWidth(c, 1);
            CGContextStrokePath(c);
            CGPathRelease(ip);
            text_trunc(c, FONT_SMALL, it, pr.x + 8, base - 1, tw - 14, isev == 1 ? 0xb3261e : 0x8a5a00, 1);
            hot_add(pr, HOT_QF_PILL, (int)L, 1);
        }
        if (L == curL && curseg == seg) {
            int64_t cc = d->cur - ls <= (uint64_t)n ? cols_in(LB, (size_t)(d->cur - ls), 0) : lc;
            double cx = CX(cc);
            if (G.marked[0]) {
                int mn = (int)strlen(G.marked);
                int64_t mc = cols_in(G.marked, (size_t)mn, 0);
                frect(c, rect(cx, y, mc * cw, G.lh), 0xffffff, 1);
                mono_draw(c, FONT_MONO, cx, base, G.marked, mn, NULL, 0x000000, 0, mc + 1, cw);
                frect(c, rect(cx, y + G.lh - 2, mc * cw, 1.5), 0x3a73e6, 1);
                cx += mc * cw;
            }
            frect(c, rect(cx - 1, y + 1, 2, G.lh - 2), focused ? 0x3a73e6 : 0xa0a0a0, 1);
        }
        #undef CX
        #undef IN_ROW
        seg++;
    }
    CGContextRestoreGState(c);
    G.max_sx = wrapping ? 0 : PAP_MAX(0.0, (double)maxcols * cw - G.r_text.w + cw * 8);
    if (!wrapping && d->sx > G.max_sx) G.max_sx = d->sx;
    PRect g = G.r_gutter;
    frect(c, g, 0xf1f1f1, 1);
    vline(c, g.x + g.w - 2, g.y, g.y + g.h, 0xfafafa, 1);
    vline(c, g.x + g.w - 1, g.y, g.y + g.h, 0xcfcfcf, 1);
    const GitMark *gm = NULL;
    int ngm = git_marks(d->path, &gm), gnd = 1;
    for (uint64_t q = nlines; q >= 10; q /= 10) gnd++;
    int compact = g.w < PAP_MAX(3, gnd) * GCW + 34;
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(g));
    seg = 0;
    L = (uint64_t)app_row_to_lineseg(d, top, &seg);
    for (int i = 0; i < vis; i++, seg++) {
        if (seg > (wrapping ? wrap_extra(d, (int64_t)L) : 0)) {
            int64_t fi = d->nfold ? app_fold_at(d, (int64_t)L) : -1;
            L = fi >= 0 ? (uint64_t)d->fe[fi] + 1 : L + 1;
            seg = 0;
        }
        if (L >= nlines) break;
        double y = R.y + yoff + i * G.lh;
        double base = y + G.asc + (G.lh - G.asc - G.desc) / 2;
        if (ngm) {
            int lo = 0, hi = ngm - 1, hit = -1;
            while (lo <= hi) { int mid = (lo + hi) / 2; if (gm[mid].line == (int)L) { hit = mid; break; } if (gm[mid].line < (int)L) lo = mid + 1; else hi = mid - 1; }
            if (hit >= 0) {
                char k = gm[hit].kind;
                if (k == 'd') {
                    fillc(c, 0xf2a65a, 1);
                    double ty = y + G.lh;
                    CGContextMoveToPoint(c, g.x + g.w - 6, ty - 4); CGContextAddLineToPoint(c, g.x + g.w - 1, ty); CGContextAddLineToPoint(c, g.x + g.w - 6, ty + 4);
                    CGContextClosePath(c);
                    CGContextFillPath(c);
                } else {
                    frect(c, rect(g.x, y, g.w - 2, G.lh), 0xffe9cc, 1);
                }
            }
        }
        int cvg = cov_line(d, (int64_t)L);
        if (cvg >= 0) frect(c, rect(g.x + g.w - 8, y, 3, G.lh), cvg ? 0x3fae1a : 0xe0453a, cvg ? 0.6 : 0.9);
        if (seg) {
            mono_draw(c, FONT_GUTTER, g.x + g.w - 10 - GCW, base, "\xe2\x86\xb3", 3, NULL, 0xc4c4c4, 0, 2, GCW);
            continue;
        }
        int bp = bp_has(d, (int64_t)L);
        if (!compact && d->nfold && app_fold_at(d, (int64_t)L) >= 0) {
            fillc(c, 0x7d8899, 1);
            double fx = g.x + 20, fy = y + G.lh / 2;
            CGContextMoveToPoint(c, fx, fy - 4); CGContextAddLineToPoint(c, fx + 5, fy); CGContextAddLineToPoint(c, fx, fy + 4);
            CGContextClosePath(c);
            CGContextFillPath(c);
        }
        int worst = 0;
        for (int q = 0; q < ndg; q++) if (dg[q].line == (int)L && (!worst || dg[q].severity < worst)) worst = dg[q].severity;
        if (worst) {
            CGPathRef dp = rrect(rect(compact ? g.x + 1 : g.x + 17, y + 2, 3, G.lh - 4), 1.5);
            CGContextAddPath(c, dp);
            fillc(c, worst == 1 ? 0xe0453a : worst == 2 ? 0xd99a00 : 0x4a86e8, 1);
            CGContextFillPath(c);
            CGPathRelease(dp);
        }
        if (bp || (int64_t)L == G.gut_hover) {
            const char *cond = bp ? app_bp_cond(d, (int64_t)L) : NULL;
            int off = bp && app_bp_off(d, (int64_t)L);
            uint32_t fc = cond && !strncmp(cond, "log:", 4) ? 0x8452cf : cond ? 0xe08a1e : 0xe0453a;
            double r0 = PAP_MIN(5.5, G.lh / 2 - 2), cx = g.x + 9, cy = y + G.lh / 2;
            CGRect cr = CGRectMake(cx - r0, cy - r0, r0 * 2, r0 * 2);
            if (compact) {
                CGPathRef bpp = rrect(rect(g.x + 4, y + 1.5, g.w - 8, G.lh - 3), 4);
                CGContextAddPath(c, bpp);
                if (!bp) { fillc(c, 0xe0453a, 0.22); CGContextFillPath(c); }
                else if (off) { CGContextSetLineWidth(c, 1.5); strokec(c, fc, 0.9); CGContextStrokePath(c); }
                else { fillc(c, fc, 1); CGContextFillPath(c); }
                CGPathRelease(bpp);
            } else if (!bp) { fillc(c, 0xe0453a, 0.28); CGContextFillEllipseInRect(c, cr); }
            else if (off) { CGContextSetLineWidth(c, 1.5); strokec(c, fc, 0.9); CGContextStrokeEllipseInRect(c, CGRectInset(cr, 0.75, 0.75)); }
            else {
                fillc(c, fc, 1);
                CGContextFillEllipseInRect(c, cr);
                fillc(c, 0xffffff, 0.35);
                CGContextFillEllipseInRect(c, CGRectMake(cx - r0 * 0.55, cy - r0 * 0.75, r0 * 0.9, r0 * 0.6));
            }
        }
        if ((int64_t)L == dbgL) draw_marker(c, compact ? rect(g.x + 4, y + 2, g.w - 8, G.lh - 4) : rect(g.x + 18, y + 2, g.w - 22, G.lh - 4), 0x9bd97c, 0x4fa52c, 0x317719);
        char num[24];
        int nl = snprintf(num, sizeof(num), "%llu", (unsigned long long)L + 1);
        uint32_t col = (int64_t)L == dbgL || (compact && bp && !app_bp_off(d, (int64_t)L)) ? 0xffffff : (L == curL ? 0x3a3a3a : 0xa6a6a6);
        double nx = g.x + g.w - (compact ? 8 : 10) - nl * GCW;
        mono_draw(c, FONT_GUTTER, nx, base, num, nl, NULL, col, 0, 32, GCW);
    }
    CGContextRestoreGState(c);
    if (G.r_blame.w > 0) {
        PRect bl = G.r_blame;
        frect(c, bl, 0xf6f3ea, 1);
        vline(c, bl.x + bl.w - 0.5, bl.y, bl.y + bl.h, 0xdcd6c4, 1);
        CGContextSaveGState(c);
        CGContextClipToRect(c, cgr(bl));
        seg = 0;
        L = (uint64_t)app_row_to_lineseg(d, top, &seg);
        for (int i = 0; i < vis; i++, seg++) {
            if (seg > (wrapping ? wrap_extra(d, (int64_t)L) : 0)) {
                int64_t fi = d->nfold ? app_fold_at(d, (int64_t)L) : -1;
                L = fi >= 0 ? (uint64_t)d->fe[fi] + 1 : L + 1;
                seg = 0;
            }
            if (L >= nlines) break;
            const char *bt = seg ? NULL : git_blame_line(d, (int64_t)L);
            if (bt) text_trunc(c, FONT_SMALL, bt, bl.x + 8, R.y + yoff + i * G.lh + G.lh / 2 + 4, bl.w - 14, bt[0] == 'N' ? 0xc07a00 : 0x6f6a5a, 1);
        }
        CGContextRestoreGState(c);
    }
    {
        double total = (double)PAP_MAX((int64_t)1, app_visual_lines(d));
        double my0 = G.r_vbar.y + 3, mh = G.r_vbar.h - 6;
        #define TICK(L, col, h) do { double ty_ = my0 + (double)app_line_to_row(d, (int64_t)(L)) / total * mh; frect(c, rect(G.r_vbar.x + 6, ty_, 4, h), col, 0.9); } while (0)
        for (int q = 0; q < ngm && q < 4000; q++) TICK(gm[q].line, 0xf2a65a, 2);
        for (int q = 0; q < d->nbp; q++) TICK(d->bp[q], d->bpoff[q] || G.bp_mute ? 0xe8a29e : 0xe0453a, 3);
        for (int q = 0; q < ndg && q < 4000; q++) TICK(dg[q].line, dg[q].severity == 1 ? 0xe0453a : 0xd99a00, 3);
        if (dbgL >= 0) TICK(dbgL, 0x3fae1a, 4);
        #undef TICK
    }
    double ty, th;
    if (app_vbar(d, &ty, &th)) {
        sb_thumb(c, rect(G.r_vbar.x + 2, ty, 7, th), G.drag == DRAG_VSCROLL);
    }
    if (G.max_sx > 0) sbar_core(c, G.r_text, rect(G.r_text.x, G.r_text.y + G.r_text.h - 11, G.r_text.w, 11), G.r_text.w / (G.r_text.w + G.max_sx), &d->sx, G.max_sx, 0, 1);
}
void draw_completion(CGContextRef c) {
    Doc *d = app_doc();
    if (!G.comp_open || !d || d != G.comp_doc || !G.ncomp) { G.r_comp = rect(0, 0, 0, 0); return; }
    double x, y;
    app_off_xy(d, G.comp_start, &x, &y);
    x -= 26;
    y += G.lh + 2;
    int rows = PAP_MIN(G.ncomp, 10);
    double h = rows * 20.0;
    double w = 260;
    for (int i = 0; i < G.ncomp && i < 50; i++) {
        double lw = ui_text_width(FONT_MONO, G.comp[i].label) + (G.comp[i].detail ? PAP_MIN(ui_text_width(FONT_SMALL, G.comp[i].detail), 220.0) + 24 : 0) + 44;
        if (lw > w) w = lw;
    }
    const char *fd = NULL, *fdoc = "";
    if (G.comp_sel >= 0 && G.comp_sel < G.ncomp && G.comp[G.comp_sel].doc && G.comp[G.comp_sel].detail) { fd = G.comp[G.comp_sel].detail; fdoc = G.comp[G.comp_sel].doc; }
    double fh = fd ? (fdoc[0] ? 40 : 22) : 0;
    if (fd) w = PAP_MAX(w, PAP_MIN(cols_in(fd, strlen(fd), 0) * G.cw + 24, 640.0));
    w = PAP_MIN(w, 640);
    if (y + h + fh > G.r_text.y + G.r_text.h && y - G.lh - h - fh - 4 > G.r_text.y) y = y - G.lh - h - fh - 4;
    if (x + w > G.w - 8) x = G.w - 8 - w;
    if (x < G.r_text.x - 30) x = G.r_text.x - 30;
    PRect pr = rect(x, y, w, h + fh);
    G.r_comp = pr;
    CGContextSaveGState(c);
    static CGColorRef sh;
    if (!sh) sh = CGColorCreateGenericRGB(0, 0, 0, 0.35);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 3), 9, sh);
    CGPathRef pp = rrect(pr, 5);
    CGContextAddPath(c, pp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGContextSaveGState(c);
    CGContextAddPath(c, pp);
    CGContextClip(c);
    if (fd) {
        frect(c, rect(x, y + h, w, fh), 0xf1f3f7, 1);
        hline(c, x, x + w, y + h, 0xd3d8e0, 1);
        mono_draw(c, FONT_MONO, x + 10, y + h + 15, fd, (int)strlen(fd), NULL, 0x1d1d1d, 0, (int64_t)((w - 20) / G.cw), G.cw);
        if (fdoc[0]) text_trunc(c, FONT_SMALL, fdoc, x + 10, y + h + 33, w - 20, 0x6b7585, 1);
    }
    CGContextClipToRect(c, CGRectMake(x, y, w, h));
    for (int i = (int)(G.comp_sy / 20); i < G.ncomp; i++) {
        double ry = y + i * 20 - G.comp_sy;
        if (ry > y + h) break;
        CItem *it = &G.comp[i];
        PRect row = rect(x, ry, w, 20);
        int sel = i == G.comp_sel;
        if (sel) vgrad(c, row, GR2(0x3f97f3, 0x1366e0));
        static const char *letters[] = { "w", "k", "f", "v", "t", "p", "m", "s", "c", "·" };
        static const uint32_t kcol[] = { 0x9aa3b2, 0xaa0d91, 0x6c3fb5, 0x2f6fde, 0xd47a14, 0x1f9a8a, 0x6d6d6d, 0x3d9a4c, 0x643820, 0x9aa3b2 };
        int k = it->kind < 0 || it->kind > 9 ? 9 : it->kind;
        PRect badge = rect(x + 6, ry + 3, 14, 14);
        CGPathRef bp = rrect(badge, 3);
        CGContextAddPath(c, bp);
        fillc(c, sel ? 0xffffff : kcol[k], sel ? 0.9 : 1);
        CGContextFillPath(c);
        CGPathRelease(bp);
        double tw = ui_text_width(FONT_SMALL_BOLD, letters[k]);
        text(c, FONT_SMALL_BOLD, letters[k], badge.x + (14 - tw) / 2, ry + 14, sel ? kcol[k] : 0xffffff, 1);
        int ln = (int)strlen(it->label);
        mono_draw(c, FONT_MONO, x + 28, ry + 14.5, it->label, ln, NULL, sel ? 0xffffff : 0x1d1d1d, 0, (int64_t)((w - 40) / G.cw), G.cw);
        if (it->detail) {
            double lx = x + 28 + PAP_MIN(ln, 60) * G.cw + 14;
            if (lx < x + w - 40) text_trunc(c, FONT_SMALL, it->detail, lx, ry + 14, x + w - lx - 8, sel ? 0xdbe8ff : 0x8a94a6, 1);
        }
        hot_add(row, HOT_COMP_ROW, i, 1);
    }
    sbar(c, rect(x, y, w, h), G.ncomp * 20.0, &G.comp_sy);
    CGContextRestoreGState(c);
    CGContextAddPath(c, pp);
    strokec(c, 0x8c96a2, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
}
PRect pane_full(int p) {
    PRect h = G.pane[p].hdr, r = G.pane[p].r;
    return rect(r.x, h.h > 0 ? h.y : r.y, r.w, r.h + h.h);
}
void draw_pane(CGContextRef c, int p) {
    app_pane_begin(p);
    PRect h = G.pane[p].hdr;
    if (G.npane > 1 && h.h > 0) {
        int foc = p == G.fpane;
        if (foc) vgrad(c, h, GR2(0xe3ebf6, 0xc9d6e8));
        else vgrad(c, h, GR2(0xececec, 0xd6d6d6));
        hline(c, h.x, h.x + h.w, h.y + h.h - 0.5, foc ? 0x8ea3c2 : 0xa8a8a8, 1);
        Doc *d = G.pane[p].doc;
        if (d) {
            char name[320];
            snprintf(name, sizeof(name), "%s%s", d->name, doc_modified(d) ? "  •" : "");
            double tw = text_emb(c, FONT_SMALL_BOLD, name, h.x + 12, h.y + 15, h.w - 120, foc ? 0x24374f : 0x6a6a6a, 0xffffff, 0.7, 1);
            char info[96];
            uint64_t L = doc_line_of(d, d->cur);
            snprintf(info, sizeof(info), "%s · line %llu", lang_label(d->lang), (unsigned long long)L + 1);
            double iw = ui_text_width(FONT_SMALL, info);
            if (h.x + 12 + tw + 24 < h.x + h.w - iw - 34) text(c, FONT_SMALL, info, h.x + h.w - iw - 34, h.y + 15, foc ? 0x4d6480 : 0x8a8a8a, 1);
        }
        PRect cr = rect(h.x + h.w - 22, h.y + (h.h - 14) / 2, 14, 14);
        int pr = is_pressed(HOT_PANE_CLOSE, p);
        fillc(c, 0x7a8696, pr ? 1 : 0.5);
        CGContextFillEllipseInRect(c, cgr(cr));
        strokec(c, 0xffffff, 1);
        CGContextSetLineWidth(c, 1.5);
        CGContextMoveToPoint(c, cr.x + 4.5, cr.y + 4.5); CGContextAddLineToPoint(c, cr.x + 9.5, cr.y + 9.5);
        CGContextMoveToPoint(c, cr.x + 9.5, cr.y + 4.5); CGContextAddLineToPoint(c, cr.x + 4.5, cr.y + 9.5);
        CGContextStrokePath(c);
        hot_add(rect(cr.x - 4, h.y, cr.w + 8, h.h), HOT_PANE_CLOSE, p, 1);
    }
    draw_editor(c);
    app_pane_end();
}
void draw_signature(CGContextRef c) {
    Doc *d = app_doc();
    if (!G.sig_open || G.ov) return;
    if (!d || d != G.sig_doc || (int64_t)doc_line_of(d, d->cur) != G.sig_line) { G.sig_open = 0; return; }
    const char *s = G.sig_label;
    int n = (int)strlen(s), a = G.sig_a, b = G.sig_b, from = 0;
    double cw = G.cw, x, y;
    app_off_xy(d, d->cur, &x, &y);
    int64_t maxc = (int64_t)((G.r_text.w - 40) / cw);
    if (cols_in(s, (size_t)n, 0) > maxc && a > 20) from = a - 20;
    int64_t cols = PAP_MIN(cols_in(s + from, (size_t)(n - from), 0), maxc);
    double w = (double)cols * cw + 20, h = G.lh + 8;
    x = PAP_CLAMP(x - 10, G.r_text.x, G.r_text.x + G.r_text.w - w);
    y = y - h - 3 < G.r_text.y ? y + G.lh + 3 : y - h - 3;
    PRect pr = rect(x, y, w, h);
    CGPathRef pp = rrect(pr, 5);
    CGContextSaveGState(c);
    CGColorRef shc = CGColorCreateGenericRGB(0, 0, 0, 0.3);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 2), 6, shc);
    CGContextAddPath(c, pp);
    fillc(c, 0x26334a, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(shc);
    vgrad_path(c, pp, pr, GR2(0x46566e, 0x1f2a3b));
    CGPathRelease(pp);
    double base = y + G.asc + (h - G.asc - G.desc) / 2;
    double ax = x + 10 + (double)cols_in(s + from, (size_t)PAP_MAX(0, a - from), 0) * cw;
    double bx = x + 10 + (double)cols_in(s + from, (size_t)PAP_MAX(0, b - from), 0) * cw;
    if (b > a && a >= from) frect(c, rect(ax - 1, y + 3, bx - ax + 2, h - 6), 0x5d7aa6, 1);
    mono_draw(c, FONT_MONO, x + 10, base, s + from, n - from, NULL, 0xdfe6f0, 0, cols, cw);
    if (b > a && a >= from) mono_draw(c, FONT_MONO, ax, base, s + a, b - a, NULL, 0xffffff, 0, cols, cw);
}
void draw_quickfix(CGContextRef c) {
    if (!G.qf_open) { G.r_qf = rect(0, 0, 0, 0); return; }
    double W = PAP_MIN(660.0, G.w - 40), pad = 12, rh = 42, hh = 10;
    for (int i = 0; i < G.qf_nmsg; i++) hh += text_wrap(NULL, FONT_UI, G.qf_msg[i], 0, 0, W - 2 * pad - 24, 17, 0) + 6;
    double h = hh + G.qf_n * rh + 28;
    double x = PAP_MAX(10.0, PAP_MIN(G.qf_x, G.w - W - 10)), y = G.qf_y;
    if (y + h > G.h - 26) y = PAP_MAX(10.0, G.qf_y - G.lh - h - 6);
    PRect r = rect(x, y, W, h);
    G.r_qf = r;
    CGContextSaveGState(c);
    CGColorRef shc = CGColorCreateGenericRGB(0, 0, 0, 0.3);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 4), 12, shc);
    CGPathRef pp = rrect(r, 7);
    CGContextAddPath(c, pp);
    fillc(c, 0xffffff, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(shc);
    CGContextSaveGState(c);
    CGContextAddPath(c, pp);
    CGContextClip(c);
    int worst = 3;
    for (int i = 0; i < G.qf_nmsg; i++) worst = PAP_MIN(worst, G.qf_msev[i]);
    if (G.qf_nmsg) frect(c, rect(x, y, W, hh), worst == 1 ? 0xfdf1f0 : worst == 2 ? 0xfff8ea : 0xf1f5fc, 1);
    double yy = y + 8;
    for (int i = 0; i < G.qf_nmsg; i++) {
        sev_icon(c, G.qf_msev[i], x + pad, yy + 2);
        yy = text_wrap(c, FONT_UI, G.qf_msg[i], x + pad + 24, yy + 13, W - 2 * pad - 24, 17, 0x1d1d1d) - 13 + 6;
    }
    if (G.qf_nmsg) hline(c, x, x + W, y + hh - 0.5, 0xe2e5ea, 1);
    static const char *const src[4] = { "clangd", "compiler", "Rosetta", "advice" };
    for (int i = 0; i < G.qf_n; i++) {
        const QfRow *q = &G.qf_row[i];
        double ry = y + hh + i * rh;
        PRect row = rect(x, ry, W, rh);
        if (i == G.qf_sel && q->kind != 3) frect(c, row, 0xe4edfc, 1);
        if (is_pressed(HOT_QF_ROW, i)) frect(c, row, 0x3b74dc, 0.18);
        double tw = ui_text_width(FONT_SMALL_BOLD, src[q->kind]) + 12;
        PRect tg = rect(x + W - pad - tw, ry + 8, tw, 15);
        CGPathRef tp = rrect(tg, 3);
        CGContextAddPath(c, tp);
        strokec(c, q->kind == 3 ? 0xb0b6c0 : q->kind == 2 ? 0x0b6e4f : 0x2f66d2, 1);
        CGContextSetLineWidth(c, 1);
        CGContextStrokePath(c);
        CGPathRelease(tp);
        text(c, FONT_SMALL_BOLD, src[q->kind], tg.x + 6, ry + 19, q->kind == 3 ? 0x8a94a6 : q->kind == 2 ? 0x0b6e4f : 0x2f66d2, 1);
        text(c, FONT_UI_BOLD, q->kind == 3 ? "ℹ" : "✓", x + pad + 2, ry + 18, q->kind == 3 ? 0x9aa3b2 : 0x2a8a1f, 1);
        text_trunc(c, q->kind == 3 ? FONT_UI : FONT_UI_BOLD, q->title, x + pad + 24, ry + 18, W - 2 * pad - 34 - tw, q->kind == 3 ? 0x4a5363 : 0x1d1d1d, 1);
        text_trunc(c, FONT_SMALL, q->why, x + pad + 24, ry + 34, W - 2 * pad - 30, 0x7a8394, 1);
        if (i + 1 < G.qf_n) hline(c, x + pad + 24, x + W - pad, ry + rh - 0.5, 0xeef0f3, 1);
        hot_add(row, HOT_QF_ROW, i, q->kind != 3);
    }
    text(c, FONT_SMALL, G.qf_n ? "↩ apply  ·  ↑↓ choose  ·  esc close  ·  ⌥↩ opens this on any line" : "No automatic fix for this one  ·  esc close", x + pad, y + h - 10, 0x9aa3b2, 1);
    CGContextRestoreGState(c);
    CGContextAddPath(c, pp);
    strokec(c, 0xa9b0bb, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
}
