#include "ui.h"
#include "appint.h"
static const int DN[DOCK_COUNT] = { 3, 2, 4, 2 };
static const Dock DEF[DOCK_COUNT] = {
    { 1, { 3 }, { { 0, 1, 2 } }, { 1 }, { { 0.33, 0.17, 0.50 } } },
    { 1, { 2 }, { { 0, 1 } }, { 1 }, { { 0.30, 0.70 } } },
    { 3, { 2, 1, 1 }, { { 0, 1 }, { 2 }, { 3 } }, { 0.45, 0.20, 0.35 }, { { 0.5, 0.5 }, { 1 }, { 1 } } },
    { 1, { 2 }, { { 0, 1 } }, { 1 }, { { 0.2, 0.8 } } },
};
static const Dock NARROW_GIT = { 2, { 2, 1 }, { { 0, 1 }, { 2 } }, { 0.45, 0.55 }, { { 0.6, 0.4 }, { 1 } } };
static Dock D[DOCK_COUNT];
static int CUSTOM[DOCK_COUNT];
static PRect CELL[DOCK_COUNT][DOCK_MAXR][DOCK_MAXC], AREA[DOCK_COUNT];
static struct { int mode, k, id, i, j, ti, tj, side; double x0, y0, a0, b0; } DR = { 0, 0, -1, 0, 0, -1, -1, 0, 0, 0, 0, 0 };
static int dock_ok(const Dock *d, int n) {
    int seen[DOCK_MAXR * DOCK_MAXC] = { 0 }, cnt = 0;
    if (d->nr < 1 || d->nr > DOCK_MAXR) return 0;
    for (int i = 0; i < d->nr; i++) {
        if (d->nc[i] < 1 || d->nc[i] > DOCK_MAXC || d->rh[i] <= 0) return 0;
        for (int j = 0; j < d->nc[i]; j++) {
            int id = d->id[i][j];
            if (id < 0 || id >= n || seen[id]++ || d->cw[i][j] <= 0) return 0;
            cnt++;
        }
    }
    return cnt == n;
}
static Dock *dock_of(int k, double w) {
    if (!CUSTOM[k] || !dock_ok(&D[k], DN[k])) D[k] = k == DOCK_GIT && w < 560 ? NARROW_GIT : DEF[k];
    return &D[k];
}
const Dock *dock_get(int k) { return k >= 0 && k < DOCK_COUNT ? &D[k] : NULL; }
static void grip(CGContextRef c, double x, double y) {
    fillc(c, 0x9aa3b2, 1);
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 3; b++) CGContextFillEllipseInRect(c, CGRectMake(x + a * 4, y + b * 4, 2, 2));
}
void dock_draw(CGContextRef c, PRect r, int k, const Sect *s, const void *ctx) {
    Dock *d = dock_of(k, r.w);
    AREA[k] = r;
    double y = r.y;
    for (int i = 0; i < d->nr; i++) {
        double h = i == d->nr - 1 ? r.y + r.h - y : floor(r.h * d->rh[i]), x = r.x;
        for (int j = 0; j < d->nc[i]; j++) {
            double w = j == d->nc[i] - 1 ? r.x + r.w - x : floor(r.w * d->cw[i][j]);
            PRect cell = rect(x, y, w - (j < d->nc[i] - 1), h - (i < d->nr - 1));
            const Sect *t = &s[d->id[i][j]];
            CELL[k][i][j] = cell;
            section_header(c, rect(cell.x, cell.y, cell.w, 20), t->title);
            hot_add(rect(cell.x, cell.y, cell.w, 20), HOT_SECT, k * 16 + d->id[i][j], 1);
            if (t->btn) {
                text(c, FONT_UI_BOLD, t->btn, cell.x + cell.w - 20, cell.y + 15, 0x3b74dc, 1);
                hot_add(rect(cell.x + cell.w - 26, cell.y, 26, 20), t->bhot, t->barg, 1);
            } else grip(c, cell.x + cell.w - 16, cell.y + 5);
            CGContextSaveGState(c);
            CGContextClipToRect(c, CGRectMake(cell.x, cell.y + 20, cell.w, cell.h - 20));
            t->draw(c, rect(cell.x, cell.y + 20, cell.w, cell.h - 20), ctx);
            CGContextRestoreGState(c);
            if (j < d->nc[i] - 1) {
                vline(c, x + w - 1, y, y + h, 0xb5bcc6, 1);
                hot_add(rect(x + w - 4, y, 7, h), HOT_DOCKV, k * 100 + i * 10 + j, 1);
            }
            x += w;
        }
        if (i < d->nr - 1) {
            hline(c, r.x, r.x + r.w, y + h - 1, 0xb5bcc6, 1);
            hot_add(rect(r.x, y + h - 4, r.w, 7), HOT_DOCKH, k * 100 + i, 1);
        }
        y += h;
    }
    if (DR.mode != 1 || DR.k != k || DR.ti < 0) return;
    PRect t = CELL[k][DR.ti][DR.tj];
    PRect m = DR.side == 0 ? rect(t.x, t.y, t.w / 2, t.h) : DR.side == 1 ? rect(t.x + t.w / 2, t.y, t.w / 2, t.h) : DR.side == 2 ? rect(t.x, t.y, t.w, t.h / 2) : rect(t.x, t.y + t.h / 2, t.w, t.h / 2);
    frect(c, m, 0x3a73e6, 0.18);
    CGContextAddRect(c, CGRectMake(m.x + 1, m.y + 1, m.w - 2, m.h - 2));
    strokec(c, 0x3a73e6, 0.9);
    CGContextSetLineWidth(c, 2);
    CGContextStrokePath(c);
}
static void find(const Dock *d, int id, int *ri, int *rj) {
    *ri = *rj = -1;
    for (int i = 0; i < d->nr; i++)
        for (int j = 0; j < d->nc[i]; j++)
            if (d->id[i][j] == id) { *ri = i; *rj = j; }
}
void dock_press(int hot, int arg, double x, double y) {
    DR.x0 = x;
    DR.y0 = y;
    DR.ti = -1;
    if (hot == HOT_SECT) { DR.mode = 1; DR.k = arg / 16; DR.id = arg % 16; return; }
    DR.k = arg / 100;
    DR.i = arg % 100 / 10;
    DR.j = arg % 10;
    Dock *d = &D[DR.k];
    DR.mode = hot == HOT_DOCKV ? 2 : 3;
    DR.a0 = DR.mode == 2 ? d->cw[DR.i][DR.j] : d->rh[DR.i];
    DR.b0 = DR.mode == 2 ? d->cw[DR.i][DR.j + 1] : d->rh[DR.i + 1];
}
void dock_drag(double x, double y) {
    Dock *d = &D[DR.k];
    PRect a = AREA[DR.k];
    if (DR.mode == 2 || DR.mode == 3) {
        double span = DR.mode == 2 ? a.w : a.h, dv = (DR.mode == 2 ? x - DR.x0 : y - DR.y0) / PAP_MAX(span, 1.0), lo = 60.0 / PAP_MAX(span, 1.0);
        dv = PAP_CLAMP(dv, lo - DR.a0, DR.b0 - lo);
        if (DR.a0 + dv < lo || DR.b0 - dv < lo) return;
        if (DR.mode == 2) { d->cw[DR.i][DR.j] = DR.a0 + dv; d->cw[DR.i][DR.j + 1] = DR.b0 - dv; }
        else { d->rh[DR.i] = DR.a0 + dv; d->rh[DR.i + 1] = DR.b0 - dv; }
        CUSTOM[DR.k] = 1;
        return;
    }
    DR.ti = -1;
    if (DR.mode != 1 || hypot(x - DR.x0, y - DR.y0) < 6) return;
    for (int i = 0; i < d->nr; i++)
        for (int j = 0; j < d->nc[i]; j++) {
            PRect t = CELL[DR.k][i][j];
            if (!in_rect(t, x, y) || d->id[i][j] == DR.id) continue;
            double e[4] = { (x - t.x) / t.w, (t.x + t.w - x) / t.w, (y - t.y) / t.h, (t.y + t.h - y) / t.h };
            int s = 0;
            for (int q = 1; q < 4; q++) if (e[q] < e[s]) s = q;
            DR.ti = i;
            DR.tj = j;
            DR.side = s;
        }
}
static void drop_cell(Dock *d, int i, int j) {
    double w = d->cw[i][j];
    for (int q = j; q < d->nc[i] - 1; q++) { d->id[i][q] = d->id[i][q + 1]; d->cw[i][q] = d->cw[i][q + 1]; }
    d->nc[i]--;
    if (d->nc[i]) {
        for (int q = 0; q < d->nc[i]; q++) d->cw[i][q] /= 1 - w;
        return;
    }
    double h = d->rh[i];
    for (int q = i; q < d->nr - 1; q++) {
        d->nc[q] = d->nc[q + 1];
        d->rh[q] = d->rh[q + 1];
        memcpy(d->id[q], d->id[q + 1], sizeof(d->id[q]));
        memcpy(d->cw[q], d->cw[q + 1], sizeof(d->cw[q]));
    }
    d->nr--;
    for (int q = 0; q < d->nr; q++) d->rh[q] /= 1 - h;
}
static int dock_move(Dock *d, int id, int target, int side) {
    int si, sj, ti, tj;
    find(d, id, &si, &sj);
    if (si < 0 || id == target) return 0;
    drop_cell(d, si, sj);
    find(d, target, &ti, &tj);
    if (ti < 0) return 0;
    if (side < 2) {
        if (d->nc[ti] >= DOCK_MAXC) return 0;
        int at = tj + (side == 1);
        double w = d->cw[ti][tj] / 2;
        d->cw[ti][tj] = w;
        for (int q = d->nc[ti]; q > at; q--) { d->id[ti][q] = d->id[ti][q - 1]; d->cw[ti][q] = d->cw[ti][q - 1]; }
        d->id[ti][at] = (signed char)id;
        d->cw[ti][at] = w;
        d->nc[ti]++;
        return 1;
    }
    if (d->nr >= DOCK_MAXR) return 0;
    int at = ti + (side == 3);
    double h = d->rh[ti] / 2;
    d->rh[ti] = h;
    for (int q = d->nr; q > at; q--) {
        d->nc[q] = d->nc[q - 1];
        d->rh[q] = d->rh[q - 1];
        memcpy(d->id[q], d->id[q - 1], sizeof(d->id[q]));
        memcpy(d->cw[q], d->cw[q - 1], sizeof(d->cw[q]));
    }
    d->nc[at] = 1;
    d->id[at][0] = (signed char)id;
    d->cw[at][0] = 1;
    d->rh[at] = h;
    d->nr++;
    return 1;
}
int dock_release(void) {
    int moved = 0;
    if (DR.mode == 1 && DR.ti >= 0) {
        Dock t = D[DR.k];
        moved = dock_move(&t, DR.id, D[DR.k].id[DR.ti][DR.tj], DR.side) && dock_ok(&t, DN[DR.k]);
        if (moved) { D[DR.k] = t; CUSTOM[DR.k] = 1; }
    }
    int any = moved || DR.mode == 2 || DR.mode == 3;
    DR.mode = 0;
    DR.ti = -1;
    return any;
}
void dock_reset(int k) {
    if (k < 0 || k >= DOCK_COUNT) return;
    CUSTOM[k] = 0;
}
int dock_menu(int arg, double x, double y) {
    MItem m[] = { { "Reset Layout", 1, 1 } };
    if (pop_menu(m, 1, x, y) != 1) return 0;
    dock_reset(arg / 16);
    return 1;
}
void dock_save(JBuf *b) {
    jb_raw(b, ",\"dock\":[");
    for (int k = 0; k < DOCK_COUNT; k++) {
        const Dock *d = &D[k];
        jb_raw(b, k ? ",[" : "[");
        jb_int(b, CUSTOM[k] && dock_ok(d, DN[k]) ? d->nr : 0);
        for (int i = 0; i < DOCK_MAXR; i++) { jb_raw(b, ","); jb_int(b, d->nc[i]); jb_raw(b, ","); jb_num(b, d->rh[i]); }
        for (int i = 0; i < DOCK_MAXR; i++)
            for (int j = 0; j < DOCK_MAXC; j++) { jb_raw(b, ","); jb_int(b, d->id[i][j]); jb_raw(b, ","); jb_num(b, d->cw[i][j]); }
        jb_raw(b, "]");
    }
    jb_raw(b, "]");
}
void dock_load(const JVal *v) {
    for (int k = 0; k < DOCK_COUNT && k < (int)jlen(v); k++) {
        const JVal *a = jat(v, (size_t)k);
        Dock d = { 0 };
        size_t p = 0;
        double f[1 + DOCK_MAXR * 2 + DOCK_MAXR * DOCK_MAXC * 2];
        for (; p < PAP_COUNTOF(f); p++) { const JVal *e = jat(a, p); f[p] = e && e->t == J_NUM ? e->num : -1; }
        d.nr = (int)f[0];
        for (int i = 0; i < DOCK_MAXR; i++) { d.nc[i] = (int)f[1 + i * 2]; d.rh[i] = f[2 + i * 2]; }
        for (int i = 0; i < DOCK_MAXR; i++)
            for (int j = 0; j < DOCK_MAXC; j++) { d.id[i][j] = (signed char)f[9 + (i * DOCK_MAXC + j) * 2]; d.cw[i][j] = f[10 + (i * DOCK_MAXC + j) * 2]; }
        CUSTOM[k] = d.nr > 0 && dock_ok(&d, DN[k]);
        if (CUSTOM[k]) D[k] = d;
    }
}
