#include "appint.h"
static void on_lsp_items(void *ctx, CItem *items, int n);
static int LSP_DUP;
static void comp_request(Doc *d);
void snip_end(void) { SN.d = NULL; SN.n = 0; }
static SnipStop *snip_active_at(uint64_t p) {
    for (int i = 0; i < SN.n; i++) if (SN.st[i].num == SN.cur && SN.st[i].a <= p && p <= SN.st[i].b) return &SN.st[i];
    return NULL;
}
void snip_adjust_insert(Doc *d, uint64_t p, uint64_t n) {
    if (SN.d != d || !SN.n) return;
    SnipStop *act = snip_active_at(p);
    for (int i = 0; i < SN.n; i++) {
        SnipStop *s = &SN.st[i];
        if (s == act) { s->b += n; continue; }
        if (act ? s->a >= p : s->a > p) { s->a += n; s->b += n; }
        else if (s->b > p || (!act && s->b == p)) s->b += n;
    }
}
void snip_adjust_delete(Doc *d, uint64_t a, uint64_t b) {
    if (SN.d != d || !SN.n) return;
    uint64_t k = b - a;
    for (int i = 0; i < SN.n; i++) {
        SnipStop *s = &SN.st[i];
        s->a = s->a <= a ? s->a : s->a >= b ? s->a - k : a;
        s->b = s->b <= a ? s->b : s->b >= b ? s->b - k : a;
    }
}
static void snip_push(int num, uint64_t a, uint64_t b) {
    PAP_GROW(SN.st, SN.cap, SN.n + 1);
    SN.st[SN.n++] = (SnipStop){ num, a, b };
}
static void snip_select(Doc *d, int num) {
    SN.cur = num;
    mc_clear(d);
    int first = 1;
    for (int i = 0; i < SN.n; i++) {
        if (SN.st[i].num != num) continue;
        if (first) { d->anchor = SN.st[i].a; d->cur = SN.st[i].b; first = 0; }
        else mc_add(d, SN.st[i].b, SN.st[i].a);
    }
    d->want_col = -1;
    ensure_visible(d);
}
static int snip_next_num(int num, int back) {
    int best = -1;
    for (int i = 0; i < SN.n; i++) {
        int k = SN.st[i].num;
        int ok, kk = k ? k : 1000, nn = num ? num : 1000, bb = best < 0 ? -1 : (best ? best : 1000);
        ok = back ? kk < nn && (best < 0 || kk > bb) : kk > nn && (best < 0 || kk < bb);
        if (ok) best = k;
    }
    return best;
}
static void snip_expand(Doc *d, const LSnip *sp, uint64_t a, uint64_t b) {
    uint64_t ls = doc_line_start(d, doc_line_of(d, a));
    char ind[256];
    int il = 0;
    while (ls + (uint64_t)il < a && il < 255) {
        int c = doc_byte(d, ls + (uint64_t)il);
        if (c != ' ' && c != '\t') break;
        ind[il++] = (char)c;
    }
    int un;
    const char *unit = indent_unit(d, &un);
    char *defs[100] = { 0 };
    const char *body = sp->body;
    for (const char *p = body; *p; p++) {
        if (*p == '\\' && p[1]) { p++; continue; }
        if (p[0] == '$' && p[1] == '{' && isdigit((unsigned char)p[2])) {
            char *e;
            long num = strtol(p + 2, &e, 10);
            if (*e == ':' && num >= 0 && num < 100 && !defs[num]) {
                Str t = { 0 };
                const char *q = e + 1;
                while (*q && *q != '}') { if (*q == '\\' && q[1]) q++; str_catn(&t, q, 1); q++; }
                defs[num] = t.s ? t.s : xstrdup("");
            }
        }
    }
    Str out = { 0 };
    SN.n = 0;
    str_catn(&out, "", 0);
    for (const char *p = body; *p;) {
        if (*p == '\\' && p[1]) {
            char c = p[1];
            if (c == 'n') { str_catn(&out, "\n", 1); str_catn(&out, ind, (size_t)il); }
            else if (c == 't') str_catn(&out, unit, (size_t)un);
            else str_catn(&out, &c, 1);
            p += 2;
            continue;
        }
        if (*p == '$' && (isdigit((unsigned char)p[1]) || (p[1] == '{' && isdigit((unsigned char)p[2])))) {
            int br = p[1] == '{';
            char *e;
            long num = strtol(p + 1 + br, &e, 10);
            if (br) { while (*e && *e != '}') { if (*e == '\\' && e[1]) e++; e++; } if (*e == '}') e++; }
            if (num < 0 || num >= 100) num = 0;
            const char *dv = defs[num] ? defs[num] : "";
            uint64_t s0 = out.n;
            str_cat(&out, dv);
            snip_push((int)num, s0, out.n);
            p = e;
            continue;
        }
        if (*p == '\n') { str_catn(&out, "\n", 1); str_catn(&out, ind, (size_t)il); }
        else str_catn(&out, p, 1);
        p++;
    }
    for (int i = 0; i < 100; i++) free(defs[i]);
    int n = SN.n;
    SnipStop *rel = n ? xmalloc(sizeof(SnipStop) * (size_t)n) : NULL;
    if (n) memcpy(rel, SN.st, sizeof(SnipStop) * (size_t)n);
    snip_end();
    mc_clear(d);
    d->anchor = a;
    d->cur = b;
    ed_replace_sel(d, out.s, out.n, CO_NONE);
    int has0 = 0, has1 = 0;
    for (int i = 0; i < n; i++) { snip_push(rel[i].num, a + rel[i].a, a + rel[i].b); if (rel[i].num) has1 = 1; else has0 = 1; }
    free(rel);
    free(out.s);
    if (!has0) snip_push(0, a + out.n, a + out.n);
    if (!has1) {
        for (int i = 0; i < SN.n; i++) if (!SN.st[i].num) { d->cur = d->anchor = SN.st[i].a; break; }
        snip_end();
        ensure_visible(d);
        return;
    }
    SN.d = d;
    int lo = 1000;
    for (int i = 0; i < SN.n; i++) if (SN.st[i].num && SN.st[i].num < lo) lo = SN.st[i].num;
    snip_select(d, lo);
}
int snip_tab(Doc *d, int back) {
    if (SN.d == d && SN.n) {
        uint64_t lo = UINT64_MAX, hi = 0;
        for (int i = 0; i < SN.n; i++) { lo = PAP_MIN(lo, SN.st[i].a); hi = PAP_MAX(hi, SN.st[i].b); }
        if (d->cur >= lo && d->cur <= hi) {
            int nx = snip_next_num(SN.cur, back);
            if (nx < 0) { if (back) return 1; nx = 0; }
            if (nx == 0) {
                for (int i = 0; i < SN.n; i++) if (!SN.st[i].num) { mc_clear(d); d->cur = d->anchor = SN.st[i].a; break; }
                snip_end();
                ensure_visible(d);
                return 1;
            }
            snip_select(d, nx);
            return 1;
        }
        snip_end();
    }
    if (back || has_sel(d) || d->nx) return 0;
    const Lang *L = lang_get(d->lang);
    if (!L->nsnip) return 0;
    uint64_t st = ident_start(d, d->cur);
    if (st >= d->cur || d->cur - st > 60) return 0;
    char w[64];
    int wn = (int)doc_read(d, st, d->cur - st, w);
    const LSnip *sp = lang_snippet(L, w, (size_t)wn);
    if (!sp) return 0;
    snip_expand(d, sp, st, d->cur);
    return 1;
}
void comp_close(void) {
    citems_free(G.comp, G.ncomp);
    citems_free(G.comp_lsp, G.ncomp_lsp);
    G.comp = G.comp_lsp = NULL;
    G.ncomp = G.ncomp_lsp = 0;
    G.comp_open = 0;
    G.comp_pending = 0;
    G.comp_token++;
}
int comp_score(const char *cand, const char *pre, int pn) {
    if (!pn) return 500;
    if (!strncasecmp(cand, pre, (size_t)pn)) return 1000 + (strncmp(cand, pre, (size_t)pn) ? 0 : 50) - (int)PAP_MIN(strlen(cand), (size_t)40);
    int qi = 0, last = -1, sc = 600;
    for (int i = 0; cand[i] && qi < pn; i++)
        if (tolower((unsigned char)cand[i]) == tolower((unsigned char)pre[qi])) {
            if (last >= 0) sc -= PAP_MIN(i - last - 1, 10);
            last = i;
            qi++;
        }
    return qi == pn ? sc - (int)PAP_MIN(strlen(cand), (size_t)40) : -1;
}
static void comp_api(CList *l, const ApiCtx *ac, const char *pre, int pn) {
    for (int s = 0; s < ac->n; s++) {
        int lo, cnt = api_range(ac->s[s].set, ac->s[s].scope, &lo);
        for (int i = lo; i < lo + cnt && l->n < 200; i++) {
            const ApiEnt *e = api_ent(ac->s[s].set, i);
            if (pn && (tolower((unsigned char)e->name[0]) != tolower((unsigned char)pre[0]) || !strcmp(e->name, pre))) continue;
            int sc = comp_score(e->name, pre, pn), k = tolower((unsigned char)e->kind);
            if (sc < 0) continue;
            int kind = k == 'f' ? CK_FUNC : k == 't' ? CK_TYPE : k == 'c' ? CK_CONST : k == 'v' ? CK_VAR : k == 'd' ? CK_FIELD : k == 'p' ? CK_MODULE : CK_OTHER;
            CItem *it = clist_add(l, e->name, e->name, e->sig, kind, sc + (isupper((unsigned char)e->kind) ? 100 : 40), 0);
            if (it) { it->doc = e->doc; it->snippet = k == 'f' ? 2 : 0; }
        }
    }
}
static int in_text(const char *t, size_t n, const char *w, uint64_t skip) {
    size_t wl = strlen(w);
    for (const char *p = t; wl && wl < 96 && (p = memmem(p, n - (size_t)(p - t), w, wl)) != NULL; p++) {
        size_t o = (size_t)(p - t);
        if (o != skip && !(o && is_idc((unsigned char)t[o - 1])) && !(o + wl < n && is_idc((unsigned char)t[o + wl]))) return 1;
    }
    return 0;
}
static void comp_rebuild(void) {
    Doc *d = G.comp_doc;
    if (!d || d != app_doc() || d->cur < G.comp_start || d->cur - G.comp_start > 120) { comp_close(); return; }
    char pre[128];
    int pn = (int)doc_read(d, G.comp_start, d->cur - G.comp_start, pre);
    pre[pn] = 0;
    int pc = G.comp_start ? doc_byte(d, G.comp_start - 1) : -1, pc2 = G.comp_start > 1 ? doc_byte(d, G.comp_start - 2) : -1;
    int member = lsp_active(d) && (pc == '.' || (pc == '>' && pc2 == '-') || (pc == ':' && pc2 == ':'));
    ApiCtx ac;
    int api = api_ctx(d, G.comp_start, &ac) > 0, own = api && !lsp_active(d);
    if (own && ac.member == 1) member = 1;
    CList l = { 0 };
    LSP_DUP = 0;
    uint64_t wa = d->cur > (512u << 10) ? d->cur - (512u << 10) : 0, wb = PAP_MIN(d->len, d->cur + (512u << 10));
    char *win = pn >= 1 ? doc_text(d, wa, wb) : NULL;
    if (!member) {
        const Lang *SL = lang_get(d->lang);
        for (int i = 0; i < SL->nsnip && pn >= 1; i++) {
            int sc = comp_score(SL->snip[i].trigger, pre, pn);
            if (sc < 900) continue;
            int exact = (int)strlen(SL->snip[i].trigger) == pn && !strncmp(SL->snip[i].trigger, pre, (size_t)pn);
            char det[72];
            int k = 0, inph = 0;
            for (const char *q = SL->snip[i].body; *q && k < 60; q++) {
                if (*q == '\\' && q[1]) {
                    q++;
                    if (*q == 'n' || *q == 't') { if (k && det[k - 1] != ' ') det[k++] = ' '; }
                    else det[k++] = *q;
                    continue;
                }
                if (*q == '$' && q[1] == '{') {
                    q += 2;
                    while (isdigit((unsigned char)*q)) q++;
                    if (*q == ':') inph = 1;
                    else if (*q != '}') q--;
                    continue;
                }
                if (*q == '$' && isdigit((unsigned char)q[1])) {
                    char ref[8];
                    int rn = 0;
                    while (isdigit((unsigned char)q[1]) && rn < 6) ref[rn++] = *++q;
                    ref[rn] = 0;
                    char key[12];
                    snprintf(key, sizeof(key), "${%s:", ref);
                    const char *dv = strstr(SL->snip[i].body, key);
                    for (dv = dv ? dv + strlen(key) : NULL; dv && *dv && *dv != '}' && k < 60; dv++) det[k++] = *dv;
                    continue;
                }
                if (*q == '}' && inph) { inph = 0; continue; }
                det[k++] = *q;
            }
            det[k] = 0;
            PAP_GROW(l.v, l.cap, l.n + 1);
            CItem *it = &l.v[l.n++];
            memset(it, 0, sizeof(*it));
            it->label = xstrdup(SL->snip[i].trigger);
            it->insert = xstrdup(SL->snip[i].trigger);
            it->filter = xstrdup(SL->snip[i].trigger);
            it->detail = xstrdup(det);
            it->kind = CK_SNIPPET;
            it->score = sc + (exact ? 1000 : lang_kw_class(SL, SL->snip[i].trigger, (int)strlen(SL->snip[i].trigger)) >= 0 ? 570 : 50);
            it->snippet = 0;
            PAP_GROW(l.seen, l.capseen, l.nseen + 1);
            l.seen[l.nseen++] = it->insert;
        }
    }
    for (int i = 0; i < G.ncomp_lsp; i++) {
        CItem *x = &G.comp_lsp[i];
        size_t bl = strcspn(x->label, "(");
        int shadowed = 0;
        for (int j = 0; j < G.ncomp_lsp && !x->detail && !shadowed; j++)
            shadowed = j != i && G.comp_lsp[j].detail && !strncmp(G.comp_lsp[j].label, x->label, bl) && G.comp_lsp[j].label[bl] == '(';
        if (shadowed) continue;
        int sc = comp_score(x->filter, pre, pn);
        if (sc < 0) continue;
        if (x->kind == CK_FUNC && x->filter && !strcmp(x->filter, "main")) sc -= 400;
        if (x->kind == CK_KEYWORD || x->kind == CK_SNIPPET) sc += 150;
        else if (win && x->filter && in_text(win, (size_t)(wb - wa), x->filter, G.comp_start - wa)) sc += 200;
        if (!member && (x->kind == CK_SNIPPET || x->kind == CK_KEYWORD) && x->filter && lang_snippet(lang_get(d->lang), x->filter, strlen(x->filter))) {
            LSP_DUP = 1;
            for (int k = 0; k < l.n; k++)
                if (l.v[k].kind == CK_SNIPPET && !strcmp(l.v[k].insert, x->filter)) l.v[k].score = PAP_MAX(l.v[k].score, sc + 401 + x->score / 10);
            continue;
        }
        CItem *ci = clist_add(&l, x->label, x->insert, x->detail, x->kind, sc + 400 + x->score / 10, 1);
        if (ci) ci->snippet = x->snippet;
        const ApiEnt *ae = ci && api && !ac.member && x->filter ? api_lookup(&ac, x->filter, strlen(x->filter)) : NULL;
        if (ae && ae->doc[0]) ci->doc = ae->doc;
    }
    if (own && (pn >= 1 || ac.member == 1)) comp_api(&l, &ac, pre, pn);
    if (pn >= 1 && !member && !lsp_active(d)) {
        uint64_t a = wa;
        char *t = win;
        uint64_t n = wb - wa;
        for (uint64_t i = 0; i < n && l.n < 300;) {
            if (!is_idc((unsigned char)t[i]) || isdigit((unsigned char)t[i])) { i++; continue; }
            uint64_t s0 = i;
            while (i < n && is_idc((unsigned char)t[i])) i++;
            uint64_t len = i - s0;
            if (len < 2 || len > 80 || a + s0 == G.comp_start) continue;
            char w[96];
            memcpy(w, t + s0, len);
            w[len] = 0;
            if ((int)len == pn && !memcmp(w, pre, len)) continue;
            int sc = comp_score(w, pre, pn);
            if (sc < 900) continue;
            uint64_t dist = (a + s0 > d->cur) ? a + s0 - d->cur : d->cur - (a + s0);
            clist_add(&l, w, w, NULL, CK_WORD, sc + 60 - (int)PAP_MIN(dist / 4096, (uint64_t)60), 0);
        }
        const Lang *L = lang_get(d->lang);
        for (uint32_t i = 0; i < L->kwcap && l.n < 300; i++) {
            if (!L->kw[i].w) continue;
            int sc = comp_score(L->kw[i].w, pre, pn);
            if (sc >= 900 && !(L->kw[i].len == pn && !strncmp(L->kw[i].w, pre, (size_t)pn)))
                clist_add(&l, L->kw[i].w, L->kw[i].w, L->kw[i].cls == TK_TYPE ? "type" : "keyword", CK_KEYWORD, sc + 10, 0);
        }
        if (pn >= 2) {
            const char *pw[64];
            int k = words_lookup(pre, pn, pw, 64);
            for (int i = 0; i < k; i++)
                if (!((int)strlen(pw[i]) == pn && !strcmp(pw[i], pre)) && comp_score(pw[i], pre, pn) >= 900)
                    clist_add(&l, pw[i], pw[i], "project", CK_WORD, comp_score(pw[i], pre, pn) - 20, 0);
        }
    }
    free(win);
    free(l.seen);
    qsort(l.v, (size_t)l.n, sizeof(CItem), citem_cmp);
    citems_free(G.comp, G.ncomp);
    G.comp = l.v;
    G.ncomp = l.n;
    if (!G.ncomp && !G.ncomp_lsp) {
        if (G.comp_pending) { G.comp_open = 0; return; }
        comp_close();
        return;
    }
    G.comp_open = G.ncomp > 0;
    if (G.comp_sel >= G.ncomp) G.comp_sel = 0;
}
static void comp_retry_fire(void *ctx) {
    Doc *d = G.comp_doc;
    if ((uint64_t)(uintptr_t)ctx != G.comp_token || !d || d != app_doc() || d->cur < G.comp_start) return;
    comp_request(d);
    if (!G.comp_pending) comp_rebuild();
}
static void comp_request(Doc *d) {
    G.comp_token++;
    G.comp_req_off = d->cur;
    if (lsp_active(d) && !lsp_doc_ready(d) && G.comp_retry++ < 40) {
        G.comp_pending = 1;
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 100 * (int64_t)NSEC_PER_MSEC), dispatch_get_main_queue(), (void *)(uintptr_t)G.comp_token, comp_retry_fire);
        return;
    }
    G.comp_pending = lsp_complete(d, d->cur, on_lsp_items, (void *)(uintptr_t)G.comp_token);
}
static void on_lsp_items(void *ctx, CItem *items, int n) {
    if ((uint64_t)(uintptr_t)ctx != G.comp_token) { citems_free(items, n); return; }
    G.comp_pending = 0;
    citems_free(G.comp_lsp, G.ncomp_lsp);
    G.comp_lsp = items;
    G.ncomp_lsp = n;
    G.comp_pending = 1;
    comp_rebuild();
    int hits = LSP_DUP;
    for (int i = 0; i < G.ncomp; i++) hits += G.comp[i].lsp;
    Doc *d = G.comp_doc;
    if (d && d == app_doc() && (!hits || lsp_incomplete()) && G.comp_retry < 16) {
        G.comp_retry++;
        int64_t delay = d->cur != G.comp_req_off ? 0 : 250 * (int64_t)NSEC_PER_MSEC;
        dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, delay), dispatch_get_main_queue(), (void *)(uintptr_t)G.comp_token, comp_retry_fire);
    } else {
        G.comp_pending = 0;
        comp_rebuild();
    }
    plat_redraw();
}
void comp_trigger(int manual) {
    Doc *d = app_doc();
    if (!d || has_sel(d)) return;
    comp_close();
    G.comp_doc = d;
    G.comp_start = ident_start(d, d->cur);
    G.comp_sel = 0;
    G.comp_sy = 0;
    G.comp_moved = 0;
    G.comp_retry = 0;
    comp_request(d);
    comp_rebuild();
    if (!G.comp_open && manual && !lsp_status(d)) msg("No completions");
}
void on_sig(void *ctx, const char *label, int a, int b) {
    if ((uint64_t)(uintptr_t)ctx != G.sig_token) return;
    Doc *d = app_doc();
    G.sig_open = label && d == G.sig_doc;
    if (G.sig_open) {
        snprintf(G.sig_label, sizeof(G.sig_label), "%s", label);
        G.sig_a = PAP_MIN(a, (int)strlen(G.sig_label));
        G.sig_b = PAP_MIN(b, (int)strlen(G.sig_label));
    }
    plat_redraw();
}
void comp_after_insert(Doc *d, const char *s) {
    size_t n = strlen(s);
    unsigned char last = n ? (unsigned char)s[n - 1] : 0;
    if (last == '(' || last == ',' || (last == ')' && G.sig_open)) sig_request(d);
    if ((G.comp_open || G.comp_pending) && G.comp_doc == d && is_idc(last)) {
        if (lsp_incomplete() && !G.comp_pending) comp_request(d);
        comp_rebuild();
        return;
    }
    if (G.comp_open || G.comp_pending) comp_close();
    if (n != 1) return;
    uint64_t st = ident_start(d, d->cur);
    int prev2 = d->cur >= 2 ? doc_byte(d, d->cur - 2) : -1;
    int member = last == '.' || (last == '>' && prev2 == '-') || (last == ':' && prev2 == ':');
    ApiCtx ac;
    if (member && (lsp_status(d) || (!lsp_active(d) && api_ctx(d, d->cur, &ac) > 0))) comp_trigger(0);
    else if (is_idc(last) && !isdigit(doc_byte(d, st)) && d->cur - st >= 2) comp_trigger(0);
}
void comp_accept(int i) {
    Doc *d = G.comp_doc;
    if (!d || i < 0 || i >= G.ncomp || d != app_doc()) { comp_close(); return; }
    char *ins = xstrdup(G.comp[i].insert);
    uint64_t a = G.comp_start, b = d->cur;
    while (b < d->len && is_idc(doc_byte(d, b))) b++;
    int snip = G.comp[i].kind == CK_SNIPPET && !G.comp[i].lsp, lsnip = G.comp[i].lsp && G.comp[i].snippet;
    char asn[512];
    if (G.comp[i].snippet == 2 && G.comp[i].detail && doc_byte(d, b) != '(') {
        ApiEnt ae = { "", G.comp[i].label, G.comp[i].detail, "", "", 'f' };
        if (api_snippet(&ae, !strncmp(ae.sig, "func", 4), asn, sizeof(asn))) { free(ins); ins = xstrdup(asn); lsnip = 1; }
    }
    size_t il = strlen(ins);
    if (lsnip && G.comp[i].kind == CK_FUNC && il && strchr(ins, '(') && semi_lang(d) && stmt_start(d, a) && rest_blank(d, b)) {
        char *w = xmalloc(il + 2);
        size_t cut = il >= 2 && !strcmp(ins + il - 2, "$0") ? il - 2 : il;
        memcpy(w, ins, cut);
        w[cut] = ';';
        memcpy(w + cut + 1, ins + cut, il - cut + 1);
        free(ins);
        ins = w;
    }
    comp_close();
    const LSnip *sp = snip ? lang_snippet(lang_get(d->lang), ins, strlen(ins)) : NULL;
    if (sp) { snip_expand(d, sp, a, b); free(ins); update_title(); return; }
    if (lsnip) {
        LSnip ls = { NULL, ins };
        snip_expand(d, &ls, a, b);
        if (strchr(ins, '(')) sig_request(d);
        free(ins);
        update_title();
        return;
    }
    d->anchor = a;
    d->cur = b;
    ed_replace_sel(d, ins, strlen(ins), CO_NONE);
    free(ins);
    update_title();
}
static int snip_on_enter(const char *trig) {
    static const char *const BLK[] = { "struct", "union", "enum", "typedef", "for", "while", "do", "if", "switch" };
    Doc *d = G.comp_doc;
    if (!d || d->cur < G.comp_start || d->cur - G.comp_start != strlen(trig) || !stmt_start(d, G.comp_start) || !rest_blank(d, d->cur)) return 0;
    char pre[16];
    size_t n = (size_t)doc_read(d, G.comp_start, PAP_MIN(d->cur - G.comp_start, (uint64_t)15), pre);
    pre[n] = 0;
    for (size_t i = 0; i < PAP_COUNTOF(BLK); i++) if (!strcmp(BLK[i], trig) && !strcmp(pre, trig)) return 1;
    return 0;
}
int comp_command(int id) {
    if (!G.comp_open) return 0;
    switch (id) {
    case C_UP: G.comp_sel = (G.comp_sel + G.ncomp - 1) % G.ncomp; G.comp_moved = 1; break;
    case C_DOWN: G.comp_sel = (G.comp_sel + 1) % G.ncomp; G.comp_moved = 1; break;
    case C_PGUP: G.comp_sel = PAP_MAX(0, G.comp_sel - 9); G.comp_moved = 1; break;
    case C_PGDN: G.comp_sel = PAP_MIN(G.ncomp - 1, G.comp_sel + 9); G.comp_moved = 1; break;
    case C_NL:
        if (G.comp[G.comp_sel].kind == CK_SNIPPET && !G.comp[G.comp_sel].lsp && !G.comp_moved && !snip_on_enter(G.comp[G.comp_sel].insert)) { comp_close(); return 0; }
        comp_accept(G.comp_sel);
        return 1;
    case C_TAB: comp_accept(G.comp_sel); return 1;
    case C_CANCEL: comp_close(); return 1;
    case C_BS: case C_DEL: return 0;
    default: comp_close(); return 0;
    }
    double y = G.comp_sel * 20.0;
    if (y < G.comp_sy) G.comp_sy = y;
    else if (y + 20 > G.comp_sy + 200) G.comp_sy = y + 20 - 200;
    return 1;
}
