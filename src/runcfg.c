#include "appint.h"
static const char *const RC_NAME[7] = { "args", "cwd", "env", "input", "build", "run", "flags" };
void rc_key(char *out, size_t cap) {
    Doc *d = app_doc();
    snprintf(out, cap, "%s", G.proj ? G.proj->root : d && d->path ? d->path : "");
}
RunCfg *rc_cur(void) {
    CfgSet *s = cs_cur(0);
    return s && s->sel >= 0 && s->sel < s->n ? &s->c[s->sel] : NULL;
}
void runcfg_json(JBuf *b) {
    jb_raw(b, "{");
    int first = 1;
    for (int i = 0; i < NCS; i++) {
        if (!CSS[i].n) continue;
        if (!first) jb_raw(b, ",");
        first = 0;
        jb_str(b, CSS[i].key);
        jb_raw(b, ":{\"sel\":");
        jb_int(b, CSS[i].sel);
        jb_raw(b, ",\"list\":[");
        for (int j = 0; j < CSS[i].n; j++) {
            RunCfg *r = &CSS[i].c[j];
            if (j) jb_raw(b, ",");
            jb_raw(b, "{\"name\":");
            jb_str(b, r->name);
            for (int k = 0; k < 7; k++) { jb_raw(b, ","); jb_str(b, RC_NAME[k]); jb_raw(b, ":"); jb_str(b, r->f[k]); }
            jb_raw(b, ",\"std\":");
            jb_str(b, r->std);
            jb_raw(b, ",\"maxproc\":");
            jb_int(b, r->maxproc);
            jb_raw(b, ",\"release\":");
            jb_int(b, r->release);
            jb_raw(b, ",\"san\":");
            jb_int(b, r->san);
            jb_raw(b, "}");
        }
        jb_raw(b, "]}");
    }
    jb_raw(b, "}");
}
void runcfg_load(JVal *o) {
    for (size_t i = 0; o && o->t == J_OBJ && i < jlen(o); i++) {
        JVal *l = jget(o->items[i], "list");
        if (!jlen(l)) continue;
        CfgSet *s = cs_find(o->keys[i], 1);
        if (!s) continue;
        for (size_t j = 0; j < jlen(l); j++) {
            JVal *x = jat(l, j);
            PAP_GROW(s->c, s->cap, s->n + 1);
            RunCfg *r = &s->c[s->n++];
            memset(r, 0, sizeof(*r));
            snprintf(r->name, sizeof(r->name), "%s", jstr(x, "name", "Unnamed"));
            for (int k = 0; k < 7; k++) snprintf(r->f[k], sizeof(r->f[k]), "%s", jstr(x, RC_NAME[k], ""));
            snprintf(r->std, sizeof(r->std), "%s", jstr(x, "std", ""));
            r->maxproc = (int)jnum(x, "maxproc", 0);
            r->release = (int)jnum(x, "release", 0);
            r->san = (int)jnum(x, "san", 0);
        }
        s->sel = PAP_CLAMP((int)jnum(o->items[i], "sel", 0), -1, s->n - 1);
    }
}
void cfg_menu(double x, double y) {
    CfgSet *s = cs_cur(0);
    char lab[34][96];
    MItem m[34];
    int n = 0;
    snprintf(lab[n], sizeof(lab[0]), "%sLanguage default", !s || s->sel < 0 ? "✓ " : "    ");
    m[n] = (MItem){ lab[n], 30000, 1 };
    n++;
    for (int i = 0; s && i < s->n && n < 30; i++) {
        snprintf(lab[n], sizeof(lab[0]), "%s%s", s->sel == i ? "✓ " : "    ", s->c[i].name);
        m[n] = (MItem){ lab[n], 30001 + i, 1 };
        n++;
    }
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "Edit Configurations…", M_RUNCFG, 1 };
    m[n++] = (MItem){ "New Configuration", 29999, 1 };
    int a = pop_menu(m, n, x, y);
    if (a == M_RUNCFG) ov_open(OV_RUNCFG);
    else if (a == 29999) { ov_open(OV_RUNCFG); hot_activate(HOT_CFG, 300); }
    else if (a >= 30000) {
        CfgSet *w = cs_cur(1);
        if (w) w->sel = a - 30001;
        char l[128];
        app_cfg_label(l, sizeof(l));
        msg("Run configuration: %s", l);
        app_save_session();
    }
}
static void cfg_field_load(void) {
    RunCfg *r = G.cfg_sel >= 0 && G.cfg_sel < G.cfg_n ? &G.cfg_list[G.cfg_sel] : NULL;
    char mp[16] = "";
    if (r && G.cfg_field == 8 && r->maxproc > 0) snprintf(mp, sizeof(mp), "%d", r->maxproc);
    const char *v = !r ? "" : G.cfg_field == 0 ? r->name : G.cfg_field == 8 ? mp : r->f[G.cfg_field - 1];
    snprintf(G.ov_text, sizeof(G.ov_text), "%s", v);
    G.ov_len = (int)strlen(G.ov_text);
}
void cfg_field_store(void) {
    if (G.cfg_sel < 0 || G.cfg_sel >= G.cfg_n) return;
    RunCfg *r = &G.cfg_list[G.cfg_sel];
    if (G.cfg_field == 0) snprintf(r->name, sizeof(r->name), "%s", G.ov_text);
    else if (G.cfg_field == 8) r->maxproc = PAP_CLAMP(atoi(G.ov_text), 0, 100000);
    else snprintf(r->f[G.cfg_field - 1], sizeof(r->f[0]), "%s", G.ov_text);
}
void cfg_open(void) {
    CfgSet *s = cs_cur(0);
    free(G.cfg_list);
    G.cfg_n = s ? s->n : 0;
    G.cfg_list = xcalloc((size_t)G.cfg_n + 1, sizeof(RunCfg));
    if (s && s->n) memcpy(G.cfg_list, s->c, sizeof(RunCfg) * (size_t)s->n);
    G.cfg_sel = s && s->sel >= 0 ? s->sel : G.cfg_n ? 0 : -1;
    G.cfg_field = 1;
    cfg_field_load();
}
static void cfg_flag_menu(void) {
    RunCfg *r = &G.cfg_list[G.cfg_sel];
    char *cur = r->f[RC_FLAGS];
    int nf = flag_count();
    MItem *m = xcalloc((size_t)nf * 2 + 32, sizeof(MItem));
    char (*lab)[160] = xcalloc((size_t)nf * 2 + 16, 160);
    const char *grp = "";
    int n = 0, ng = 0;
    for (int i = 0; i < nf; i++) {
        const char *g, *doc, *fl = flag_at(i, &g, &doc);
        if (!strcmp(g, "Standard")) continue;
        if (strcmp(g, grp)) {
            if (grp[0]) m[n++] = (MItem){ "<", 0, 1 };
            snprintf(lab[nf + ng], 160, ">%s", g);
            m[n++] = (MItem){ lab[nf + ng], 0, 1 };
            ng++;
            grp = g;
        }
        size_t at, len;
        int has = flag_has(cur, fl, &at, &len);
        char *l = lab[i];
        size_t dl = strcspn(doc, ".;:(");
        snprintf(l, 160, "%s%s   — %.*s", has ? "✓ " : "", fl, (int)PAP_MIN(dl, (size_t)70), doc);
        m[n++] = (MItem){ l, 1000 + i, 1 };
    }
    if (grp[0]) m[n++] = (MItem){ "<", 0, 1 };
    double mx = G.r_ov.x + G.r_ov.w / 2, my = G.r_ov.y + 140;
    for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_CFG && G.hot[i].arg == 330) { mx = G.hot[i].r.x; my = G.hot[i].r.y + G.hot[i].r.h; }
    int a = pop_menu(m, n, mx, my);
    free(m);
    free(lab);
    if (a < 1000) return;
    const char *g, *doc, *fl = flag_at(a - 1000, &g, &doc);
    size_t at, len;
    if (flag_has(cur, fl, &at, &len)) { flag_drop(cur, at, len); msg("Removed %s", fl); }
    else {
        if (!strcmp(g, "Optimisation") && fl[1] == 'O') {
            for (const char *o = cur; (o = strstr(o, "-O"));) {
                size_t ot = (size_t)(o - cur), ol = strcspn(o, " ");
                if (ot == 0 || cur[ot - 1] == ' ') flag_drop(cur, ot, ol);
                else o += 2;
            }
        }
        size_t k = strlen(cur);
        snprintf(cur + k, sizeof(r->f[0]) - k, "%s%s", k ? " " : "", fl);
        size_t fl2 = strlen(fl);
        int attached = fl[fl2 - 1] == '=' || fl[fl2 - 1] == ',' || !strcmp(fl, "-D") || !strcmp(fl, "-U") || !strcmp(fl, "-I") || !strcmp(fl, "-l") || !strcmp(fl, "-L");
        int separate = !strcmp(fl, "-isystem") || !strcmp(fl, "-include") || !strcmp(fl, "-framework") || !strcmp(fl, "-rpath") || !strcmp(fl, "-o") || !strcmp(fl, "-x");
        k = strlen(cur);
        if (separate) snprintf(cur + k, sizeof(r->f[0]) - k, " ");
        msg(attached || separate ? "%s added — type its value right after it" : "%s added", fl);
    }
    G.cfg_field = 7;
    cfg_field_load();
}
void cfg_act(int arg) {
    cfg_field_store();
    if (arg < 100) { if (arg < G.cfg_n) G.cfg_sel = arg; }
    else if (arg < 200) G.cfg_field = arg - 100;
    else if (arg < 210 && G.cfg_sel >= 0) G.cfg_list[G.cfg_sel].release = arg - 200;
    else if (arg < 220 && G.cfg_sel >= 0) G.cfg_list[G.cfg_sel].san = arg - 210;
    else if ((arg == 300 || arg == 302) && G.cfg_n < 60) {
        G.cfg_list = xrealloc(G.cfg_list, sizeof(RunCfg) * (size_t)(G.cfg_n + 1));
        RunCfg *r = &G.cfg_list[G.cfg_n];
        if (arg == 302 && G.cfg_sel >= 0) { *r = G.cfg_list[G.cfg_sel]; snprintf(r->name, sizeof(r->name), "%.56s copy", G.cfg_list[G.cfg_sel].name); }
        else {
            memset(r, 0, sizeof(*r));
            Doc *d = app_doc();
            snprintf(r->name, sizeof(r->name), "%.50s%s", d ? d->name : "Config", G.cfg_n ? " (2)" : "");
        }
        G.cfg_sel = G.cfg_n++;
        G.cfg_field = 0;
    } else if (arg == 301 && G.cfg_sel >= 0) {
        memmove(G.cfg_list + G.cfg_sel, G.cfg_list + G.cfg_sel + 1, sizeof(RunCfg) * (size_t)(G.cfg_n - G.cfg_sel - 1));
        G.cfg_n--;
        G.cfg_sel = PAP_MIN(G.cfg_sel, G.cfg_n - 1);
    } else if ((arg == 310 || arg == 311) && G.cfg_sel >= 0) {
        char *p = plat_open_panel();
        if (p) { snprintf(G.cfg_list[G.cfg_sel].f[arg == 310 ? RC_CWD : RC_INPUT], sizeof(G.cfg_list[0].f[0]), "%s", p); free(p); }
    } else if (arg == 330 && G.cfg_sel >= 0) {
        cfg_flag_menu();
        return;
    } else if (arg == 320 && G.cfg_sel >= 0) {
        static const char *const cs[] = { "c89", "c99", "c11", "c17", "c23", "gnu89", "gnu99", "gnu11", "gnu17", "gnu23" };
        static const char *const ps[] = { "c++98", "c++11", "c++14", "c++17", "c++20", "c++23", "c++26", "gnu++17", "gnu++20", "gnu++23" };
        RunCfg *r = &G.cfg_list[G.cfg_sel];
        MItem m[26];
        char lab[26][48];
        int n = 0;
        snprintf(lab[n], sizeof(lab[0]), "%sLanguage default (C gnu17 · C++ c++20)", r->std[0] ? "" : "✓ ");
        m[n] = (MItem){ lab[n], 1000, 1 };
        n++;
        m[n++] = (MItem){ "-", 0, 0 };
        for (size_t i = 0; i < PAP_COUNTOF(cs); i++) { snprintf(lab[n], sizeof(lab[0]), "%sC  %s", strcmp(r->std, cs[i]) ? "" : "✓ ", cs[i]); m[n] = (MItem){ lab[n], 1001 + (int)i, 1 }; n++; }
        m[n++] = (MItem){ "-", 0, 0 };
        for (size_t i = 0; i < PAP_COUNTOF(ps); i++) { snprintf(lab[n], sizeof(lab[0]), "%sC++  %s", strcmp(r->std, ps[i]) ? "" : "✓ ", ps[i]); m[n] = (MItem){ lab[n], 1101 + (int)i, 1 }; n++; }
        double mx = G.r_ov.x + G.r_ov.w / 2, my = G.r_ov.y + 140;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_CFG && G.hot[i].arg == 320) { mx = G.hot[i].r.x; my = G.hot[i].r.y + G.hot[i].r.h; }
        int a = pop_menu(m, n, mx, my);
        if (a == 1000) r->std[0] = 0;
        else if (a > 1000 && a < 1001 + (int)PAP_COUNTOF(cs)) snprintf(r->std, sizeof(r->std), "%s", cs[a - 1001]);
        else if (a > 1100 && a < 1101 + (int)PAP_COUNTOF(ps)) snprintf(r->std, sizeof(r->std), "%s", ps[a - 1101]);
    } else if (arg == 400) { ov_commit(0); return; }
    else if (arg == 401) { G.ov = OV_NONE; return; }
    cfg_field_load();
}
void rc_path(const char *in, char *out, size_t cap, const char *base) {
    const char *home = getenv("HOME");
    if (in[0] == '~' && home) snprintf(out, cap, "%s%s", home, in + 1);
    else if (in[0] != '/' && base && *base) snprintf(out, cap, "%s/%s", base, in);
    else snprintf(out, cap, "%s", in);
}
void rc_apply(RunCfg *rc, Str *cmd, char *cwd, size_t cap, int dbg) {
    if (!rc) return;
    if (rc->f[RC_CWD][0]) { char t[PATH_MAX]; rc_path(rc->f[RC_CWD], t, sizeof(t), cwd); snprintf(cwd, cap, "%s", t); }
    if (rc->f[RC_ENV][0]) {
        Str e = { 0 };
        str_cat(&e, "export ");
        str_cat(&e, rc->f[RC_ENV]);
        str_cat(&e, "; ");
        str_cat(&e, cmd->s ? cmd->s : "");
        free(cmd->s);
        *cmd = e;
    }
    if (rc->f[RC_ARGS][0]) { str_cat(cmd, " "); str_cat(cmd, rc->f[RC_ARGS]); }
    if (rc->f[RC_INPUT][0] && dbg == DBG_NONE) {
        char t[PATH_MAX];
        rc_path(rc->f[RC_INPUT], t, sizeof(t), cwd);
        str_cat(cmd, " < ");
        str_q(cmd, t);
    }
}
