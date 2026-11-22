#include "appint.h"
const ApiEnt *ref_c(int i) {
    int lo = 0, set = api_set("c"), n = set >= 0 ? api_range(set, "", &lo) : 0;
    return i >= 0 && i < n ? api_ent(set, lo + i) : NULL;
}
static int ref_total(int kind) {
    int lo, set = api_set("c");
    return kind == 2 ? (set >= 0 ? api_range(set, "", &lo) : 0) : kind == 4 ? rules_count() : flag_count();
}
void app_ref_get(int kind, int i, char *name, char *group, char *sig, char *doc) {
    name[0] = group[0] = sig[0] = doc[0] = 0;
    if (kind == 4) {
        RuleRow r;
        if (!rules_row(i, &r)) return;
        snprintf(name, 96, "%s", r.code);
        snprintf(group, 64, "%s", r.sev);
        snprintf(sig, 240, "%s", r.how);
        snprintf(doc, 400, "%s", r.what);
        return;
    }
    if (kind == 3) {
        const char *g = "", *dc = "", *f = flag_at(i, &g, &dc);
        snprintf(name, 96, "%s", f ? f : "");
        snprintf(group, 64, "%s", g ? g : "");
        snprintf(doc, 400, "%s", dc ? dc : "");
        return;
    }
    const ApiEnt *e = ref_c(i);
    if (!e) return;
    snprintf(name, 96, "%s", e->name);
    snprintf(sig, 240, "%s", e->sig);
    snprintf(doc, 400, "%s", e->doc);
    char *lt = strrchr(doc, '<'), *gt = lt ? strchr(lt, '>') : NULL;
    if (lt && gt && !gt[1 + strspn(gt + 1, " ")]) {
        snprintf(group, 64, "%.*s", (int)(gt - lt + 1), lt);
        while (lt > doc && lt[-1] == ' ') lt--;
        *lt = 0;
    }
}
static int *REF_IDX, REF_N, REF_KIND = -1, REF_CAP, REF_TOT, FLAGS_BUSY;
static void on_flags(void *ctx, char *out) {
    (void)ctx;
    FLAGS_BUSY = 0;
    flags_add_installed(out);
    plat_redraw();
}
static void flags_load(void) {
    char cc[PATH_MAX];
    if (FLAGS_BUSY || flags_installed() || !tool_resolve("clang", cc, sizeof(cc))) return;
    Str c = { 0 };
    str_q(&c, cc);
    str_cat(&c, " --help 2>/dev/null; printf '\\n@@DIAG@@\\n'; ");
    str_q(&c, cc);
    str_cat(&c, " --print-diagnostic-options 2>/dev/null");
    FLAGS_BUSY = 1;
    prof_bg(c.s, on_flags, NULL);
    free(c.s);
}
int app_flags_loading(void) { return FLAGS_BUSY; }
static char REF_Q[256];
int app_ref_rows(int kind, const char *q, const int **rows, int *total) {
    char qq[256];
    size_t a = strspn(q, " \t\n"), b = strlen(q);
    while (b > a && strchr(" \t\n", q[b - 1])) b--;
    snprintf(qq, sizeof(qq), "%.*s", (int)(b - a), q + a);
    int n = ref_total(kind);
    *total = n;
    if (kind != REF_KIND || strcmp(qq, REF_Q) || n != REF_TOT) {
        REF_KIND = kind;
        REF_TOT = n;
        snprintf(REF_Q, sizeof(REF_Q), "%s", qq);
        PAP_GROW(REF_IDX, REF_CAP, n + 1);
        int *sc = xmalloc((size_t)(n + 1) * sizeof(int));
        for (int i = 0; i < n; i++) {
            char nm[96], gp[64], sg[240], dd[400];
            app_ref_get(kind, i, nm, gp, sg, dd);
            const char *nq = nm[0] == '-' && qq[0] != '-' ? nm + 1 : nm;
            sc[i] = !qq[0] ? 0 : !strcasecmp(nq, qq) ? 0 : !strncasecmp(nq, qq, strlen(qq)) ? 1 : strcasestr(nm, qq) ? 2 : strcasestr(gp, qq) ? 3 : strcasestr(sg, qq) ? 4 : strcasestr(dd, qq) ? 5 : 9;
        }
        REF_N = 0;
        for (int s0 = 0; s0 <= 5; s0++) for (int i = 0; i < n; i++) if (sc[i] == s0) REF_IDX[REF_N++] = i;
        free(sc);
    }
    *rows = REF_IDX;
    return REF_N;
}
void ref_query_set(Doc *d, const char *q) {
    if (!d || !d->tool) return;
    char cur[256];
    size_t n = (size_t)doc_read(d, 0, PAP_MIN(d->len, (uint64_t)255), cur);
    cur[n] = 0;
    if (n == d->len && !strcmp(cur, q)) return;
    d->anchor = 0;
    d->cur = d->len;
    ed_replace_sel(d, q, strlen(q), CO_NONE);
    d->anchor = d->cur = d->len;
    G.tool_sy = 0;
}
int ref_status(Doc *d, char *out, size_t cap) {
    out[0] = 0;
    if (!d || d->tool < 2) return 0;
    if (d->tool == 5) return diff_status(out, cap);
    if (d->tool == 6) return cmap_status(out, cap);
    char q[204];
    size_t qn = (size_t)doc_read(d, 0, PAP_MIN(d->len, (uint64_t)200), q);
    q[qn] = 0;
    const int *rows;
    int total = 0, n = app_ref_rows(d->tool, q, &rows, &total);
    if (qn) snprintf(out, cap, n ? "%d of %d entries" : "No match in %d entries", n ? n : total, total);
    else snprintf(out, cap, "%d entries", total);
    return n;
}
static void wrap_into(Str *s, const char *t, const char *ind, int width) {
    int il = (int)strlen(ind);
    while (*t) {
        while (*t == ' ') t++;
        if (!*t) break;
        const char *nl = strchr(t, '\n');
        int len = nl ? (int)(nl - t) : (int)strlen(t), cut = len;
        if (len + il > width) {
            cut = width - il;
            while (cut > 10 && t[cut] != ' ') cut--;
            if (cut <= 10) cut = width - il;
        }
        str_cat(s, ind);
        str_catn(s, t, (size_t)cut);
        str_cat(s, "\n");
        t += cut;
        if (*t == '\n') t++;
    }
}
static void code_into(Str *s, const char *t) {
    for (const char *l = t; l && *l;) {
        const char *e = strchr(l, '\n');
        size_t n = e ? (size_t)(e - l) : strlen(l);
        str_cat(s, "        ");
        str_catn(s, l, n);
        str_cat(s, "\n");
        l = e ? e + 1 : NULL;
    }
}
static char *CLANG_MAN;
static size_t CLANG_MAN_N;
static const char *clang_man(void) {
    static int tried;
    if (tried) return CLANG_MAN;
    tried = 1;
    char cc[PATH_MAX], p[PATH_MAX + 64];
    const char *fixed[] = { "/Library/Developer/CommandLineTools/usr/share/man/man1/clang.1",
                            "/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/share/man/man1/clang.1",
                            "/opt/homebrew/opt/llvm/share/man/man1/clang.1", "/usr/local/opt/llvm/share/man/man1/clang.1" };
    p[0] = 0;
    if (devtools_ok()) {
        FILE *f = popen("/usr/bin/xcrun -f clang 2>/dev/null", "r");
        if (f && fgets(cc, sizeof(cc), f)) {
            cc[strcspn(cc, "\r\n")] = 0;
            char *sl = strrchr(cc, '/');
            if (sl) { *sl = 0; snprintf(p, sizeof(p), "%s/../share/man/man1/clang.1", cc); }
        }
        if (f) pclose(f);
    }
    if ((!p[0] || access(p, R_OK)) && tool_resolve("clang", cc, sizeof(cc))) {
        char *sl = strrchr(cc, '/');
        if (sl) { *sl = 0; snprintf(p, sizeof(p), "%s/../share/man/man1/clang.1", cc); }
    }
    for (size_t i = 0; (!p[0] || access(p, R_OK)) && i < PAP_COUNTOF(fixed); i++) snprintf(p, sizeof(p), "%s", fixed[i]);
    if (!access(p, R_OK)) CLANG_MAN = api_man_render(p, &CLANG_MAN_N);
    return CLANG_MAN;
}
static void flag_norm(const char *f, size_t n, char *out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; i < n && k + 1 < cap && !strchr("=< ", f[i]); i++) out[k++] = f[i];
    while (k && out[k - 1] == ',') k--;
    out[k] = 0;
}
static int man_section(const char *flag, Str *out) {
    const char *m = clang_man();
    if (!m) return 0;
    char want[96];
    flag_norm(flag, strlen(flag), want, sizeof(want));
    if (strlen(want) < 2) return 0;
    for (const char *l = m; l && *l;) {
        const char *e = strchr(l, '\n');
        size_t ln = e ? (size_t)(e - l) : strlen(l), ind = strspn(l, " ");
        if (ind >= 4 && ind <= 8 && l[ind] == '-') {
            int hit = 0;
            for (const char *t = l + ind; t < l + ln && !hit;) {
                size_t tl = strcspn(t, ",\n");
                if (t + tl > l + ln) tl = (size_t)(l + ln - t);
                const char *sp = memchr(t, ' ', tl);
                size_t word = sp && sp[1] == ' ' ? (size_t)(sp - t) : tl;
                char tok[96];
                flag_norm(t, word, tok, sizeof(tok));
                hit = !strcmp(tok, want);
                t += tl;
                while (t < l + ln && (*t == ',' || *t == ' ')) t++;
            }
            if (hit) {
                const char *q = l;
                int lines = 0;
                for (; q && *q && lines < 80; lines++) {
                    const char *qe = strchr(q, '\n');
                    size_t qn = qe ? (size_t)(qe - q) : strlen(q), qi = strspn(q, " ");
                    if (lines && qn && qi < qn && (qi <= ind) && !(qi == ind && lines == 1 && q[qi] == '-')) {
                        if (qi < ind || q[qi] == '-') break;
                    }
                    str_cat(out, "    ");
                    str_catn(out, q + PAP_MIN(qi, ind), qn - PAP_MIN(qi, ind));
                    str_cat(out, "\n");
                    q = qe ? qe + 1 : NULL;
                }
                return 1;
            }
        }
        l = e ? e + 1 : NULL;
    }
    return 0;
}
typedef struct { Doc *d; int line; char act[PATH_MAX + 160]; } PLink;
static PLink *PL;
static int NPL, CAPPL;
void page_forget(Doc *d) {
    int k = 0;
    for (int i = 0; i < NPL; i++) if (PL[i].d != d) PL[k++] = PL[i];
    NPL = k;
}
void page_link(Doc *d, int line, const char *act) {
    if (!d || NPL >= 20000) return;
    PAP_GROW(PL, CAPPL, NPL + 1);
    PL[NPL].d = d;
    PL[NPL].line = line;
    snprintf(PL[NPL].act, sizeof(PL[NPL].act), "%s", act);
    NPL++;
}
const char *page_link_at(Doc *d, int64_t line) {
    for (int i = 0; i < NPL; i++) if (PL[i].d == d && PL[i].line == line) return PL[i].act;
    return NULL;
}
Doc *page_show(const char *title, const char *text, size_t n) {
    for (int i = 0; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        if (!d->ro || d->tool || strcmp(d->name, title)) continue;
        page_forget(d);
        d->ro = 0;
        mc_clear(d);
        d->anchor = 0;
        d->cur = d->len;
        ed_replace_sel(d, text, n, CO_NONE);
        d->ro = 1;
        d->saved_gen = d->gen;
        d->cur = d->anchor = 0;
        d->sy = 0;
        switch_doc(i);
        return d;
    }
    open_text_doc(title, text, n);
    Doc *d = app_doc();
    return d && !strcmp(d->name, title) ? d : NULL;
}
static void add_flag(const char *flag, const char *path) {
    int di = find_doc(path);
    if (di >= 0) switch_doc(di);
    else if (!open_doc(path, 1)) { msg("%s is gone", path); return; }
    RunCfg *r = rc_cur();
    if (!r) {
        CfgSet *cs = cs_cur(1);
        if (!cs) return;
        PAP_GROW(cs->c, cs->cap, cs->n + 1);
        r = &cs->c[cs->n++];
        memset(r, 0, sizeof(*r));
        snprintf(r->name, sizeof(r->name), "Default");
        cs->sel = cs->n - 1;
    }
    size_t at, len, fl = strlen(r->f[RC_FLAGS]);
    if (flag_has(r->f[RC_FLAGS], flag, &at, &len)) { msg("%s is already in the run configuration “%s”", flag, r->name); return; }
    if (fl + strlen(flag) + 2 >= sizeof(r->f[RC_FLAGS])) { msg("The Flags field of “%s” is full", r->name); return; }
    snprintf(r->f[RC_FLAGS] + fl, sizeof(r->f[RC_FLAGS]) - fl, "%s%s", fl ? " " : "", flag);
    msg("Added %s to the run configuration “%s” — the next Run uses it", flag, r->name);
}
int page_click(Doc *d, uint64_t off) {
    const char *a = d && d->ro ? page_link_at(d, (int64_t)doc_line_of(d, off)) : NULL;
    if (!a) return 0;
    char act[PATH_MAX + 160];
    snprintf(act, sizeof(act), "%s", a);
    if (!strncmp(act, "go:", 3)) {
        char *p = strchr(act + 3, ':');
        if (p) goto_path_line(p + 1, atoi(act + 3), 0);
        return 1;
    }
    if (!strncmp(act, "flag:", 5)) {
        char *bar = strchr(act + 5, '|');
        if (!bar) return 0;
        *bar = 0;
        add_flag(act + 5, bar + 1);
        return 1;
    }
    return 0;
}
static Doc *last_code_doc(void) {
    static Doc *last;
    Doc *d = app_doc();
    if (d && !d->tool && !d->ro && d->path) last = d;
    if (last && !doc_alive(last)) last = NULL;
    for (int i = G.ndocs - 1; !last && i >= 0; i--) if (!G.docs[i]->tool && !G.docs[i]->ro && G.docs[i]->path) last = G.docs[i];
    return last;
}
void page_note_doc(void) { (void)last_code_doc(); }
static int str_lines(const Str *s) {
    int n = 0;
    for (size_t i = 0; i < s->n; i++) n += s->s[i] == '\n';
    return n;
}
void ref_flag_page(int i) {
    const char *g = "", *dc = "", *fl = flag_at(i, &g, &dc), *help = flag_clang_help(i);
    if (!fl) return;
    char name[128];
    snprintf(name, sizeof(name), "%.*s", (int)strcspn(fl, " "), fl);
    Str s = { 0 };
    str_cat(&s, name);
    str_cat(&s, "\n");
    str_cat(&s, g && *g ? g : "Compiler flag");
    str_cat(&s, "\n\nWHAT IT DOES\n");
    wrap_into(&s, dc && *dc ? dc : "clang has no description for this flag.", "    ", 96);
    if (help && *help && strcmp(help, dc ? dc : "")) {
        str_cat(&s, "\nCLANG SAYS (clang --help)\n");
        wrap_into(&s, help, "    ", 96);
    }
    Str man = { 0 };
    if (man_section(name, &man)) {
        str_cat(&s, "\nFROM THE CLANG MANUAL (man clang)\n");
        str_catn(&s, man.s, man.n);
    }
    free(man.s);
    char line[400];
    if (!strncmp(name, "-W", 2) && strncmp(name, "-Wl,", 4) && strncmp(name, "-Wa,", 4) && strncmp(name, "-Wp,", 4) && strcmp(name, "-W")) {
        const char *w = name + 2;
        int no = !strncmp(w, "no-", 3);
        str_cat(&s, "\nTURNING IT ON AND OFF\n");
        snprintf(line, sizeof(line), "    %s turns it on, -Wno-%s turns it off again, -Werror=%s makes it an error that stops the build.\n", no ? w + 3 : name, no ? w + 3 : w, no ? w + 3 : w);
        if (!strcmp(name, "-Wall") || !strcmp(name, "-Wextra") || !strcmp(name, "-Werror") || !strcmp(name, "-Weverything") || !strcmp(name, "-Wpedantic")) snprintf(line, sizeof(line), "    %s is a switch for many warnings at once; add -Wno-<name> after it to silence a single one.\n", name);
        str_cat(&s, line);
        int head = 0;
        for (int r = 0; r < rules_count(); r++) {
            RuleRow rr;
            if (!rules_row(r, &rr)) continue;
            const char *hw = strstr(rr.how, " -W");
            if (!hw || strcmp(hw + 1, name)) continue;
            if (!head) { str_cat(&s, "\nMISRA AND CERT RULES IT CHECKS\n"); head = 1; }
            snprintf(line, sizeof(line), "    %s — %s\n", rr.code, rr.what);
            str_cat(&s, line);
        }
    }
    str_cat(&s, "\nHOW TO USE IT\n");
    Doc *code = last_code_doc();
    int addl = -1;
    if (code && !strpbrk(name, "<= ") && strcmp(name, "-o")) {
        addl = str_lines(&s);
        snprintf(line, sizeof(line), "    ▸ Click here to add %s to the run configuration of %s\n", name, code->name);
        str_cat(&s, line);
    }
    snprintf(line, sizeof(line), "    In Rosetta Stoned: Run → Edit Configurations… → Flags, add %s\n    In a Makefile:     CFLAGS += %s\n    In the terminal:   clang %s main.c\n", fl, fl, fl);
    str_cat(&s, line);
    char title[160];
    snprintf(title, sizeof(title), "%s — flag", name);
    Doc *pg = page_show(title, s.s, s.n);
    if (pg && addl >= 0) {
        char act[PATH_MAX + 160];
        snprintf(act, sizeof(act), "flag:%s|%s", name, code->path);
        page_link(pg, addl, act);
    }
    free(s.s);
}
void ref_rule_page(int i) {
    RuleRow r;
    if (!rules_row(i, &r)) return;
    char parts[3][64] = { "", "", "" };
    const char *pc = r.code;
    for (int k = 0; k < 3 && *pc; k++) {
        const char *dot = strstr(pc, " · ");
        snprintf(parts[k], sizeof(parts[k]), "%.*s", dot ? (int)(dot - pc) : (int)strlen(pc), pc);
        pc = dot ? dot + strlen(" · ") : pc + strlen(pc);
    }
    Str s = { 0 };
    char line[600];
    snprintf(line, sizeof(line), "%s\n%s\n\nWHAT IT MEANS\n", r.code, r.sev);
    str_cat(&s, line);
    wrap_into(&s, r.what, "    ", 96);
    str_cat(&s, "\nWHY IT MATTERS\n");
    const char *bad = NULL, *good = NULL;
    for (int k = 0; k < 3; k++) {
        const char *w, *b, *gd;
        if (!parts[k][0] || !rules_doc(parts[k], &w, &b, &gd)) continue;
        snprintf(line, sizeof(line), "%s: %s", parts[k], w);
        wrap_into(&s, line, "    ", 96);
        if (!bad && b) { bad = b; good = gd; }
    }
    if (bad) {
        str_cat(&s, "\nBREAKS THE RULE\n");
        code_into(&s, bad);
        str_cat(&s, "\nFOLLOWS THE RULE\n");
        code_into(&s, good);
    }
    str_cat(&s, "\nHOW ROSETTA STONED FINDS IT\n");
    for (int k = 0; k < rules_count(); k++) {
        RuleRow o;
        if (!rules_row(k, &o)) continue;
        int m3 = 0;
        for (int q = 0; q < 3; q++) m3 |= parts[q][0] && rules_code_has(o.code, parts[q]);
        if (!m3) continue;
        snprintf(line, sizeof(line), "    %s — %s\n", o.how, o.what);
        str_cat(&s, line);
    }
    int mis = !strncmp(parts[0], "MISRA", 5), nas = !strncmp(parts[0], "NASA", 4), on = G.rules & (nas ? RU_NASA : mis ? RU_MISRA : RU_CERT);
    char ks[48] = "";
    for (int k = 0; k < keys_count() && !ks[0]; k++) {
        MenuCmd *m = keys_at(k);
        if (m && m->tag == M_ANALYZE && m->key[0]) keys_label(m->key, m->mods, ks, sizeof(ks));
    }
    snprintf(line, sizeof(line), "    These checks run when you press Analyze File%s%s%s or Analyze Project, with %s ticked in Problems → Rules ▾%s.\n", ks[0] ? " (" : "", ks,
             ks[0] ? ")" : "", nas ? "NASA Power of 10" : mis ? "MISRA C" : "CERT C", on ? "" : " (it is off now)");
    str_cat(&s, line);
    str_cat(&s, "\nIN YOUR CODE NOW (click a line to go there)\n");
    prob_collect();
    int hits = 0, hl[200];
    char *hp[200];
    for (int k = 0; k < NPALL && hits < 200; k++) {
        const Problem *p = &PALL[k];
        int m3 = 0;
        for (int q = 0; q < 3; q++) m3 |= parts[q][0] && rules_code_has(p->code, parts[q]);
        if (p->depth || !m3) continue;
        const char *bn = strrchr(p->path, '/');
        hl[hits] = str_lines(&s);
        char act[PATH_MAX + 32];
        snprintf(act, sizeof(act), "go:%d:%s", p->line, p->path);
        hp[hits] = xstrdup(act);
        snprintf(line, sizeof(line), "    ▸ %s:%d  %s\n", bn ? bn + 1 : p->path, p->line + 1, p->msg);
        str_cat(&s, line);
        hits++;
    }
    if (!hits) str_cat(&s, "    Nothing found in the files analysed so far.\n");
    str_cat(&s, "\nSEVERITY\n");
    wrap_into(&s, "MISRA mandatory: never allowed. Required: allowed only with a written, reviewed deviation. Advisory: good practice, follow it unless there is a reason not to.", "    ", 96);
    wrap_into(&s, "CERT rule: breaking it is likely to cause a real defect or a security hole. Recommendation: makes code safer and easier to check.", "    ", 96);
    str_cat(&s, "\n    MISRA C:2012 and the SEI CERT C Coding Standard are explained here in Rosetta Stoned's own words, not quoted.\n");
    char title[96];
    snprintf(title, sizeof(title), "%s", parts[0]);
    Doc *pg = page_show(title, s.s, s.n);
    for (int k = 0; k < hits; k++) {
        if (pg) page_link(pg, hl[k], hp[k]);
        free(hp[k]);
    }
    free(s.s);
}
void ref_open(int kind, Doc *from) {
    char w[128] = "";
    if (from && !from->tool) {
        uint64_t a = PAP_MIN(from->cur, from->anchor), b = PAP_MAX(from->cur, from->anchor);
        if (kind == 3) flag_token(from, from->cur, w, sizeof(w), NULL);
        else if (kind != 1) word_under_cursor(from, w, sizeof(w));
        else if ((b > a && b - a < sizeof(w)) || literal_at(from, from->cur, &a, &b)) { doc_read(from, a, PAP_MIN(b - a, sizeof(w) - 1), w); w[PAP_MIN(b - a, sizeof(w) - 1)] = 0; }
        if (strchr(w, '\n')) w[0] = 0;
    }
    int k = -1;
    for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->tool == kind) k = i;
    if (kind == 3) flags_load();
    if (k < 0) {
        Doc *d = doc_new_mem(kind == 1 ? "Rosetta Toolkit" : kind == 2 ? "C Library" : kind == 3 ? "Compiler Flags" : "Rules", "", 0);
        d->tool = kind;
        d->want_col = -1;
        d->lang = lang_by_id("text");
        PAP_GROW(G.docs, G.capdocs, G.ndocs + 1);
        G.docs[G.ndocs++] = d;
        k = G.ndocs - 1;
    }
    switch_doc(k);
    G.tool_sy = 0;
    Doc *d = G.docs[k];
    if (w[0]) ref_query_set(d, w);
    d->anchor = 0;
    d->cur = d->len;
}
void man_sdk_init(void) {
    static int done;
    if (done || !devtools_ok()) return;
    done = 1;
    FILE *f = popen("/usr/bin/xcrun --show-sdk-path 2>/dev/null", "r");
    char sdk[1024];
    if (f && fgets(sdk, sizeof(sdk), f)) {
        sdk[strcspn(sdk, "\r\n")] = 0;
        if (sdk[0] == '/') api_man_sdk(sdk);
    }
    if (f) pclose(f);
}
void ref_man(const ApiEnt *e) {
    char path[1024], title[160];
    man_sdk_init();
    if (!e || !api_man(e->name, e, path, sizeof(path))) { msg("No manual page for %s on this Mac — %s", e ? e->name : "it", e ? e->doc : ""); return; }
    const char *bn = strrchr(path, '/') + 1, *dot = strrchr(bn, '.');
    snprintf(title, sizeof(title), "%.*s(%s)", (int)(dot - bn), bn, dot + 1);
    for (int i = 0; i < G.ndocs; i++)
        if (G.docs[i]->ro && !strcmp(G.docs[i]->name, title)) { switch_doc(i); return; }
    size_t n;
    char *t = api_man_render(path, &n);
    if (t) { open_text_doc(title, t, n); free(t); }
}
