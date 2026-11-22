#include "ui.h"
static CGImageRef logo_image(void) {
    static CGImageRef img;
    static int tried;
    if (tried) return img;
    tried = 1;
    char path[PATH_MAX];
    if (!plat_resource("RosettaStoned.icns", path, sizeof(path))) return NULL;
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
    CGImageSourceRef src = u ? CGImageSourceCreateWithURL(u, NULL) : NULL;
    if (u) CFRelease(u);
    if (!src) return NULL;
    size_t best = 0, bw = 0, n = CGImageSourceGetCount(src);
    for (size_t i = 0; i < n; i++) {
        CFDictionaryRef pr = CGImageSourceCopyPropertiesAtIndex(src, i, NULL);
        int w = 0;
        CFNumberRef nw = pr ? CFDictionaryGetValue(pr, kCGImagePropertyPixelWidth) : NULL;
        if (nw) CFNumberGetValue(nw, kCFNumberIntType, &w);
        if (pr) CFRelease(pr);
        if ((size_t)w > bw && w <= 512) { bw = (size_t)w; best = i; }
    }
    img = n ? CGImageSourceCreateImageAtIndex(src, best, NULL) : NULL;
    CFRelease(src);
    return img;
}
void draw_empty(CGContextRef c, PRect r) {
    frect(c, r, 0xf4f4f4, 1);
    double cy = r.y + r.h * 0.42;
    double ls = PAP_CLAMP(r.h * 0.22, 72, 150);
    CGImageRef lg = logo_image();
    if (lg && cy - ls - 30 > r.y) {
        CGContextSaveGState(c);
        CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
        CGContextTranslateCTM(c, r.x + (r.w - ls) / 2, cy - 30);
        CGContextScaleCTM(c, 1, -1);
        CGContextDrawImage(c, CGRectMake(0, 0, ls, ls), lg);
        CGContextRestoreGState(c);
    }
    const char *t = APP_NAME;
    double w = ui_text_width(FONT_BIG, t);
    text_emb(c, FONT_BIG, t, r.x + (r.w - w) / 2, cy, 0, 0xc4c4c4, 0xffffff, 1, 1.5);
    const char *lines[] = { "⌘O  Open a file or folder", "⌘T  Go to File      ⌘L  Go to Line", "⌘R  Run      ⌘Y  Debug" };
    for (int i = 0; i < 3; i++) {
        double lw = ui_text_width(FONT_UI, lines[i]);
        text_emb(c, FONT_UI, lines[i], r.x + (r.w - lw) / 2, cy + 34 + i * 20, 0, 0x9a9a9a, 0xffffff, 1, 1);
    }
}
static TkRow TKROWS[400];
static int TKN = -1;
static char TKQ[304];
void draw_toolkit(CGContextRef c, Doc *d, PRect R) {
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(R));
    PK = G.font_size / 12.0;
    const double k = PK;
    double x0 = R.x + 28 * k, w = PAP_MAX(R.w - 56 * k, 200.0), y = R.y + 18 * k - G.tool_sy;
    text(c, FONT_ZTITLE, "Rosetta Toolkit", x0, y + 18 * k, 0x2a3346, 1);
    y += 30 * k;
    text_trunc(c, FONT_ZSMALL, "Just start typing (or ⌘F): a number (42 · 0x2A · 0b101010 · -1 · 3.14 · 'A'), text in quotes (\"OK\\r\\n\") or bytes (de ad be ef). Click a value to copy it, a bit to flip it, a character to inspect it.", x0, y + 12 * k, w, 0x6b7280, 1);
    y += 26 * k;
    char txt[304];
    size_t tn = (size_t)doc_read(d, 0, PAP_MIN(d->len, (uint64_t)300), txt);
    txt[tn] = 0;
    for (size_t i = 0; i < tn; i++) if (txt[i] == '\n' || txt[i] == '\t') txt[i] = ' ';
    TkInput ti;
    tk_parse(txt, &ti);
    if (TKN < 0 || strcmp(txt, TKQ)) {
        TKN = tk_rows(&ti, TKROWS, (int)PAP_COUNTOF(TKROWS));
        snprintf(TKQ, sizeof(TKQ), "%s", txt);
    }
    static const char *const kn[5] = { "Type something — or browse the ASCII table below", "Integer", "Floating point", "Text", "Bytes" };
    char badge[120];
    if (ti.kind == TKK_NUMBER) snprintf(badge, sizeof(badge), "%s · %d-bit", kn[1], ti.nbits);
    else if (ti.kind == TKK_TEXT || ti.kind == TKK_BYTES) snprintf(badge, sizeof(badge), "%s · %d byte%s", kn[ti.kind], ti.nbytes, ti.nbytes == 1 ? "" : "s");
    else snprintf(badge, sizeof(badge), "%s", kn[ti.kind]);
    double bx0 = x0;
    if (tn) bx0 += text_trunc(c, FONT_MONO_BOLD, txt, x0, y + 12 * k, w * 0.6, 0x1c00cf, 1) + 12 * k;
    bx0 += text_trunc(c, FONT_ZSMALL_BOLD, badge, bx0, y + 12 * k, w - (bx0 - x0) - 100 * k, 0x2f66d2, 1);
    if (tn) {
        const char *sa = "✕ Clear";
        PRect b = rect(bx0 + 10 * k, y, ui_text_width(FONT_ZSMALL_BOLD, sa) + 16 * k, 17 * k);
        CGPathRef bp = rrect(b, 8.5 * k);
        CGContextAddPath(c, bp);
        fillc(c, is_pressed(HOT_REF_CLEAR, 0) ? 0xc9d3e3 : 0xe8edf5, 1);
        CGContextFillPath(c);
        CGPathRelease(bp);
        text(c, FONT_ZSMALL_BOLD, sa, b.x + 8 * k, y + 12 * k, 0x3b4a63, 1);
        hot_add(b, HOT_REF_CLEAR, 0, 1);
    }
    y += 24 * k;
    if (ti.kind == TKK_NUMBER) {
        int nb = ti.nbits, per = nb > 32 ? 32 : nb;
        double bw = PAP_MIN(26.0 * k, (w - 8.0 * 6 * k) / per), bh = 24 * k;
        for (int rowi = 0; rowi < (nb + per - 1) / per; rowi++) {
            int hi = nb - 1 - rowi * per;
            double bx = x0;
            for (int q = 0; q < per; q++) {
                int bit = hi - q;
                if (bit < 0) break;
                if (q && q % 4 == 0) bx += 6 * k;
                int on = (ti.u >> bit) & 1;
                PRect br = rect(bx, y + 14 * k, bw - 2, bh);
                frect(c, br, on ? 0x3b74dc : 0xf3f5f8, 1);
                CGContextAddRect(c, cgr(rect(br.x + 0.5, br.y + 0.5, br.w - 1, br.h - 1)));
                strokec(c, on ? 0x2a5fc4 : 0xc9ced6, 1);
                CGContextSetLineWidth(c, 1);
                CGContextStrokePath(c);
                char bs[4];
                snprintf(bs, sizeof(bs), "%d", on);
                text(c, FONT_ZUI_BOLD, bs, br.x + (br.w - ui_text_width(FONT_ZUI_BOLD, bs)) / 2, br.y + 17 * k, on ? 0xffffff : 0x9aa3b2, 1);
                snprintf(bs, sizeof(bs), "%d", bit);
                text(c, FONT_ZSMALL, bs, br.x + (br.w - ui_text_width(FONT_ZSMALL, bs)) / 2, y + 10 * k, 0x8a94a6, 1);
                if (bit % 4 == 0) {
                    char nib[4];
                    snprintf(nib, sizeof(nib), "%llX", (unsigned long long)((ti.u >> bit) & 15));
                    double nx = bx - 3 * bw + (4 * bw - 2 - ui_text_width(FONT_ZSMALL_BOLD, nib)) / 2;
                    text(c, FONT_ZSMALL_BOLD, nib, nx, y + bh + 28 * k, 0x2f66d2, 1);
                }
                if (is_pressed(HOT_TOOL_BIT, bit)) frect(c, br, 0x000000, 0.15);
                hot_add(br, HOT_TOOL_BIT, bit, 1);
                bx += bw;
            }
            y += bh + 38 * k;
        }
    }
    const TkRow *rows = TKROWS;
    int n = TKN;
    const char *sect = "";
    Cols tc;
    double vmax = 0, rh = PAP_MAX(22 * k, G.lh + 5);
    for (int i = 0; i < n; i++) vmax = PAP_MAX(vmax, ui_text_width(FONT_MONO, rows[i].value));
    const double tdef[3] = { 170 * k, PAP_CLAMP(vmax + 24 * k, 160 * k, w * 0.62), 0 };
    cols_init(&tc, TB_TOOL, x0, x0 + w, tdef, 3, 3);
    double ty0 = y + 8 * k;
    if (n) {
        static const char *const tl[3] = { "NAME", "VALUE", "NOTES" };
        cols_header(c, &tc, rect(x0 - 6, ty0, w + 12, 20 * k), tl);
        y += 30 * k;
    }
    for (int i = 0; i < n; i++) {
        if (strcmp(sect, rows[i].sect)) {
            sect = rows[i].sect;
            y += 10 * k;
            text(c, FONT_ZSMALL_BOLD, sect, x0, y + 12 * k, 0x8a94a6, 1);
            hline(c, x0, x0 + w, y + 18 * k, 0xe3e7ec, 1);
            y += 22 * k;
        }
        PRect rr = rect(x0 - 6, y, w + 12, rh);
        double bl = y + rh / 2 + 4 * k;
        if (is_pressed(HOT_TOOL_ROW, i)) frect(c, rr, 0x3b74dc, 0.18);
        else if (i & 1) frect(c, rr, 0xf8f9fb, 1);
        double lw = colw_of(&tc, 0), lwid = ui_text_width(FONT_ZSMALL_BOLD, rows[i].label);
        text_trunc(c, FONT_ZSMALL_BOLD, rows[i].label, tc.l[0] + lw - 12 - PAP_MIN(lwid, lw - 12), bl, lw - 12, 0x5a6478, 1);
        col_fit(&tc, 0, tc.l[0] + lwid);
        text_trunc(c, FONT_MONO, rows[i].value, tc.l[1], bl + 1, colw_of(&tc, 1) - 14, 0x1c00cf, 1);
        col_fit(&tc, 1, tc.l[1] + TT_NAT);
        if (rows[i].note[0]) { text_trunc(c, FONT_ZSMALL, rows[i].note, tc.l[2], bl, colw_of(&tc, 2) - 6, 0x8a94a6, 1); col_fit(&tc, 2, tc.l[2] + TT_NAT); }
        hot_add(rr, HOT_TOOL_ROW, i, 1);
        y += rh;
    }
    if (n) cols_edges(c, &tc, ty0, y, 0);
    y += 18 * k;
    text(c, FONT_ZSMALL_BOLD, "ASCII TABLE", x0, y + 12 * k, 0x8a94a6, 1);
    text(c, FONT_ZSMALL, "click a character to inspect it", x0 + 90 * k, y + 12 * k, 0xa0a8b6, 1);
    hline(c, x0, x0 + w, y + 18 * k, 0xe3e7ec, 1);
    y += 26 * k;
    double nmw = 0;
    for (int ch = 0; ch < 128; ch++) if (tk_ctrl_name(ch)) nmw = PAP_MAX(nmw, ui_text_width(FONT_ZSMALL, tk_ctrl_name(ch)));
    Cols ac;
    const double adef[5] = { 4 * G.cw + 8 * k, 3 * G.cw + 8 * k, 74 * k, nmw + 16 * k, 0 };
    cols_init(&ac, TB_ASCII, x0, x0 + 100000, adef, 5, 4);
    double aw[4], nar = ui_text_width(FONT_ZSMALL, "Delete") + 20 * k, arh = PAP_MAX(19 * k, G.lh + 2), gap = 14 * k;
    for (int i = 0; i < 4; i++) aw[i] = colw_of(&ac, i);
    double nat0 = aw[0] + aw[1] + aw[2] + aw[3] + gap, natn = aw[0] + aw[1] + aw[2] + PAP_MIN(nar, aw[3]) + gap, minn = 7 * G.cw + 40 * k;
    double b0 = nat0, bn = natn, extra = 0;
    if (nat0 + 3 * natn <= w) extra = (w - nat0 - 3 * natn) / 4;
    else {
        bn = PAP_MAX(PAP_MIN(natn, minn), (w - nat0) / 3);
        b0 = PAP_MAX(w - 3 * bn, PAP_MIN(nat0, 120.0 * k));
    }
    const double mn[4] = { 3 * G.cw + 8 * k, 2 * G.cw + 8 * k, 2 * G.cw + 6 * k, 0 };
    static const char *const al[4] = { "Dec", "Hex", "Char", "Name" };
    for (int blk = 0; blk < 4; blk++) {
        double bx = x0 + (blk ? b0 + extra + (blk - 1) * (bn + extra) : 0), by = y, cwid = (blk ? bn : b0) + extra;
        double wd[4] = { aw[0], aw[1], aw[2], blk ? PAP_MIN(nar, aw[3]) : aw[3] }, sum4 = wd[0] + wd[1] + wd[2] + wd[3], avail = (blk ? bn : b0) - gap;
        for (int i = 3; i >= 0 && sum4 > avail; i--) {
            double cut = PAP_MIN(sum4 - avail, PAP_MAX(0.0, wd[i] - mn[i]));
            wd[i] -= cut;
            sum4 -= cut;
        }
        Cols bc = ac;
        bc.n = blk ? 4 : 5;
        double xx = bx;
        for (int q = 0; q < 4; q++) {
            int i = ac.ord[q];
            bc.b[q] = bc.l[i] = xx;
            xx += wd[i];
            bc.r[i] = xx;
        }
        bc.b[4] = xx;
        bc.b[5] = xx + gap;
        for (int q = 0; q < 4; q++) {
            int i = ac.ord[q];
            if ((i == 3 && blk) || bc.r[i] - bc.l[i] < 8) continue;
            if (G.drag == DRAG_COLMOVE && G.colm_tb == TB_ASCII && G.colm_i == i) frect(c, rect(bc.l[i] - 4, by, bc.r[i] - bc.l[i], arh - 1), 0x3a73e6, 0.16);
            text_trunc(c, FONT_ZSMALL_BOLD, al[i], bc.l[i], by + 13 * k, bc.r[i] - bc.l[i] - 4, 0x5a6478, 1);
            hot_add(rect(bc.l[i] - 4, by, bc.r[i] - bc.l[i], arh - 1), HOT_COLHDR, TB_ASCII * 8 + i, 1);
        }
        double nw = bc.r[3] - bc.l[3] - 6;
        for (int r = 0; r < 32; r++) {
            int ch = blk * 32 + r;
            double ry = by + arh * (r + 1), bl = ry + arh / 2 + G.asc / 2 - 1;
            PRect er = rect(bx - 4, ry, cwid - 8, arh);
            if (r % 4 == 3) frect(c, er, 0xeef1f6, 1);
            if (is_pressed(HOT_TOOL_ASCII, ch)) frect(c, er, 0x3b74dc, 0.2);
            char t[64];
            int q = snprintf(t, sizeof(t), "%d", ch);
            mono_draw(c, FONT_MONO, bc.l[0], bl, t, q, NULL, 0x1d2a8a, 0, (int64_t)((bc.r[0] - bc.l[0]) / G.cw), G.cw);
            q = snprintf(t, sizeof(t), "%02X", ch);
            mono_draw(c, FONT_MONO, bc.l[1], bl, t, q, NULL, 0xb3261e, 0, (int64_t)((bc.r[1] - bc.l[1]) / G.cw), G.cw);
            const char *nm = tk_ctrl_name(ch);
            if (nm) {
                char key[24];
                tk_ctrl_key(ch, key, sizeof(key));
                text_trunc(c, FONT_ZSMALL_BOLD, key, bc.l[2], bl, bc.r[2] - bc.l[2] - 4, 0x0f7a6c, 1);
                if (nw > 12) text_trunc(c, FONT_ZSMALL, nm, bc.l[3], bl, nw, 0x6b7280, 1);
                col_fit(&ac, 3, ac.l[3] + TT_NAT);
            } else {
                t[0] = (char)ch;
                t[1] = 0;
                mono_draw(c, FONT_MONO_BOLD, bc.l[2] + 4, bl, t, 1, NULL, 0x0f7a6c, 0, 2, G.cw);
            }
            hot_add(er, HOT_TOOL_ASCII, ch, 1);
        }
        cols_edges(c, &bc, by, by + 33 * arh, 0);
    }
    y += 33 * arh + gap;
    G.tool_h = y + G.tool_sy - R.y + 20 * k;
    PK = 1;
    sbar(c, R, G.tool_h + 40, &G.tool_sy);
    CGContextRestoreGState(c);
}
static void ref_hl(CGContextRef c, int font, const char *s, const char *q, double x, double bl, double maxw) {
    const char *m = q[0] ? strcasestr(s, q) : NULL;
    if (!m || m - s > 380) return;
    char pre[400], mid[208];
    snprintf(pre, sizeof(pre), "%.*s", (int)(m - s), s);
    snprintf(mid, sizeof(mid), "%.*s", (int)strlen(q), m);
    double a = ui_text_width(font, pre), w = ui_text_width(font, mid);
    if (a >= maxw - 4) return;
    CGPathRef p = rrect(rect(x + a - 1.5, bl - 12 * PK, PAP_MIN(w, maxw - a) + 3, 16 * PK), 3);
    CGContextAddPath(c, p);
    fillc(c, 0xffc983, 1);
    CGContextFillPath(c);
    CGPathRelease(p);
}
void draw_ref(CGContextRef c, Doc *d, PRect R) {
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(R));
    PK = G.font_size / 12.0;
    const double k = PK;
    int kind = d->tool, cl = kind == 2, ru = kind == 4;
    double x0 = R.x + 28 * k, w = PAP_MAX(R.w - 56 * k, 200.0), y = R.y + 18 * k - G.tool_sy;
    static const char *const ttl[3] = { "C Library Reference", "Compiler Flags", "MISRA, CERT and NASA Rules" };
    static const char *const sub[3] = {
        "The C standard library and POSIX on this Mac. Click a row to open its manual page. To find something, just start typing (or ⌘F).",
        "The flags your clang knows that matter for C on this Mac, the common ones explained in plain words. Click a flag to open everything about it. To find one, just start typing (or ⌘F).",
        "The MISRA C:2012, CERT C and NASA Power of 10 rules Rosetta Stoned checks, in our own words. Click a rule to read why it matters, with an example. To find one, just start typing (or ⌘F)." };
    text(c, FONT_ZTITLE, ttl[kind - 2], x0, y + 18 * k, 0x2a3346, 1);
    y += 30 * k;
    text_trunc(c, FONT_ZSMALL, sub[kind - 2], x0, y + 12 * k, w, 0x6b7280, 1);
    y += 26 * k;
    char q[204];
    size_t qn = (size_t)doc_read(d, 0, PAP_MIN(d->len, (uint64_t)200), q);
    q[qn] = 0;
    for (size_t i = 0; i < qn; i++) if (q[i] == '\n' || q[i] == '\t') q[i] = ' ';
    const int *rows;
    int total = 0, n = app_ref_rows(kind, q, &rows, &total);
    char cnt[300];
    if (qn && n) snprintf(cnt, sizeof(cnt), "%d of %d entries match “%s”", n, total, q);
    else if (qn) snprintf(cnt, sizeof(cnt), "Nothing matches “%s”", q);
    else snprintf(cnt, sizeof(cnt), "%d entries", total);
    double cw = text_trunc(c, FONT_ZSMALL_BOLD, cnt, x0, y + 10 * k, w - 120 * k, qn && !n ? 0xc0392b : 0x2f66d2, 1);
    if (qn) {
        const char *sa = "✕ Show All";
        PRect b = rect(x0 + cw + 10 * k, y - 2 * k, ui_text_width(FONT_ZSMALL_BOLD, sa) + 16 * k, 17 * k);
        CGPathRef bp = rrect(b, 8.5 * k);
        CGContextAddPath(c, bp);
        fillc(c, is_pressed(HOT_REF_CLEAR, 0) ? 0xc9d3e3 : 0xe8edf5, 1);
        CGContextFillPath(c);
        CGPathRelease(bp);
        text(c, FONT_ZSMALL_BOLD, sa, b.x + 8 * k, y + 10 * k, 0x3b4a63, 1);
        hot_add(b, HOT_REF_CLEAR, 0, 1);
    } else if (kind == 3 && app_flags_loading()) text(c, FONT_ZSMALL, "· reading every flag from your clang…", x0 + cw + 8 * k, y + 10 * k, 0x8a94a6, 1);
    y += 18 * k;
    Cols rc;
    int nc = kind == 3 ? 3 : 4, tb = cl ? TB_REFC : kind == 3 ? TB_REFF : TB_REFR;
    const double dc[4] = { 170 * k, 100 * k, 360 * k, 0 }, dfl[3] = { 230 * k, 150 * k, 0 }, dru[4] = { 175 * k, 140 * k, 0, 230 * k };
    cols_init(&rc, tb, x0, x0 + w, cl ? dc : kind == 3 ? dfl : dru, nc, nc);
    static const char *const lc[4] = { "NAME", "HEADER", "DECLARATION", "WHAT IT DOES" }, *const lf[3] = { "FLAG", "GROUP", "WHAT IT DOES" },
                             *const lr[4] = { "RULE", "SEVERITY", "WHAT IT MEANS", "HOW IT IS FOUND" };
    double hy = y;
    cols_header(c, &rc, rect(x0 - 6, y, w + 12, 20 * k), cl ? lc : kind == 3 ? lf : lr);
    y += 22 * k;
    const double RH = PAP_MAX(22 * k, G.lh + 5);
    int first = (int)PAP_MAX(0.0, (R.y - y) / RH);
    for (int i = first; i < n; i++) {
        double ry = y + i * RH, bl = ry + RH / 2 + 4 * k;
        if (ry > R.y + R.h) break;
        char nm[96], gp[64], sg[240], dd[400];
        app_ref_get(kind, rows[i], nm, gp, sg, dd);
        PRect row = rect(x0 - 6, ry, w + 12, RH);
        if (is_pressed(HOT_REF_ROW, rows[i])) frect(c, row, 0x3b74dc, 0.18);
        else if (i & 1) frect(c, row, 0xf8f9fb, 1);
        int wi = cl ? 3 : 2, f0 = ru ? FONT_ZSMALL_BOLD : FONT_MONO_BOLD;
        ref_hl(c, f0, nm, q, rc.l[0], bl, colw_of(&rc, 0) - 10);
        ref_hl(c, FONT_ZSMALL, gp, q, rc.l[1], bl, colw_of(&rc, 1) - 8);
        if (cl) ref_hl(c, FONT_MONO, sg, q, rc.l[2], bl, colw_of(&rc, 2) - 10);
        ref_hl(c, FONT_ZSMALL, dd, q, rc.l[wi], bl, colw_of(&rc, wi) - 6);
        if (ru) ref_hl(c, FONT_ZSMALL, sg, q, rc.l[3], bl, colw_of(&rc, 3) - 6);
        text_trunc(c, f0, nm, rc.l[0], bl, colw_of(&rc, 0) - 10, ru ? 0x0b6e4f : 0x1c00cf, 1);
        col_fit(&rc, 0, rc.l[0] + TT_NAT);
        text_trunc(c, FONT_ZSMALL, gp, rc.l[1], bl, colw_of(&rc, 1) - 8, ru ? 0x8a5a00 : 0x0f7a6c, 1);
        col_fit(&rc, 1, rc.l[1] + TT_NAT);
        if (cl) { text_trunc(c, FONT_MONO, sg, rc.l[2], bl, colw_of(&rc, 2) - 10, 0x3c4658, 1); col_fit(&rc, 2, rc.l[2] + TT_NAT); }
        text_trunc(c, FONT_ZSMALL, dd, rc.l[wi], bl, colw_of(&rc, wi) - 6, 0x4a5363, 1);
        col_fit(&rc, wi, rc.l[wi] + TT_NAT);
        if (ru) { text_trunc(c, FONT_ZSMALL, sg, rc.l[3], bl, colw_of(&rc, 3) - 6, 0x6b7280, 1); col_fit(&rc, 3, rc.l[3] + TT_NAT); }
        hot_add(row, HOT_REF_ROW, rows[i], 1);
    }
    cols_edges(c, &rc, hy, PAP_MIN(R.y + R.h, y + n * RH), 1);
    if (!n) text(c, FONT_ZUI, "Nothing matches — try a shorter word, or ✕ Show All", x0, y + 24 * k, 0x8f8f8f, 1);
    G.tool_h = y + n * RH + 30 * k + G.tool_sy - R.y;
    PK = 1;
    sbar(c, R, G.tool_h + 40, &G.tool_sy);
    CGContextRestoreGState(c);
}
static void diff_cell(CGContextRef c, const DiffView *v, int s, int line, PRect r, double ng, double base, int other) {
    if (line < 0) { frect(c, r, 0xececec, 1); return; }
    frect(c, r, !other ? 0xffffff : other > 1 ? 0xe2ecfb : s ? 0xdff3da : 0xfbe2df, 1);
    char nb[16];
    snprintf(nb, sizeof(nb), "%d", line + 1);
    mono_draw(c, FONT_GUTTER, r.x + ng - 8 - GCW * (double)strlen(nb), base, nb, (int)strlen(nb), NULL, 0x9a9a9a, 0, 12, GCW);
    const char *t;
    size_t n = dtext_line(&v->t[s], line, &t);
    int64_t c0 = (int64_t)(v->sx / G.cw);
    CGContextSaveGState(c);
    CGContextClipToRect(c, CGRectMake(r.x + ng, r.y, r.w - ng, r.h));
    mono_draw(c, FONT_MONO, r.x + ng + 4 - (v->sx - (double)c0 * G.cw), base, t, (int)PAP_MIN(n, (size_t)20000), NULL, 0x1d1d1d, c0, (int64_t)(r.w / G.cw) + 2, G.cw);
    CGContextRestoreGState(c);
}
void draw_diff(CGContextRef c, PRect R) {
    diff_sync();
    const DiffView *v = diff_view();
    const double H = 30, MID = 48, w = (R.w - MID) / 2;
    PRect hd = rect(R.x, R.y, R.w, H), body = rect(R.x, R.y + H, R.w, R.h - H);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(R));
    frect(c, R, 0xffffff, 1);
    vgrad(c, hd, GR2(0xf4f5f7, 0xe2e5ea));
    hline(c, hd.x, hd.x + hd.w, hd.y + H - 1, 0xc9ced6, 1);
    small_button(c, rect(R.x + w + 2, R.y + 4, 21, 22), "↑", HOT_DIFF, -1);
    small_button(c, rect(R.x + w + 25, R.y + 4, 21, 22), "↓", HOT_DIFF, -2);
    double rx = R.x + R.w - 8;
    if (v->commit) {
        const char *lb[2] = { "This Commit", "Now" };
        for (int i = 1; i >= 0; i--) {
            double bw = ui_text_width(FONT_SMALL_BOLD, lb[i]) + 18;
            rx -= bw;
            PRect b = rect(rx, R.y + 4, bw, 22);
            if ((v->commit == 1) == i) frect(c, rect(b.x + 1, b.y + 22, bw - 2, 2), 0x2f66d2, 1);
            small_button(c, b, lb[i], HOT_DIFF, i ? -3 : -4);
            rx -= 4;
        }
    }
    text_trunc(c, FONT_SMALL_BOLD, v->title[0], R.x + 10, R.y + 19, w - 16, 0x2a3346, 1);
    text_trunc(c, FONT_SMALL_BOLD, v->title[1], R.x + w + MID + 6, R.y + 19, PAP_MAX(20.0, rx - R.x - w - MID - 12), 0x2a3346, 1);
    CGContextClipToRect(c, cgr(body));
    int mxl = PAP_MAX(v->t[0].nl, v->t[1].nl), nd = 2;
    for (int q = mxl; q >= 100; q /= 10) nd++;
    double ng = nd * GCW + 16, sxmax = PAP_MAX(0.0, (v->cols + 4) * G.cw - (w - ng));
    *diff_sx() = PAP_CLAMP(v->sx, 0.0, sxmax);
    G.tool_h = H + v->nr * G.lh;
    G.tool_sy = PAP_CLAMP(G.tool_sy, 0.0, PAP_MAX(0.0, G.tool_h - R.h + 40));
    frect(c, rect(R.x + w, body.y, MID, body.h), 0xf1f1f1, 1);
    for (int i = (int)(G.tool_sy / G.lh); i < v->nr; i++) {
        double y = body.y + i * G.lh - G.tool_sy, base = y + G.asc + (G.lh - G.asc - G.desc) / 2;
        if (y > body.y + body.h) break;
        const DRow *r = &v->r[i];
        const DHunk *h = r->h >= 0 ? &v->h[r->h] : NULL;
        int kind = !h ? 0 : h->a1 > h->a0 && h->b1 > h->b0 ? 2 : 1;
        diff_cell(c, v, 0, r->l, rect(R.x, y, w, G.lh), ng, base, kind);
        diff_cell(c, v, 1, r->r, rect(R.x + w + MID, y, w, G.lh), ng, base, kind);
        if (!h || (i && v->r[i - 1].h == r->h)) continue;
        double bh = PAP_MIN(G.lh, 20.0), by = y + (G.lh - bh) / 2;
        if (v->edit[0]) small_button(c, rect(R.x + w + 2, by, 21, bh), "«", HOT_DIFF, r->h * 2);
        if (v->edit[1]) small_button(c, rect(R.x + w + 25, by, 21, bh), "»", HOT_DIFF, r->h * 2 + 1);
    }
    vline(c, R.x + w, body.y, body.y + body.h, 0xcfcfcf, 1);
    vline(c, R.x + w + MID - 1, body.y, body.y + body.h, 0xcfcfcf, 1);
    if (sxmax > 0) sbar_core(c, body, rect(body.x, body.y + body.h - 11, body.w - 11, 11), (w - ng) / ((v->cols + 4) * G.cw), diff_sx(), sxmax, 0, 1);
    sbar(c, body, v->nr * G.lh + 40, &G.tool_sy);
    CGContextRestoreGState(c);
}
