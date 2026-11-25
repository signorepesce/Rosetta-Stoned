#include "ui.h"
static CTFontRef FONTS[FONT_COUNT];
double PK = 1;
static CGColorSpaceRef CS;
double GCW = 0;
static const uint32_t PAL[TK_COUNT] = {
    [TK_TEXT] = 0x000000, [TK_KEYWORD] = 0xAA0D91, [TK_TYPE] = 0x5C2699, [TK_STRING] = 0xC41A16,
    [TK_NUMBER] = 0x1C00CF, [TK_COMMENT] = 0x007400, [TK_PREPROC] = 0x643820, [TK_FUNC] = 0x2E0D6E,
    [TK_CONST] = 0x643820,
};
static CTFontRef mkfont(CFStringRef name, double size) { return CTFontCreateWithName(name, size, NULL); }
void ui_fonts_init(double size) {
    for (int i = 0; i < FONT_COUNT; i++) if (FONTS[i]) { CFRelease(FONTS[i]); FONTS[i] = NULL; }
    if (!CS) CS = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    double ms = size / UZ;
    FONTS[FONT_MONO] = mkfont(CFSTR("Menlo-Regular"), ms);
    FONTS[FONT_UI] = mkfont(CFSTR("HelveticaNeue"), 12.5);
    FONTS[FONT_UI_BOLD] = mkfont(CFSTR("HelveticaNeue-Bold"), 12);
    FONTS[FONT_TITLE] = mkfont(CFSTR("HelveticaNeue-Bold"), 15);
    FONTS[FONT_SMALL] = mkfont(CFSTR("HelveticaNeue"), 11);
    FONTS[FONT_SMALL_BOLD] = mkfont(CFSTR("HelveticaNeue-Bold"), 10.5);
    FONTS[FONT_BIG] = mkfont(CFSTR("HelveticaNeue-Bold"), 40);
    FONTS[FONT_GUTTER] = mkfont(CFSTR("Menlo-Regular"), PAP_MAX(8.0, size - 2) / UZ);
    FONTS[FONT_MONO_BOLD] = mkfont(CFSTR("Menlo-Bold"), ms);
    FONTS[FONT_MONO_ITALIC] = mkfont(CFSTR("Menlo-Italic"), ms);
    double zk = size / 12.0;
    FONTS[FONT_ZUI] = mkfont(CFSTR("HelveticaNeue"), 12.5 * zk);
    FONTS[FONT_ZUI_BOLD] = mkfont(CFSTR("HelveticaNeue-Bold"), 12 * zk);
    FONTS[FONT_ZTITLE] = mkfont(CFSTR("HelveticaNeue-Bold"), 15 * zk);
    FONTS[FONT_ZSMALL] = mkfont(CFSTR("HelveticaNeue"), 11 * zk);
    FONTS[FONT_ZSMALL_BOLD] = mkfont(CFSTR("HelveticaNeue-Bold"), 10.5 * zk);
    CTFontRef m = FONTS[FONT_MONO];
    G.asc = CTFontGetAscent(m);
    G.desc = CTFontGetDescent(m);
    G.lh = round((G.asc + G.desc) * UZ + 2.5) / UZ;
    UniChar ch = 'M';
    CGGlyph g;
    CGSize adv;
    CTFontGetGlyphsForCharacters(m, &ch, &g, 1);
    CTFontGetAdvancesForGlyphs(m, kCTFontOrientationHorizontal, &g, &adv, 1);
    G.cw = adv.width;
    CTFontGetGlyphsForCharacters(FONTS[FONT_GUTTER], &ch, &g, 1);
    CTFontGetAdvancesForGlyphs(FONTS[FONT_GUTTER], kCTFontOrientationHorizontal, &g, &adv, 1);
    GCW = adv.width;
}
void frect(CGContextRef c, PRect r, uint32_t hex, double a) {
    if (r.w <= 0 || r.h <= 0) return;
    fillc(c, hex, a);
    CGContextFillRect(c, cgr(r));
}
void hline(CGContextRef c, double x0, double x1, double y, uint32_t hex, double a) { frect(c, rect(x0, y, x1 - x0, 1), hex, a); }
void vline(CGContextRef c, double x, double y0, double y1, uint32_t hex, double a) { frect(c, rect(x, y0, 1, y1 - y0), hex, a); }
static GradEntry GCACHE[96];
static int NGC;
static CGGradientRef gradient(int n, const uint32_t *cols, const CGFloat *locs) {
    CGFloat L[5];
    for (int i = 0; i < n; i++) L[i] = locs ? locs[i] : (n > 1 ? (CGFloat)i / (n - 1) : 0);
    for (int i = 0; i < NGC; i++) {
        GradEntry *e = &GCACHE[i];
        if (e->n == n && !memcmp(e->cols, cols, (size_t)n * sizeof(uint32_t)) && !memcmp(e->locs, L, (size_t)n * sizeof(CGFloat))) return e->g;
    }
    CGFloat comps[20];
    for (int i = 0; i < n; i++) {
        comps[i * 4 + 0] = ((cols[i] >> 16) & 255) / 255.0;
        comps[i * 4 + 1] = ((cols[i] >> 8) & 255) / 255.0;
        comps[i * 4 + 2] = (cols[i] & 255) / 255.0;
        comps[i * 4 + 3] = 1.0;
    }
    CGGradientRef g = CGGradientCreateWithColorComponents(CS, comps, L, (size_t)n);
    GradEntry *e;
    if (NGC < (int)PAP_COUNTOF(GCACHE)) e = &GCACHE[NGC++];
    else { e = &GCACHE[(unsigned)rand() % PAP_COUNTOF(GCACHE)]; CGGradientRelease(e->g); }
    e->n = n;
    memcpy(e->cols, cols, (size_t)n * sizeof(uint32_t));
    memcpy(e->locs, L, (size_t)n * sizeof(CGFloat));
    e->g = g;
    return g;
}
void vgrad(CGContextRef c, PRect r, int n, const uint32_t *cols, const CGFloat *locs) {
    if (r.w <= 0 || r.h <= 0) return;
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(r));
    CGContextDrawLinearGradient(c, gradient(n, cols, locs), CGPointMake(0, r.y), CGPointMake(0, r.y + r.h), 0);
    CGContextRestoreGState(c);
}
void vgrad_path(CGContextRef c, CGPathRef p, PRect r, int n, const uint32_t *cols, const CGFloat *locs) {
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    CGContextDrawLinearGradient(c, gradient(n, cols, locs), CGPointMake(0, r.y), CGPointMake(0, r.y + r.h), 0);
    CGContextRestoreGState(c);
}
CGPathRef rrect(PRect r, double rad) {
    rad = PAP_MIN(rad, PAP_MIN(r.w, r.h) / 2);
    return CGPathCreateWithRoundedRect(cgr(r), rad, rad, NULL);
}
static CTLineRef mk_line(int font, const char *s) {
    CFStringRef str = CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
    if (!str) str = CFStringCreateWithCString(NULL, s, kCFStringEncodingISOLatin1);
    if (!str) return NULL;
    const void *keys[] = { kCTFontAttributeName, kCTForegroundColorFromContextAttributeName };
    const void *vals[] = { FONTS[font], kCFBooleanTrue };
    CFDictionaryRef at = CFDictionaryCreate(NULL, keys, vals, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef as = CFAttributedStringCreate(NULL, str, at);
    CTLineRef line = CTLineCreateWithAttributedString(as);
    CFRelease(as);
    CFRelease(at);
    CFRelease(str);
    return line;
}
double ui_text_width(int font, const char *s) {
    CTLineRef l = mk_line(font, s);
    if (!l) return 0;
    double w = CTLineGetTypographicBounds(l, NULL, NULL, NULL);
    CFRelease(l);
    return w;
}
double TT_NAT = 0;
static int NO_TRUNC, TBN;
static char TBUF[1 << 17];
typedef struct { PRect r, clip; int owner, off, len, n16, font; } XRun;
static XRun XR[4096];
static int NXR, XBN, NO_XREC;
static char XBUF[1 << 18];
static struct { int on, owner; PRect clip; double ax, ay, bx, by; } XS;
static void trunc_note(CGContextRef c, double x, double base, double w, const char *s) {
    if (NO_TRUNC || G.ntrunc >= (int)PAP_COUNTOF(G.trunc) || !s || !*s) return;
    CGRect cb = CGContextGetClipBoundingBox(c), r = CGRectIntersection(CGRectMake(x, base - 13, w, 17), cb);
    size_t n = PAP_MIN(strlen(s), (size_t)4000);
    if (CGRectIsNull(r) || r.size.width < 4 || (size_t)TBN + n + 1 > sizeof(TBUF)) return;
    memcpy(TBUF + TBN, s, n);
    TBUF[TBN + (int)n] = 0;
    G.trunc[G.ntrunc++] = (Trunc){ rect(r.origin.x, r.origin.y, r.size.width, r.size.height), G.hot_owner, TBN, (int)n };
    TBN += (int)n + 1;
}
void trunc_mute(int on) { NO_TRUNC = on; }
void trunc_retain(const int *redo) {
    int k = 0, tb = 0;
    for (int i = 0; i < G.ntrunc; i++) {
        if (redo[G.trunc[i].owner]) continue;
        Trunc t = G.trunc[i];
        memmove(TBUF + tb, TBUF + t.off, (size_t)t.len + 1);
        t.off = tb;
        tb += t.len + 1;
        G.trunc[k++] = t;
    }
    G.ntrunc = k;
    TBN = tb;
    k = tb = 0;
    for (int i = 0; i < NXR; i++) {
        if (redo[XR[i].owner]) continue;
        XRun t = XR[i];
        memmove(XBUF + tb, XBUF + t.off, (size_t)t.len + 1);
        t.off = tb;
        tb += t.len + 1;
        XR[k++] = t;
    }
    NXR = k;
    XBN = tb;
}
static void xrec(CGContextRef c, int font, const char *s, double x, double base, double w, int n16) {
    if (NO_XREC || NO_TRUNC || !c || NXR >= (int)PAP_COUNTOF(XR) || !s || !*s || w < 1) return;
    CGRect cb = CGContextGetClipBoundingBox(c);
    double asc = CTFontGetAscent(FONTS[font]), dsc = CTFontGetDescent(FONTS[font]);
    PRect r = rect(x, base - asc, w, asc + dsc);
    size_t n = strlen(s);
    if (CGRectIsNull(CGRectIntersection(cgr(r), cb)) || (size_t)XBN + n + 1 > sizeof(XBUF)) return;
    memcpy(XBUF + XBN, s, n + 1);
    XR[NXR++] = (XRun){ r, rect(cb.origin.x, cb.origin.y, cb.size.width, cb.size.height), G.hot_owner, XBN, (int)n, n16, font };
    XBN += (int)n + 1;
}
static PRect xvis(const XRun *u) {
    CGRect v = CGRectIntersection(cgr(u->r), cgr(u->clip));
    return CGRectIsNull(v) ? rect(0, 0, 0, 0) : rect(v.origin.x, v.origin.y, v.size.width, v.size.height);
}
static int xat(double x, double y) {
    for (int i = NXR - 1; i >= 0; i--) {
        PRect v = xvis(&XR[i]);
        if (x >= v.x - 3 && x <= v.x + v.w + 3 && y >= v.y && y <= v.y + v.h) return i;
    }
    return -1;
}
static int xgroup(const XRun *u) {
    return XS.on && u->owner == XS.owner && fabs(u->clip.x - XS.clip.x) < 0.5 && fabs(u->clip.y - XS.clip.y) < 0.5 && fabs(u->clip.w - XS.clip.w) < 0.5 && fabs(u->clip.h - XS.clip.h) < 0.5;
}
static int xpos(const XRun *u, double px, double py) {
    if (py < u->r.y || (py <= u->r.y + u->r.h && px <= u->r.x)) return 0;
    if (py > u->r.y + u->r.h || px >= u->r.x + u->r.w) return u->n16;
    CTLineRef l = mk_line(u->font, XBUF + u->off);
    CFIndex i = l ? CTLineGetStringIndexForPosition(l, CGPointMake(px - u->r.x, 0)) : 0;
    if (l) CFRelease(l);
    return (int)PAP_CLAMP(i, 0, u->n16);
}
static void xspan(const XRun *u, int *a, int *b) {
    int s = xpos(u, XS.ax, XS.ay), e = xpos(u, XS.bx, XS.by);
    *a = PAP_MIN(s, e);
    *b = PAP_MAX(s, e);
}
static int u8_at(const char *s, int len, int k16) {
    int i = 0;
    for (int k = 0; i < len && k < k16; k++) {
        unsigned char c = (unsigned char)s[i];
        int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        if (n == 4) k++;
        i += n;
    }
    return PAP_MIN(i, len);
}
int xsel_hit(double x, double y) { return xat(x, y) >= 0; }
int xsel_active(void) { return XS.on; }
void xsel_clear(void) { XS.on = 0; }
void xsel_begin(double x, double y) {
    int i = xat(x, y);
    if (i < 0) return;
    XS.on = 1;
    XS.owner = XR[i].owner;
    XS.clip = XR[i].clip;
    XS.ax = XS.bx = x;
    XS.ay = XS.by = y;
}
void xsel_move(double x, double y) { XS.bx = x; XS.by = y; }
int xsel_contains(double x, double y) {
    int i = xat(x, y), a, b;
    if (i < 0 || !xgroup(&XR[i])) return 0;
    xspan(&XR[i], &a, &b);
    return a < b;
}
static int xcmp(const void *pa, const void *pb) {
    const XRun *a = &XR[*(const int *)pa], *b = &XR[*(const int *)pb];
    double ya = a->r.y + a->r.h / 2, yb = b->r.y + b->r.h / 2;
    if (fabs(ya - yb) > 4) return ya < yb ? -1 : 1;
    return a->r.x < b->r.x ? -1 : a->r.x > b->r.x;
}
char *xsel_text(void) {
    static int ix[PAP_COUNTOF(XR)];
    int n = 0;
    for (int i = 0; i < NXR; i++) if (xgroup(&XR[i])) ix[n++] = i;
    qsort(ix, (size_t)n, sizeof(int), xcmp);
    char *o = xcalloc((size_t)XBN + (size_t)n + 1, 1);
    size_t on = 0;
    const XRun *prev = NULL;
    for (int k = 0; k < n; k++) {
        const XRun *u = &XR[ix[k]];
        int a, b;
        xspan(u, &a, &b);
        if (a >= b) continue;
        if (prev && prev->r.x == u->r.x && prev->r.y == u->r.y && !strcmp(XBUF + prev->off, XBUF + u->off)) continue;
        if (prev) o[on++] = fabs((prev->r.y + prev->r.h / 2) - (u->r.y + u->r.h / 2)) > 4 ? '\n' : u->r.x - (prev->r.x + prev->r.w) > 12 ? '\t' : ' ';
        const char *t = XBUF + u->off;
        int b0 = u8_at(t, u->len, a), b1 = u8_at(t, u->len, b);
        memcpy(o + on, t + b0, (size_t)(b1 - b0));
        on += (size_t)(b1 - b0);
        prev = u;
    }
    return o;
}
void xsel_draw(CGContextRef c) {
    if (!XS.on) return;
    for (int i = 0; i < NXR; i++) {
        const XRun *u = &XR[i];
        int a, b;
        if (!xgroup(u)) continue;
        xspan(u, &a, &b);
        if (a >= b) continue;
        CTLineRef l = mk_line(u->font, XBUF + u->off);
        if (!l) continue;
        PRect v = xvis(u);
        double x0 = PAP_MAX(v.x, u->r.x + CTLineGetOffsetForStringIndex(l, a, NULL)), x1 = PAP_MIN(v.x + v.w, u->r.x + CTLineGetOffsetForStringIndex(l, b, NULL));
        CFRelease(l);
        if (x1 > x0) frect(c, rect(x0, v.y, x1 - x0, v.h), 0x2f6fe0, 0.28);
    }
}
int xsel_find(const char *s, PRect *r) {
    for (int i = NXR - 1; i >= 0; i--) if (!strcmp(XBUF + XR[i].off, s)) { *r = xvis(&XR[i]); return 1; }
    return 0;
}
const char *draw_trunc_text(int i) { return i >= 0 && i < G.ntrunc ? TBUF + G.trunc[i].off : ""; }
double text_trunc(CGContextRef c, int font, const char *s, double x, double base, double maxw, uint32_t col, double a) {
    CTLineRef l = mk_line(font, s);
    TT_NAT = 0;
    if (!l) return 0;
    double w = CTLineGetTypographicBounds(l, NULL, NULL, NULL);
    int n16 = (int)CTLineGetStringRange(l).length;
    TT_NAT = w;
    if (maxw > 0 && w > maxw) {
        if (a > 0.5) trunc_note(c, x, base, maxw, s);
        CTLineRef ell = mk_line(font, "…");
        CTLineRef t = maxw > 12 ? CTLineCreateTruncatedLine(l, maxw, kCTLineTruncationEnd, ell) : NULL;
        CFRelease(ell);
        CFRelease(l);
        if (!t) return 0;
        l = t;
        w = maxw;
    }
    fillc(c, col, a);
    CGContextSetTextPosition(c, x, base);
    CTLineDraw(l, c);
    CFRelease(l);
    xrec(c, font, s, x, base, w, n16);
    return w;
}
double text(CGContextRef c, int font, const char *s, double x, double base, uint32_t col, double a) {
    return text_trunc(c, font, s, x, base, 0, col, a);
}
double text_emb(CGContextRef c, int font, const char *s, double x, double base, double maxw,
                       uint32_t col, uint32_t sh, double sha, double dy) {
    NO_XREC = 1;
    text_trunc(c, font, s, x, base + dy, maxw, sh, sha);
    NO_XREC = 0;
    return text_trunc(c, font, s, x, base, maxw, col, 1);
}
static UniChar U[MAXG];
static CGGlyph GL[MAXG];
static CGPoint P[MAXG];
static uint8_t K[MAXG];
static FallbackEntry FB[512];
static void draw_fallback(CGContextRef c, CTFontRef base, const UniChar *u, int len, CGPoint p) {
    uint32_t cp = len == 2 ? 0x10000 + (((uint32_t)u[0] - 0xD800) << 10) + ((uint32_t)u[1] - 0xDC00) : u[0];
    FallbackEntry *e = &FB[cp & 511];
    if (e->cp != cp || e->base != base || !e->f) {
        if (e->f) CFRelease(e->f);
        CFStringRef s = CFStringCreateWithCharacters(NULL, u, len);
        e->f = CTFontCreateForString(base, s, CFRangeMake(0, len));
        CFRelease(s);
        CGGlyph g[2] = { 0, 0 };
        CTFontGetGlyphsForCharacters(e->f, u, g, len);
        e->g = g[0];
        e->cp = cp;
        e->base = base;
    }
    if (e->g) CTFontDrawGlyphs(e->f, &e->g, &p, 1, c);
}
static int utf8_dec(const unsigned char *s, int n, uint32_t *cp) {
    unsigned c = s[0];
    if (c < 0x80) { *cp = c; return 1; }
    if ((c >> 5) == 6 && n >= 2 && (s[1] & 0xC0) == 0x80) {
        *cp = ((c & 0x1F) << 6) | (s[1] & 0x3F);
        if (*cp >= 0x80) return 2;
    } else if ((c >> 4) == 14 && n >= 3 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *cp = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        if (*cp >= 0x800 && !(*cp >= 0xD800 && *cp <= 0xDFFF)) return 3;
    } else if ((c >> 3) == 30 && n >= 4 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *cp = ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        if (*cp >= 0x10000 && *cp <= 0x10FFFF) return 4;
    }
    *cp = 0xFFFD;
    return 1;
}
void mono_draw(CGContextRef c, int font, double x0, double base, const char *s, int n,
                      const uint8_t *cls, uint32_t solid, int64_t col0, int64_t ncols, double cw) {
    const unsigned char *u = (const unsigned char *)s;
    int k = 0;
    int64_t col = 0;
    for (int i = 0; i < n;) {
        unsigned char b = u[i];
        if (b == '\t') { col = (col / TABW + 1) * TABW; i++; continue; }
        if ((b & 0xC0) == 0x80 || b == '\r') { i++; continue; }
        if (col >= col0 + ncols) break;
        uint32_t cp;
        int len = utf8_dec(u + i, n - i, &cp);
        if (col >= col0 && k < MAXG - 2 && cp != ' ') {
            if (cp < 0x20) cp = 0x2400 + cp;
            else if (cp == 0x7f) cp = 0x2421;
            double px = x0 + (double)(col - col0) * cw;
            uint8_t t = cls ? cls[i] : 0;
            if (cp >= 0x10000) {
                uint32_t v = cp - 0x10000;
                U[k] = (UniChar)(0xD800 + (v >> 10));
                U[k + 1] = (UniChar)(0xDC00 + (v & 0x3FF));
                P[k] = P[k + 1] = CGPointMake(px, -base);
                K[k] = K[k + 1] = t;
                k += 2;
            } else {
                U[k] = (UniChar)cp;
                P[k] = CGPointMake(px, -base);
                K[k] = t;
                k++;
            }
        }
        col++;
        i += len;
    }
    if (!k) return;
    CTFontRef f = FONTS[font];
    CGContextSetTextPosition(c, 0, 0);
    CTFontGetGlyphsForCharacters(f, U, GL, k);
    int i = 0;
    while (i < k) {
        int j = i;
        uint8_t t = K[i];
        while (j < k && K[j] == t) j++;
        fillc(c, cls ? PAL[t] : solid, 1);
        int a = i;
        for (int q = i; q <= j; q++) {
            if (q == j || GL[q] == 0) {
                if (q > a) CTFontDrawGlyphs(f, GL + a, P + a, (size_t)(q - a), c);
                if (q < j && !(U[q] >= 0xDC00 && U[q] <= 0xDFFF)) {
                    int l2 = (U[q] >= 0xD800 && U[q] <= 0xDBFF && q + 1 < k) ? 2 : 1;
                    draw_fallback(c, f, U + q, l2, P[q]);
                }
                a = q + 1;
            }
        }
        i = j;
    }
}
void hot_add(PRect r, int id, int arg, int enabled) {
    if (G.nhot >= (int)PAP_COUNTOF(G.hot)) return;
    G.hot[G.nhot++] = (Hot){ r, id, arg, enabled, G.hot_owner };
}
void sb_thumb(CGContextRef c, PRect th, int on) {
    CGPathRef p = rrect(th, 3.5);
    CGContextAddPath(c, p);
    fillc(c, 0x000000, on ? 0.55 : 0.38);
    CGContextFillPath(c);
    CGContextAddPath(c, p);
    strokec(c, 0xffffff, 0.35);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
}
static void sb_geom(const SBar *s, double *t0, double *tl) {
    double a = s->hz ? s->tr.x : s->tr.y, len = (s->hz ? s->tr.w : s->tr.h) - 6;
    double t = PAP_MIN(len, PAP_MAX(30.0, len * s->frac));
    double p = s->vmax > 0 ? PAP_CLAMP(*s->v / s->vmax, 0.0, 1.0) : 0;
    *t0 = a + 3 + (len - t) * (s->inv ? 1 - p : p);
    *tl = t;
}
void sbar_core(CGContextRef c, PRect view, PRect tr, double frac, double *v, double vmax, int inv, int hz) {
    if (vmax <= 0 || frac >= 1 || (hz ? tr.w : tr.h) < 40) return;
    SBar s = { view, tr, v, vmax, frac, inv, hz, G.hot_owner };
    if (G.nsb < (int)PAP_COUNTOF(G.sb)) G.sb[G.nsb++] = s;
    double t0, tl;
    sb_geom(&s, &t0, &tl);
    sb_thumb(c, hz ? rect(t0, tr.y + 2, tl, 7) : rect(tr.x + 2, t0, 7, tl), G.drag == DRAG_SBAR && G.sbd.v == v);
}
void sbar(CGContextRef c, PRect view, double content, double *sy) {
    double mx = PAP_MAX(0.0, content - view.h);
    *sy = PAP_CLAMP(*sy, 0.0, mx);
    if (mx > 0) sbar_core(c, view, rect(view.x + view.w - 11, view.y, 11, view.h), view.h / content, sy, mx, 0, 0);
}
int sbar_wheel(double x, double y, double dx, double dy) {
    int hit = 0, done[2] = { 0, 0 };
    for (int i = G.nsb - 1; i >= 0; i--) {
        const SBar *s = &G.sb[i];
        if (s->inv || done[s->hz] || !in_rect(s->view, x, y)) continue;
        *s->v = PAP_CLAMP(*s->v - (s->hz ? dx : dy), 0.0, s->vmax);
        done[s->hz] = hit = 1;
    }
    return hit;
}
int sbar_hit(double x, double y) {
    int fl = G.ov || (G.comp_open && in_rect(G.r_comp, x, y)) || (G.qf_open && in_rect(G.r_qf, x, y)) || (G.hover_visible && in_rect(G.hover_r, x, y));
    for (int i = G.nsb - 1; i >= 0; i--)
        if (in_rect(G.sb[i].tr, x, y) && (!fl || G.sb[i].owner == PART_FLOAT)) return i;
    return -1;
}
int sbar_down(double x, double y) {
    int i = sbar_hit(x, y);
    if (i < 0) return 0;
    const SBar *s = &G.sb[i];
    double t0, tl, p = s->hz ? x : y;
    sb_geom(s, &t0, &tl);
    G.sbd = *s;
    G.drag_off = p >= t0 && p <= t0 + tl ? p - t0 : tl / 2;
    G.drag = DRAG_SBAR;
    sbar_drag(x, y);
    return 1;
}
void sbar_drag(double x, double y) {
    const SBar *s = &G.sbd;
    double t0, tl;
    sb_geom(s, &t0, &tl);
    double a = s->hz ? s->tr.x : s->tr.y, len = (s->hz ? s->tr.w : s->tr.h) - 6;
    double f = PAP_CLAMP(((s->hz ? x : y) - G.drag_off - a - 3) / PAP_MAX(1.0, len - tl), 0.0, 1.0);
    *s->v = (s->inv ? 1 - f : f) * s->vmax;
}
int is_pressed(int id, int arg) { return G.pressed == id && G.pressed_arg == arg && G.pressed_inside; }
void cols_init(Cols *k, int tb, double x0, double x1, const double *def, int n, int nmov) {
    int ok = G.colordn[tb] == nmov && nmov > 1, seen[TB_MAXC] = { 0 };
    for (int s = 0; s < nmov && ok; s++) ok = G.colord[tb][s] >= 0 && G.colord[tb][s] < nmov && !seen[G.colord[tb][s]]++;
    k->tb = tb;
    k->n = n;
    k->nmov = nmov;
    k->id = 1;
    double rest = x1 - x0;
    for (int s = 0; s < n; s++) {
        k->ord[s] = ok && s < nmov ? G.colord[tb][s] : s;
        k->id &= k->ord[s] == s;
        if (def[s] > 0) rest -= def[s];
    }
    k->b[0] = x0;
    for (int s = 0; s < n - 1; s++) {
        int i = k->ord[s];
        double d = def[i] > 0 ? def[i] : PAP_MAX(80.0, rest), lim = x1 - 40.0 * (n - 1 - s);
        double w = PAP_MAX(G.colw[tb][i] > 0 ? G.colw[tb][i] : d, 24.0);
        k->b[s + 1] = PAP_MAX(PAP_MIN(k->b[s] + w, lim), k->b[s] + 24);
    }
    k->b[n] = PAP_MAX(x1, k->b[n - 1] + 24);
    G.coln[tb] = nmov;
    for (int s = 0; s <= n; s++) G.colb[tb][s] = k->b[s];
    for (int s = 0; s < n; s++) {
        int i = k->ord[s];
        k->l[i] = k->b[s];
        k->r[i] = k->b[s + 1];
        G.colshow[tb][s] = i;
    }
    for (int i = 0; i < n; i++) { G.colcur[tb][i] = k->r[i] - k->l[i]; G.colfit[tb][i] = 0; }
}
double colw_of(const Cols *k, int i) { return k->r[i] - k->l[i]; }
void col_fit(const Cols *k, int i, double right) { G.colfit[k->tb][i] = PAP_MAX(G.colfit[k->tb][i], right - k->l[i] + 12); }
static double cols_mark(const Cols *k) {
    int cs = 0, t = G.colm_to;
    for (int s = 0; s < k->n; s++) if (k->ord[s] == G.colm_i) cs = s;
    return t <= cs ? k->b[t] : k->b[PAP_MIN(t + 1, k->n)];
}
void cols_edges(CGContextRef c, const Cols *k, double y0, double y1, int line) {
    for (int s = 1; s < k->n; s++) {
        int i = k->ord[s - 1];
        double x = k->b[s] - 5;
        if (line) vline(c, x, y0, y1, G.drag == DRAG_COLW && G.colw_tb == k->tb && G.colw_k == i ? 0x3a73e6 : 0xe1e5ea, 1);
        hot_add(rect(x - 3, y0, 7, y1 - y0), HOT_COLW, k->tb * 8 + i, 1);
    }
    if (G.drag == DRAG_COLMOVE && G.colm_tb == k->tb && G.colm_to >= 0) frect(c, rect(cols_mark(k) - 6, y0, 2, y1 - y0), 0x3a73e6, 1);
}
void cols_header(CGContextRef c, const Cols *k, PRect bar, const char *const *lab) {
    double bh = 20 * PK;
    vgrad(c, rect(bar.x, bar.y, bar.w, bh), GR2(0xf2f4f7, 0xe3e7ec));
    hline(c, bar.x, bar.x + bar.w, bar.y + bh - 1, 0xc9ced6, 1);
    for (int s = 0; s < k->n; s++) {
        int i = k->ord[s];
        if (!lab[i]) continue;
        double hx = s ? k->b[s] - 4 : bar.x, x0 = s ? k->b[s] : bar.x + 10, x1 = s == k->n - 1 ? bar.x + bar.w : k->b[s + 1] - 4;
        if (G.drag == DRAG_COLMOVE && G.colm_tb == k->tb && G.colm_i == i) frect(c, rect(hx, bar.y, x1 - hx, bh - 1), 0x3a73e6, 0.16);
        if (s) vline(c, k->b[s] - 5, bar.y + 4 * PK, bar.y + bh - 4 * PK, 0xbfc6d0, 1);
        text_emb(c, PK != 1 ? FONT_ZSMALL_BOLD : FONT_SMALL_BOLD, lab[i], x0, bar.y + 14 * PK, x1 - x0 - 6, 0x5a6478, 0xffffff, 0.9, 1);
        if (s < k->nmov && k->nmov > 1) hot_add(rect(hx, bar.y, x1 - hx, bh), HOT_COLHDR, k->tb * 8 + i, 1);
    }
    for (int s = 0; s < k->n; s++) {
        int i = k->ord[s];
        if (G.drag != DRAG_COLMOVE || G.colm_tb != k->tb || G.colm_i != i || !lab[i] || fabs(G.colm_x - G.colm_x0) <= 4) continue;
        double hx = s ? k->b[s] - 4 : bar.x, x1 = s == k->n - 1 ? bar.x + bar.w : k->b[s + 1] - 4, dx = G.colm_x - G.colm_x0;
        PRect gh = rect(hx + dx, bar.y, x1 - hx, bh - 1);
        frect(c, gh, 0xdfe8f8, 0.92);
        hline(c, gh.x, gh.x + gh.w, gh.y + gh.h, 0x3a73e6, 1);
        text_trunc(c, PK != 1 ? FONT_ZSMALL_BOLD : FONT_SMALL_BOLD, lab[i], gh.x + 10, bar.y + 14 * PK, gh.w - 16, 0x1c3f80, 1);
    }
}
void split_edge(int tb, double x, double y0, double y1) { hot_add(rect(x - 3, y0, 7, y1 - y0), HOT_COLW, tb * 8, 1); }
double mono_trunc(CGContextRef c, double x, double base, const char *s, uint32_t col, double maxw) {
    size_t n = PAP_MIN(strlen(s), (size_t)2000);
    int64_t cols = 0, fit = (int64_t)PAP_MAX(1.0, maxw / G.cw);
    for (size_t i = 0; i < n; i++) cols += ((unsigned char)s[i] & 0xC0) != 0x80;
    mono_draw(c, FONT_MONO, x, base, s, (int)n, NULL, col, 0, fit, G.cw);
    if (cols > fit) trunc_note(c, x, base, (double)fit * G.cw, s);
    return (double)cols * G.cw;
}
void draw_icon(CGContextRef c, int ic, double cx, double cy, double s, uint32_t col, double a) {
    fillc(c, col, a);
    strokec(c, col, a);
    CGContextSetLineCap(c, kCGLineCapRound);
    CGContextSetLineJoin(c, kCGLineJoinRound);
    switch (ic) {
    case IC_PLAY:
        CGContextMoveToPoint(c, cx - s * 0.30, cy - s * 0.40);
        CGContextAddLineToPoint(c, cx + s * 0.42, cy);
        CGContextAddLineToPoint(c, cx - s * 0.30, cy + s * 0.40);
        CGContextClosePath(c);
        CGContextFillPath(c);
        break;
    case IC_PAUSE: {
        double w = s * 0.22, h = s * 0.74;
        CGPathRef p1 = rrect(rect(cx - s * 0.30, cy - h / 2, w, h), 1);
        CGPathRef p2 = rrect(rect(cx + s * 0.08, cy - h / 2, w, h), 1);
        CGContextAddPath(c, p1); CGContextAddPath(c, p2); CGContextFillPath(c);
        CGPathRelease(p1); CGPathRelease(p2);
        break;
    }
    case IC_STOP: {
        CGPathRef p = rrect(rect(cx - s * 0.32, cy - s * 0.32, s * 0.64, s * 0.64), 1.5);
        CGContextAddPath(c, p); CGContextFillPath(c); CGPathRelease(p);
        break;
    }
    case IC_BUG: {
        CGContextFillEllipseInRect(c, CGRectMake(cx - s * 0.23, cy - s * 0.18, s * 0.46, s * 0.60));
        CGContextFillEllipseInRect(c, CGRectMake(cx - s * 0.14, cy - s * 0.42, s * 0.28, s * 0.26));
        CGContextSetLineWidth(c, 1.4);
        for (int k = 0; k < 3; k++) {
            double yy = cy - s * 0.06 + k * s * 0.19;
            double dy = (k - 1) * s * 0.10;
            CGContextMoveToPoint(c, cx - s * 0.20, yy); CGContextAddLineToPoint(c, cx - s * 0.44, yy + dy);
            CGContextMoveToPoint(c, cx + s * 0.20, yy); CGContextAddLineToPoint(c, cx + s * 0.44, yy + dy);
        }
        CGContextMoveToPoint(c, cx - s * 0.08, cy - s * 0.40); CGContextAddLineToPoint(c, cx - s * 0.22, cy - s * 0.52);
        CGContextMoveToPoint(c, cx + s * 0.08, cy - s * 0.40); CGContextAddLineToPoint(c, cx + s * 0.22, cy - s * 0.52);
        CGContextStrokePath(c);
        break;
    }
    case IC_SIDEBAR: case IC_CONSOLE: {
        CGContextSetLineWidth(c, 1.2);
        PRect r = rect(cx - s * 0.48, cy - s * 0.38, s * 0.96, s * 0.76);
        CGPathRef p = rrect(r, 2);
        CGContextAddPath(c, p); CGContextStrokePath(c); CGPathRelease(p);
        if (ic == IC_SIDEBAR) CGContextFillRect(c, CGRectMake(G.side_right ? r.x + r.w * 0.66 : r.x, r.y, r.w * 0.34, r.h));
        else CGContextFillRect(c, CGRectMake(r.x, r.y + r.h * 0.62, r.w, r.h * 0.38));
        break;
    }
    case IC_MAP: {
        CGContextSetLineWidth(c, 1.1);
        double b = s * 0.26;
        CGContextStrokeRect(c, CGRectMake(cx - s * 0.48, cy - s * 0.36, b, b));
        CGContextStrokeRect(c, CGRectMake(cx + s * 0.22, cy - s * 0.48, b, b));
        CGContextStrokeRect(c, CGRectMake(cx + s * 0.22, cy + s * 0.2, b, b));
        CGContextMoveToPoint(c, cx - s * 0.48 + b, cy - s * 0.36 + b / 2);
        CGContextAddLineToPoint(c, cx + s * 0.22, cy - s * 0.48 + b / 2);
        CGContextMoveToPoint(c, cx - s * 0.48 + b, cy - s * 0.36 + b / 2);
        CGContextAddLineToPoint(c, cx + s * 0.22, cy + s * 0.2 + b / 2);
        CGContextStrokePath(c);
        break;
    }
    case IC_STEP_OVER: case IC_STEP_INTO: case IC_STEP_OUT: {
        CGContextSetLineWidth(c, 1.6);
        if (ic == IC_STEP_OVER) {
            CGContextAddArc(c, cx, cy + s * 0.05, s * 0.32, M_PI, 2 * M_PI, 0);
            CGContextStrokePath(c);
            CGContextMoveToPoint(c, cx + s * 0.32, cy + s * 0.20);
            CGContextAddLineToPoint(c, cx + s * 0.18, cy - s * 0.02);
            CGContextAddLineToPoint(c, cx + s * 0.46, cy - s * 0.02);
            CGContextClosePath(c);
            CGContextFillPath(c);
        } else {
            int up = ic == IC_STEP_OUT;
            double y0 = up ? cy + s * 0.30 : cy - s * 0.42, y1 = up ? cy - s * 0.30 : cy + s * 0.14;
            CGContextMoveToPoint(c, cx, y0); CGContextAddLineToPoint(c, cx, y1); CGContextStrokePath(c);
            double tip = up ? y1 - s * 0.10 : y1 + s * 0.12;
            CGContextMoveToPoint(c, cx - s * 0.17, y1); CGContextAddLineToPoint(c, cx + s * 0.17, y1);
            CGContextAddLineToPoint(c, cx, tip); CGContextClosePath(c); CGContextFillPath(c);
        }
        CGContextFillRect(c, CGRectMake(cx - s * 0.30, cy + s * 0.36, s * 0.60, 1.6));
        break;
    }
    case IC_SEARCH:
        CGContextSetLineWidth(c, 1.8);
        CGContextStrokeEllipseInRect(c, CGRectMake(cx - s * 0.40, cy - s * 0.40, s * 0.56, s * 0.56));
        CGContextMoveToPoint(c, cx + s * 0.08, cy + s * 0.08);
        CGContextAddLineToPoint(c, cx + s * 0.40, cy + s * 0.40);
        CGContextStrokePath(c);
        break;
    }
}
double btn_width(int ic, const char *label) {
    double w = 14;
    if (ic) w += 12;
    if (label) w += ui_text_width(FONT_SMALL_BOLD, label) + (ic ? 5 : 0);
    return PAP_MAX(w, 28);
}
double button(CGContextRef c, double x, double y, double h, int ic, const char *label, int style,
                     int enabled, int id, int arg) {
    double w = btn_width(ic, label);
    PRect r = rect(x, y, w, h);
    int pr = enabled && is_pressed(id, arg);
    CGPathRef shadow = rrect(rect(x, y + 1, w, h), 4);
    CGContextAddPath(c, shadow);
    fillc(c, 0xffffff, 0.55);
    CGContextFillPath(c);
    CGPathRelease(shadow);
    CGPathRef p = rrect(r, 4);
    uint32_t border, fg, sh;
    double sha, shy;
    if (style == BS_BLUE) {
        if (pr) vgrad_path(c, p, r, GR2(0x2c5fbf, 0x2350a8));
        else vgrad_path(c, p, r, GR4(0x8db2f2, 0x5d8fe7, 0x4479e0, 0x3269d6, 0.5));
        border = 0x1f4e9f; fg = 0xffffff; sh = 0x000000; sha = 0.35; shy = -1;
    } else if (style == BS_RED) {
        if (pr) vgrad_path(c, p, r, GR2(0xb02327, 0x951a1d));
        else vgrad_path(c, p, r, GR4(0xf3908f, 0xe25a5b, 0xd53e40, 0xc22d30, 0.5));
        border = 0x7c1a1c; fg = 0xffffff; sh = 0x000000; sha = 0.35; shy = -1;
    } else {
        if (pr) vgrad_path(c, p, r, GR2(0xbdbdbd, 0xa5a5a5));
        else vgrad_path(c, p, r, GR4(0xfdfdfd, 0xe9e9e9, 0xdadada, 0xc7c7c7, 0.5));
        border = 0x6f6f6f; fg = 0x3b3b3b; sh = 0xffffff; sha = 0.85; shy = 1;
    }
    if (!pr) {
        CGContextSaveGState(c);
        CGContextAddPath(c, p);
        CGContextClip(c);
        hline(c, x, x + w, y + 1, 0xffffff, style == BS_NORMAL ? 0.9 : 0.35);
        CGContextRestoreGState(c);
    }
    CGPathRelease(p);
    CGPathRef pb = rrect(rect(x + 0.5, y + 0.5, w - 1, h - 1), 3.5);
    CGContextAddPath(c, pb);
    strokec(c, border, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pb);
    CGContextSaveGState(c);
    if (!enabled) CGContextSetAlpha(c, 0.4);
    double cx = x + 7, cy = y + h / 2;
    if (ic) {
        double icx = label ? cx + 6 : x + w / 2;
        draw_icon(c, ic, icx, cy + shy, 11, sh, sha);
        draw_icon(c, ic, icx, cy, 11, fg, 1);
        cx += 17;
    }
    if (label) text_emb(c, FONT_SMALL_BOLD, label, ic ? cx : x + 7, y + h / 2 + 3.6, 0, fg, sh, sha, shy);
    CGContextRestoreGState(c);
    hot_add(r, id, arg, enabled);
    return w;
}
void draw_marker(CGContextRef c, PRect r, uint32_t top, uint32_t bot, uint32_t brd) {
    CGMutablePathRef p = CGPathCreateMutable();
    double tip = PAP_MIN(7.0, r.h / 2);
    CGPathMoveToPoint(p, NULL, r.x + 2, r.y);
    CGPathAddLineToPoint(p, NULL, r.x + r.w - tip, r.y);
    CGPathAddLineToPoint(p, NULL, r.x + r.w, r.y + r.h / 2);
    CGPathAddLineToPoint(p, NULL, r.x + r.w - tip, r.y + r.h);
    CGPathAddLineToPoint(p, NULL, r.x + 2, r.y + r.h);
    CGPathAddArcToPoint(p, NULL, r.x, r.y + r.h, r.x, r.y + r.h - 2, 2);
    CGPathAddLineToPoint(p, NULL, r.x, r.y + 2);
    CGPathAddArcToPoint(p, NULL, r.x, r.y, r.x + 2, r.y, 2);
    CGPathCloseSubpath(p);
    vgrad_path(c, p, r, GR2(top, bot));
    CGContextAddPath(c, p);
    strokec(c, brd, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
}
double text_wrap(CGContextRef c, int font, const char *s, double x, double y, double w, double lh, uint32_t col) {
    char line[1024];
    int ln = 0;
    for (const char *p = s; *p;) {
        const char *e = p;
        while (*e && *e != ' ' && *e != '\n') e++;
        char cand[1024];
        int cl = snprintf(cand, sizeof(cand), "%.*s%s%.*s", ln, line, ln ? " " : "", (int)(e - p), p);
        if (ln && ui_text_width(font, cand) > w) {
            line[ln] = 0;
            if (c) text(c, font, line, x, y, col, 1);
            y += lh;
            ln = snprintf(line, sizeof(line), "%.*s", (int)(e - p), p);
        } else {
            ln = PAP_MIN(cl, (int)sizeof(line) - 1);
            memcpy(line, cand, (size_t)ln);
        }
        if (*e == '\n' && ln) { line[ln] = 0; if (c) text(c, font, line, x, y, col, 1); y += lh; ln = 0; }
        p = *e ? e + 1 : e;
    }
    if (ln) { line[ln] = 0; if (c) text(c, font, line, x, y, col, 1); y += lh; }
    return y;
}
double segmented_tabs(CGContextRef c, double x, double y, double h, const char **labels, const int *ids, int n, int sel, int hot_id, double maxw) {
    double ws[16], tot = 0;
    n = PAP_MIN(n, 16);
    for (int i = 0; i < n; i++) { ws[i] = ui_text_width(FONT_SMALL_BOLD, labels[i]) + 22; tot += ws[i]; }
    if (tot > maxw && tot > 0) {
        double k = maxw / tot;
        tot = 0;
        for (int i = 0; i < n; i++) { ws[i] = PAP_MAX(34.0, floor(ws[i] * k)); tot += ws[i]; }
    }
    PRect all = rect(x, y, tot, h);
    CGPathRef sh = rrect(rect(x, y + 1, all.w, h), 5);
    CGContextAddPath(c, sh);
    fillc(c, 0xffffff, 0.55);
    CGContextFillPath(c);
    CGPathRelease(sh);
    CGPathRef p = rrect(all, 5);
    vgrad_path(c, p, all, GR2(0xfdfdfd, 0xdcdcdc));
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    double sx = x;
    for (int i = 0; i < n; i++) {
        PRect s = rect(sx, y, ws[i], h);
        int id = ids ? ids[i] : i, on = id == sel;
        if (on) vgrad(c, s, GR4(0x7aa7ee, 0x4f86e3, 0x3b74dc, 0x2f66d2, 0.5));
        if (i > 0) vline(c, s.x, y, y + h, 0x8f8f8f, 1);
        double lw = PAP_MIN(ui_text_width(FONT_SMALL_BOLD, labels[i]), ws[i] - 8);
        if (on) text_emb(c, FONT_SMALL_BOLD, labels[i], s.x + (ws[i] - lw) / 2, y + h / 2 + 4, ws[i] - 8, 0xffffff, 0x000000, 0.3, -1);
        else text_emb(c, FONT_SMALL_BOLD, labels[i], s.x + (ws[i] - lw) / 2, y + h / 2 + 4, ws[i] - 8, 0x555555, 0xffffff, 0.9, 1);
        hot_add(s, hot_id, id, 1);
        sx += ws[i];
    }
    CGContextRestoreGState(c);
    CGPathRef pb = rrect(rect(all.x + 0.5, all.y + 0.5, all.w - 1, all.h - 1), 4.5);
    CGContextAddPath(c, pb);
    strokec(c, 0x777777, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pb);
    CGPathRelease(p);
    return tot;
}
void small_button(CGContextRef c, PRect br, const char *label, int id, int arg) {
    int pr = is_pressed(id, arg);
    CGPathRef p = rrect(br, 5);
    if (pr) vgrad_path(c, p, br, GR2(0xbdbdbd, 0xa5a5a5));
    else vgrad_path(c, p, br, GR4(0xfdfdfd, 0xe9e9e9, 0xdadada, 0xc7c7c7, 0.5));
    CGPathRelease(p);
    CGPathRef pb = rrect(rect(br.x + 0.5, br.y + 0.5, br.w - 1, br.h - 1), 4.5);
    CGContextAddPath(c, pb);
    strokec(c, 0x777777, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pb);
    double lw = ui_text_width(FONT_SMALL_BOLD, label);
    text_emb(c, FONT_SMALL_BOLD, label, br.x + (br.w - lw) / 2, br.y + br.h / 2 + 4, 0, 0x444444, 0xffffff, 0.9, 1);
    hot_add(br, id, arg, 1);
}
void section_header(CGContextRef c, PRect r, const char *t) {
    vgrad(c, rect(r.x, r.y, r.w, 20), GR2(0xf2f4f7, 0xe3e7ec));
    hline(c, r.x, r.x + r.w, r.y + 19, 0xc9ced6, 1);
    text_emb(c, FONT_SMALL_BOLD, t, r.x + 10, r.y + 14, r.w - 20, 0x5a6478, 0xffffff, 0.9, 1);
}
void seg_buttons(CGContextRef c, double *x, double y, const char *const *labels, const int *args, int n, int sel, int hot) {
    double tot = 0, ws[8];
    for (int i = 0; i < n; i++) { ws[i] = ui_text_width(FONT_SMALL_BOLD, labels[i]) + 16; tot += ws[i]; }
    PRect all = rect(*x, y, tot, 22);
    CGPathRef p = rrect(all, 5);
    vgrad_path(c, p, all, GR2(0xfdfdfd, 0xdcdcdc));
    CGContextSaveGState(c);
    CGContextAddPath(c, p);
    CGContextClip(c);
    double sx = *x;
    for (int i = 0; i < n; i++) {
        PRect s = rect(sx, y, ws[i], 22);
        int on = args[i] == sel;
        if (on) vgrad(c, s, GR4(0x7aa7ee, 0x4f86e3, 0x3b74dc, 0x2f66d2, 0.5));
        if (i) vline(c, s.x, y, y + 22, 0x8f8f8f, 1);
        text(c, FONT_SMALL_BOLD, labels[i], s.x + 8, y + 15, on ? 0xffffff : 0x444444, 1);
        hot_add(s, hot, args[i], 1);
        sx += ws[i];
    }
    CGContextRestoreGState(c);
    CGContextAddPath(c, p);
    strokec(c, 0x777777, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(p);
    *x += tot + 8;
}
void sev_icon(CGContextRef c, int sev, double x, double y) {
    if (sev == 1) {
        fillc(c, 0xe0453a, 1);
        CGContextFillEllipseInRect(c, CGRectMake(x, y, 12, 12));
        strokec(c, 0xffffff, 1);
        CGContextSetLineWidth(c, 1.5);
        CGContextMoveToPoint(c, x + 3.8, y + 3.8); CGContextAddLineToPoint(c, x + 8.2, y + 8.2);
        CGContextMoveToPoint(c, x + 8.2, y + 3.8); CGContextAddLineToPoint(c, x + 3.8, y + 8.2);
        CGContextStrokePath(c);
    } else if (sev == 2) {
        fillc(c, 0xe0a100, 1);
        CGContextMoveToPoint(c, x + 6, y); CGContextAddLineToPoint(c, x + 12.5, y + 11.5); CGContextAddLineToPoint(c, x - 0.5, y + 11.5);
        CGContextClosePath(c);
        CGContextFillPath(c);
        frect(c, rect(x + 5.3, y + 3.5, 1.4, 4.5), 0xffffff, 1);
        frect(c, rect(x + 5.3, y + 9, 1.4, 1.4), 0xffffff, 1);
    } else {
        fillc(c, 0x4a86e8, 1);
        CGContextFillEllipseInRect(c, CGRectMake(x, y, 12, 12));
        frect(c, rect(x + 5.3, y + 2.6, 1.5, 1.5), 0xffffff, 1);
        frect(c, rect(x + 5.3, y + 5, 1.5, 4.6), 0xffffff, 1);
    }
}
void disclosure(CGContextRef c, double x, double y, int open) {
    fillc(c, 0x6a7690, 1);
    if (open) { CGContextMoveToPoint(c, x, y + 3); CGContextAddLineToPoint(c, x + 9, y + 3); CGContextAddLineToPoint(c, x + 4.5, y + 9); }
    else { CGContextMoveToPoint(c, x + 2, y + 1); CGContextAddLineToPoint(c, x + 2, y + 11); CGContextAddLineToPoint(c, x + 8, y + 6); }
    CGContextClosePath(c);
    CGContextFillPath(c);
}
void fmt_bytes(char *o, size_t cap, double b) {
    if (b >= 1e9) snprintf(o, cap, "%.2f GB", b / 1e9);
    else if (b >= 1e6) snprintf(o, cap, "%.1f MB", b / 1e6);
    else snprintf(o, cap, "%.0f KB", b / 1e3);
}
void draw_tip(CGContextRef c) {
    NO_TRUNC = 1;
    double w = PAP_MIN(ui_text_width(FONT_UI, G.tip_text) + 24, PAP_MIN(640.0, G.w - 40));
    double h = text_wrap(NULL, FONT_UI, G.tip_text, 0, 0, w - 24, 17, 0) + 12;
    double x = PAP_MIN(G.hover_x + 12, G.w - w - 8), y = G.hover_y + 20;
    if (y + h > G.h - 8) y = PAP_MAX(4.0, G.hover_y - h - 8);
    PRect pr = rect(x, y, w, h);
    CGContextSaveGState(c);
    CGColorRef shc = CGColorCreateGenericRGB(0, 0, 0, 0.35);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 3), 8, shc);
    CGPathRef pp = rrect(pr, 5);
    CGContextAddPath(c, pp);
    fillc(c, 0xfffdf3, 1);
    CGContextFillPath(c);
    CGContextRestoreGState(c);
    CGColorRelease(shc);
    CGContextAddPath(c, pp);
    strokec(c, 0xb9b39a, 1);
    CGContextSetLineWidth(c, 1);
    CGContextStrokePath(c);
    CGPathRelease(pp);
    CGContextSaveGState(c);
    CGContextClipToRect(c, cgr(rect(x + 4, y, w - 8, h)));
    text_wrap(c, FONT_UI, G.tip_text, x + 12, y + 18, w - 24, 17, 0x1d1d1d);
    CGContextRestoreGState(c);
    NO_TRUNC = 0;
}
