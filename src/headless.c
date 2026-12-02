#include "app.h"
#include "gitdiff.h"
#include "wrap.h"
#include "dap.h"
#include "lsp.h"
#include "tools.h"
#include "structure.h"
#include "search.h"
#include "api.h"
#include "perf.h"
#include "keys.h"
#include "reap.h"
#include "git.h"
#include "analyze.h"
#include "prof.h"
#include "conv.h"
#include "flags.h"
#include "toolkit.h"
#include "rpc.h"
#include "rules.h"
#ifdef __has_feature
#if __has_feature(address_sanitizer)
#define FRAME_LIMIT 1500
#endif
#endif
#ifndef FRAME_LIMIT
#define FRAME_LIMIT 250
#endif
#include <ImageIO/ImageIO.h>
#include <sys/stat.h>
#include <math.h>
#include <unistd.h>
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}
static void bench_file(const char *path) {
    char err[1024];
    double t0 = now_ms();
    Doc *d = doc_open(path, err, sizeof(err));
    double topen = now_ms() - t0;
    if (!d) { printf("  %s\n", err); return; }
    uint64_t lines = doc_line_count(d);
    printf("file           %s\n", d->name);
    printf("size           %.1f MB, %llu lines\n", d->len / 1048576.0, (unsigned long long)lines);
    printf("open + index   %.2f ms  (%.2f GB/s)\n", topen, d->len / 1e9 / (topen / 1000.0));
    const int N = 1000000;
    volatile uint64_t sink = 0;
    t0 = now_ms();
    for (int i = 0; i < N; i++) sink += doc_line_start(d, rnd() % lines);
    double t = now_ms() - t0;
    printf("line → offset  %.0f ns / lookup (1M random)\n", t * 1e6 / N);
    t0 = now_ms();
    for (int i = 0; i < N; i++) sink += doc_line_of(d, d->len ? rnd() % d->len : 0);
    t = now_ms() - t0;
    printf("offset → line  %.0f ns / lookup (1M random)\n", t * 1e6 / N);
    static char buf[LINE_CAP];
    static uint8_t cls[LINE_CAP];
    const int F = 2000;
    t0 = now_ms();
    for (int f = 0; f < F; f++) {
        uint64_t top = rnd() % lines;
        int st = 0;
        for (int k = 0; k < 60 && top + (uint64_t)k < lines; k++) {
            uint64_t ls = doc_line_start(d, top + k), le = doc_line_end(d, top + k);
            uint64_t n = doc_read(d, ls, PAP_MIN(le - ls, (uint64_t)LINE_CAP), buf);
            st = lex_line(d->lang, buf, (int)n, cls, st);
        }
    }
    t = now_ms() - t0;
    printf("frame text     %.1f µs / 60 lines (read + highlight, %s)\n", t * 1000.0 / F, lang_label(d->lang));
    const int E = 20000;
    t0 = now_ms();
    for (int i = 0; i < E; i++) {
        uint64_t at = d->len ? rnd() % d->len : 0;
        if (i % 3 == 2) doc_delete(d, at, 3);
        else doc_insert(d, at, i % 7 ? "x" : "\n", 1);
    }
    t = now_ms() - t0;
    printf("edits          %.2f µs / edit (20k random inserts/deletes, %u pieces)\n", t * 1000.0 / E, d->npc);
    lines = doc_line_count(d);
    t0 = now_ms();
    for (int i = 0; i < N; i++) sink += doc_line_start(d, rnd() % lines);
    t = now_ms() - t0;
    printf("line → offset  %.0f ns / lookup after edits\n", t * 1e6 / N);
    const char *needle = "rosetta-needle-that-is-not-there";
    t0 = now_ms();
    int64_t r = doc_find(d, 0, needle, strlen(needle), 0);
    t = now_ms() - t0;
    printf("full search    %.1f ms  (%.2f GB/s, %s)\n", t, d->len / 1e9 / (t / 1000.0), r < 0 ? "no match" : "match");
    d->wrap = 1;
    t0 = now_ms();
    wrap_build(d, 100);
    t = now_ms() - t0;
    printf("soft wrap      %.1f ms  (index at 100 columns: %d lines wrap, +%lld rows)\n", t, d->nw, (long long)wrap_before(d, (int64_t)d->lf + 1));
    t0 = now_ms();
    wrap_build(d, 40);
    t = now_ms() - t0;
    printf("soft wrap      %.1f ms  (index at 40 columns: %d lines wrap, +%lld rows)\n", t, d->nw, (long long)wrap_before(d, (int64_t)d->lf + 1));
    (void)sink;
    doc_free(d);
}
static void bench_dir(const char *path) {
    double t0 = now_ms();
    Project *p = proj_open(path);
    if (!p) { printf("  cannot open %s\n", path); return; }
    proj_wait(p);
    double t = now_ms() - t0;
    printf("project        %s\n", p->name);
    printf("scan           %u files, %u folders in %.1f ms\n", p->nfiles, p->ndirs, t);
    const char *qs[] = { "main", "rdme", "test", "a" };
    for (size_t i = 0; i < PAP_COUNTOF(qs); i++) {
        uint32_t out[50];
        t0 = now_ms();
        int n = proj_fuzzy(p, qs[i], out, 50);
        t = now_ms() - t0;
        printf("fuzzy \"%s\"%*s %.2f ms, %d hits%s%s\n", qs[i], (int)(8 - strlen(qs[i])), "", t, n,
               n ? " — best: " : "", n ? proj_rel(p, out[0]) : "");
    }
    proj_free(p);
}
static int bench(int argc, char **argv) {
    if (argc < 1) { fprintf(stderr, "usage: rosetta --bench <file-or-folder>...\n"); return 2; }
    for (int i = 0; i < argc; i++) {
        struct stat st;
        if (stat(argv[i], &st) != 0) { fprintf(stderr, "cannot stat %s\n", argv[i]); continue; }
        printf("\n");
        if (S_ISDIR(st.st_mode)) bench_dir(argv[i]);
        else bench_file(argv[i]);
    }
    return 0;
}
static int write_png(CGImageRef img, const char *path);
static void type_chars(const char *s) { for (; *s; s++) { char ch[2] = { *s, 0 }; app_insert_text(ch); } }
static void draw_offscreen(void) {
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, (size_t)G.w, (size_t)G.h, 8, 0, cs, kCGImageAlphaPremultipliedLast);
    CGContextTranslateCTM(c, 0, G.h);
    CGContextScaleCTM(c, 1, -1);
    app_draw(c);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
}
static void snapshot_to(const char *path) {
    app_resize(1280, 820);
    app_layout();
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, 1280 * 2, 820 * 2, 8, 0, cs, kCGImageAlphaPremultipliedLast);
    CGContextTranslateCTM(c, 0, 820 * 2);
    CGContextScaleCTM(c, 2, -2);
    app_draw(c);
    CGImageRef img = CGBitmapContextCreateImage(c);
    write_png(img, path);
    CGImageRelease(img);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
}
static int write_png(CGImageRef img, const char *path) {
    CFStringRef ps = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, ps, kCFURLPOSIXPathStyle, false);
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, NULL);
    int ok = 0;
    if (dst) {
        CGImageDestinationAddImage(dst, img, NULL);
        ok = CGImageDestinationFinalize(dst);
        CFRelease(dst);
    }
    CFRelease(url);
    CFRelease(ps);
    return ok;
}
static int wait_until(int (*cond)(void), double ms);
static int c_idle(void);
static int c_git(void);
static int c_running(void);
static int c_never(void);
static int c_stopped(void);
static void click_hot(int id, int arg);
static int c_asm_ready(void);
static int c_ready(void);
static int snapshot(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "usage: rosetta --snapshot out.png [--size WxH] [--demo] [--goto-file QUERY] [--find TEXT] [--line N] paths...\n");
        return 2;
    }
    const char *out = argv[0];
    int w = 1280, h = 820, demo = 0, tools = 0;
    const char *goto_q = NULL, *find_q = NULL, *line_q = NULL, *snip_q = NULL, *first = NULL, *last = NULL;
    int split = 0, ren = 0, asmq = 0;
    const char *tk_q = NULL, *qf_line = NULL, *ref_q = NULL;
    double idle_s = 0;
    int nframes = 0;
    double tk_sy = 0;
    const char *langs_q = NULL, *type_q = NULL, *shell_q = NULL;
    int docs = 0, run = 0, runcfg = 0, bpdemo = 0, tabq = -1, setq = 0, refopen = 0, stackq = 0, covq = 0, refsq = 0, commitq = -1;
    const char *cmpq = NULL;
    G.headless = 1;
    G.no_lsp = getenv("ROSETTA_NO_LSP") != NULL;
    app_init();
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--size")) sscanf(argv[i + 1], "%dx%d", &w, &h);
    app_resize(w, h);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--size") && i + 1 < argc) { i++; continue; }
        if (!strcmp(argv[i], "--demo")) { demo = 1; continue; }
        if (!strcmp(argv[i], "--tools")) { tools = 1; continue; }
        if (!strcmp(argv[i], "--goto-file") && i + 1 < argc) { goto_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--find") && i + 1 < argc) { find_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--line") && i + 1 < argc) { line_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--snippet") && i + 1 < argc) { snip_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--split")) { split = 1; continue; }
        if (!strcmp(argv[i], "--stack")) { split = 2; continue; }
        if (!strcmp(argv[i], "--rename")) { ren = 1; continue; }
        if (!strcmp(argv[i], "--langs") && i + 1 < argc) { langs_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--type") && i + 1 < argc) { type_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--docs")) { docs = 1; continue; }
        if (!strcmp(argv[i], "--asm")) { asmq = 1; continue; }
        if (!strcmp(argv[i], "--ref") && i + 1 < argc) { ref_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--quickfix") && i + 1 < argc) { qf_line = argv[++i]; continue; }
        if (!strcmp(argv[i], "--toolkit") && i + 1 < argc) { tk_q = argv[++i]; continue; }
        if (!strcmp(argv[i], "--toolkit-scroll") && i + 1 < argc) { tk_sy = atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--gutter") && i + 1 < argc) { G.gutter_set = atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--zoom") && i + 1 < argc) { G.font_size = atof(argv[++i]); ui_fonts_init(G.font_size); continue; }
        if (!strcmp(argv[i], "--idle") && i + 1 < argc) { idle_s = atof(argv[++i]); continue; }
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) { nframes = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--runcfg")) { runcfg = 1; continue; }
        if (!strcmp(argv[i], "--bp")) { bpdemo = 1; continue; }
        if (!strcmp(argv[i], "--settings")) { setq = 1; continue; }
        if (!strcmp(argv[i], "--tab") && i + 1 < argc) { tabq = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--refopen")) { refopen = 1; continue; }
        if (!strcmp(argv[i], "--stackuse")) { stackq = 1; continue; }
        if (!strcmp(argv[i], "--cov")) { covq = 1; continue; }
        if (!strcmp(argv[i], "--compare") && i + 1 < argc) { cmpq = argv[++i]; continue; }
        if (!strcmp(argv[i], "--commit") && i + 1 < argc) { commitq = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--refs") && i + 1 < argc) { refsq = atoi(argv[++i]); continue; }
        if (!strcmp(argv[i], "--pfilter") && i + 1 < argc) { snprintf(G.prob_filter, sizeof(G.prob_filter), "%s", argv[++i]); continue; }
        if (!strcmp(argv[i], "--run")) { run |= 1; continue; }
        if (!strcmp(argv[i], "--debug")) { run |= 2; continue; }
        if (!strcmp(argv[i], "--shell") && i + 1 < argc) { shell_q = argv[++i]; continue; }
        app_open_path(argv[i]);
        if (!first) first = argv[i];
        last = argv[i];
        if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
    }
    app_resize(w, h);
    app_layout();
    if (split && first) {
        app_open_path(first);
        app_menu(M_SPLIT);
        if (split == 2) app_menu(M_SPLIT_ORIENT);
        if (last) app_open_path(last);
    }
    if (line_q) { app_menu(M_GOTO_LINE); app_insert_text(line_q); app_command("insertNewline:"); }
    if (ref_q) {
        app_menu(ref_q[0] == 'c' ? M_REF_C : ref_q[0] == 'r' ? M_REF_RULES : M_FLAGS);
        double t0 = now_ms();
        while (app_flags_loading() && now_ms() - t0 < 8000) wait_until(c_never, 30);
    }
    if (idle_s > 0) {
        draw_offscreen();
        double t0 = now_ms();
        while (now_ms() - t0 < idle_s * 1000) CFRunLoopRunInMode(kCFRunLoopDefaultMode, PAP_MAX(0.05, idle_s - (now_ms() - t0) / 1000), false);
    }
    if (tk_q) { if (!ref_q) app_menu(M_CONVERT); app_tool_set(tk_q); draw_offscreen(); G.tool_sy = tk_sy; }
    if (refopen && app_doc() && app_doc()->tool >= 2) {
        const int *rr;
        int rt = 0, rn = app_ref_rows(app_doc()->tool, tk_q ? tk_q : "", &rr, &rt);
        draw_offscreen();
        if (rn) click_hot(HOT_REF_ROW, rr[0]);
    }
    if (asmq && app_doc()) { app_menu(M_ASM); wait_until(c_asm_ready, 15000); app_layout(); }
    if (type_q && app_doc()) { app_command("moveToEndOfLine:"); type_chars(type_q); }
    if (docs && app_doc()) { app_command("moveWordLeft:"); app_menu(M_DOCS); }
    if (tabq == PT_GIT) { app_menu(M_GIT_SHOW); wait_until(c_git, 8000); }
    if (tabq >= 0) { G.show_panel = 1; G.panel_tab = tabq; }
    if (setq) {
        app_menu(M_SETTINGS);
        for (int i = 0; i < keys_count(); i++) if (keys_at(i)->tag == M_RUN) { G.key_rec = i; app_key_record("g", MOD_CMD); }
        for (int i = 0; i < keys_count(); i++) if (keys_at(i)->tag == M_STEP_OVER) G.key_rec = i;
    }
    if (runcfg && app_doc()) {
        app_menu(M_RUNCFG);
        click_hot(HOT_CFG, 300);
        app_command("deleteToBeginningOfLine:");
        app_insert_text("Release with data");
        click_hot(HOT_CFG, 201);
        click_hot(HOT_CFG, 211);
        click_hot(HOT_CFG, 101);
        app_insert_text("--verbose data.txt");
        click_hot(HOT_CFG, 103);
        app_insert_text("DEBUG=1");
        if (getenv("PAP_FLAGS")) { G.cfg_list[G.cfg_sel].std[0] = 0; snprintf(G.cfg_list[G.cfg_sel].std, sizeof(G.cfg_list[0].std), "c11"); click_hot(HOT_CFG, 107); app_insert_text(getenv("PAP_FLAGS")); }
    }
    if (bpdemo && app_doc()) {
        Doc *d = app_doc();
        G.dbg_line = -1;
        app_menu(M_GOTO_LINE); app_insert_text("3"); app_command("insertNewline:"); app_menu(M_TOGGLE_BP);
        app_menu(M_GOTO_LINE); app_insert_text("5"); app_command("insertNewline:"); app_menu(M_TOGGLE_BP);
        G.test_pick = 1;
        draw_offscreen();
        app_mouse(3, G.r_gutter.x + 4, G.r_text.y + 4.5 * G.lh - d->sy, 1, 0);
        G.test_pick = -1;
        app_mouse_moved(G.r_gutter.x + 6, G.r_text.y + 6.5 * G.lh - d->sy);
    }
    if (getenv("PAP_PVIEW") && app_doc()) {
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        double t0 = now_ms();
        while (now_ms() - t0 < 1800) wait_until(c_never, 50);
        G.prof_secs = 2;
        app_menu(M_PROFILE);
        app_menu(M_LEAKS);
        app_menu(M_VMMAP);
        const Prof *pr = prof_get();
        t0 = now_ms();
        while ((pr->busy[0] || pr->busy[1] || pr->busy[2]) && now_ms() - t0 < 30000) wait_until(c_never, 100);
        G.show_panel = 1;
        G.panel_tab = PT_PERF;
        G.perf_view = atoi(getenv("PAP_PVIEW"));
        if (G.perf_view == 2 && pr->nleaks) pr->leaks[0].open = 1;
    }
    if (covq && app_doc()) {
        Doc *cd = app_doc();
        app_menu(M_COVERAGE);
        wait_until(c_running, 20000);
        wait_until(c_idle, 20000);
        double t0 = now_ms();
        while (now_ms() - t0 < 10000 && cov_line(cd, 0) < 0) {
            int any = 0;
            for (int64_t l = 0; l <= (int64_t)cd->lf && !any; l++) any = cov_line(cd, l) >= 0;
            if (any) break;
            wait_until(c_never, 50);
        }
        G.show_panel = 0;
    }
    if (refsq && app_doc()) {
        Doc *rd = app_doc();
        wait_until(c_ready, 15000);
        rd->cur = rd->anchor = (uint64_t)abs(refsq);
        app_menu(refsq < 0 ? M_CALLERS : M_FIND_REFS);
        double t0 = now_ms();
        while (now_ms() - t0 < 8000 && G.ov != OV_REFS) wait_until(c_never, 50);
    }
    if (cmpq && app_doc()) {
        size_t n = 0;
        FILE *cf = fopen(cmpq, "r");
        char *cb = xcalloc(1, 1 << 20);
        if (cf) { n = fread(cb, 1, (1 << 20) - 1, cf); fclose(cf); }
        plat_clipboard_set(cb, n);
        free(cb);
        app_menu(M_DIFF_CLIP);
    }
    if (commitq >= 0) {
        app_menu(M_GIT_SHOW);
        wait_until(c_git, 8000);
        wait_until(c_never, 800);
        click_hot(HOT_GIT_COMMIT, commitq);
        click_hot(HOT_GIT_CFILE, 0);
    }
    if (stackq && app_doc()) {
        app_menu(M_STACK);
        double t0 = now_ms();
        while (now_ms() - t0 < 15000 && strncmp(app_doc()->name, "Stack", 5)) wait_until(c_never, 50);
    }
    if ((run & 1) && app_doc()) { app_menu(M_RUN); wait_until(c_running, 20000); wait_until(c_idle, 20000); }
    if (tabq >= 0 && (run & 1)) G.panel_tab = tabq;
    if (qf_line && app_doc()) {
        wait_until(c_never, 300);
        app_menu(M_GOTO_LINE);
        app_insert_text(qf_line);
        app_command("insertNewline:");
        draw_offscreen();
        app_menu(M_QUICKFIX);
    }
    if ((run & 2) && app_doc()) { app_menu(M_DEBUG); fprintf(stderr, "after M_DEBUG: state %d msg “%s”\n", run_state(), G.msg); wait_until(c_running, 30000); wait_until(c_stopped, 30000); double t0 = now_ms(); while (now_ms() - t0 < 1500) wait_until(c_never, 50); fprintf(stderr, "state %d line %lld\n", run_state(), (long long)G.dbg_line); }
    if (getenv("PAP_MEM") && dap_active()) {
        for (int k = getenv("PAP_PRESTEP") ? atoi(getenv("PAP_PRESTEP")) : 0; k > 0; k--) { app_menu(M_STEP_OVER); double tc = now_ms(); while (now_ms() - tc < 1200) wait_until(c_never, 50); }
        app_menu(M_VIEW_MEMORY);
        G.ov_text[0] = 0;
        G.ov_len = 0;
        app_insert_text(getenv("PAP_MEM"));
        app_command("insertNewline:");
        double t0 = now_ms();
        while (now_ms() - t0 < 1500) wait_until(c_never, 50);
        for (int k = getenv("PAP_MEMSTEP") ? atoi(getenv("PAP_MEMSTEP")) : 0; k > 0; k--) {
            app_menu(M_STEP_OVER);
            t0 = now_ms();
            while (now_ms() - t0 < 1500) wait_until(c_never, 50);
        }
        G.mem_sel = G.mem_sel0 = (int64_t)G.mem_target + 4;
        G.mem_sel = (int64_t)G.mem_target + 11;
    }
    if (getenv("PAP_WATCH") && dap_active()) {
        char wl[1024];
        snprintf(wl, sizeof(wl), "%s", getenv("PAP_WATCH"));
        for (char *save = NULL, *t = strtok_r(wl, ";", &save); t; t = strtok_r(NULL, ";", &save)) {
            char *hs = strchr(t, '#');
            if (hs) *hs = 0;
            dap_watch_add(t);
            int nw;
            DWatch *ww = dap_watches(&nw);
            if (hs && nw) ww[nw - 1].fmt = atoi(hs + 1);
        }
        double t0 = now_ms();
        while (now_ms() - t0 < 1200) wait_until(c_never, 50);
        int nw;
        DWatch *ww = dap_watches(&nw);
        if (nw) dap_toggle(&ww[0].root);
        t0 = now_ms();
        while (now_ms() - t0 < 1200) wait_until(c_never, 50);
        G.show_panel = 1;
        G.panel_tab = PT_WATCH;
    }
    if (shell_q) {
        app_menu(M_TERMINAL);
        wait_until(shell_alive, 5000);
        double t0 = now_ms();
        while (now_ms() - t0 < 800) wait_until(c_never, 50);
        app_insert_text(shell_q);
        app_command("insertNewline:");
        t0 = now_ms();
        while (now_ms() - t0 < 1500) wait_until(c_never, 50);
    }
    if (demo) app_demo_state();
    if (langs_q) { if (!app_doc()) app_menu(M_NEW); app_menu(M_LANG); app_insert_text(langs_q); if (getenv("PAP_COMMIT")) { draw_offscreen(); app_command("insertNewline:"); } }
    if (ren && app_doc()) { app_command("moveWordRight:"); app_command("moveWordLeft:"); app_menu(M_RENAME); }
    if (snip_q && app_doc()) {
        app_command("moveToEndOfLine:");
        app_command("insertNewline:");
        app_insert_text(snip_q);
        G.comp_open = 0;
        app_command("insertTab:");
    }
    if (find_q) { app_menu(M_FIND); app_insert_text(find_q); }
    if (goto_q) { app_menu(M_GOTO_FILE); app_insert_text(goto_q); }
    if (tools) {
        app_menu(M_TOOLS);
        const ToolRow *tr;
        double t0 = now_ms();
        while (tools_rows(&tr) < 0 && now_ms() - t0 < 30000) usleep(20000);
        app_on_wakeup();
        fprintf(stderr, "tools detected in %.0f ms\n", now_ms() - t0);
    }
    const int scale = 2;
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, (size_t)w * scale, (size_t)h * scale, 8, 0, cs, kCGImageAlphaPremultipliedLast);
    CGContextTranslateCTM(c, 0, h * scale);
    CGContextScaleCTM(c, scale, -scale);
    double t0 = now_ms();
    app_draw(c);
    double t = now_ms() - t0;
    if (nframes > 0) {
        double f0 = now_ms();
        for (int i = 0; i < nframes; i++) app_draw(c);
        fprintf(stderr, "frames: %d full redraws, %.3f ms each\n", nframes, (now_ms() - f0) / nframes);
    }
    CGImageRef img = CGBitmapContextCreateImage(c);
    int ok = write_png(img, out);
    CGImageRelease(img);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
    fprintf(stderr, "snapshot %s (%dx%d @%dx), frame drawn in %.2f ms\n", ok ? out : "FAILED", w, h, scale, t);
    return ok ? 0 : 1;
}
static int wait_until(int (*cond)(void), double ms) {
    double t0 = now_ms();
    while (now_ms() - t0 < ms) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true);
        app_on_wakeup();
        if (cond()) return 1;
        usleep(1000);
    }
    app_on_wakeup();
    return cond();
}
static int c_idle(void) { return run_state() == RS_IDLE; }
static int c_git(void) { return git_info()->loaded && !git_info()->busy; }
static uint64_t GW_GEN;
static int c_gitgen(void) { return git_info()->gen > GW_GEN && !git_info()->busy; }
static void git_sync(void) {
    for (int i = 0; i < 2; i++) {
        GW_GEN = git_info()->gen;
        git_reload();
        wait_until(c_gitgen, 15000);
    }
}
static void click_hot(int id, int arg) {
    draw_offscreen();
    for (int i = G.nhot - 1; i >= 0; i--)
        if (G.hot[i].id == id && G.hot[i].arg == arg) {
            double x = G.hot[i].r.x + G.hot[i].r.w / 2, y = G.hot[i].r.y + G.hot[i].r.h / 2;
            app_mouse(0, x, y, 1, 0);
            app_mouse(2, x, y, 1, 0);
            return;
        }
}
static int c_never(void) { return 0; }
static void click_hot_right(int id, int arg) {
    draw_offscreen();
    for (int i = G.nhot - 1; i >= 0; i--)
        if (G.hot[i].id == id && G.hot[i].arg == arg) { app_mouse(3, G.hot[i].r.x + G.hot[i].r.w / 2, G.hot[i].r.y + G.hot[i].r.h / 2, 1, 0); return; }
}
static int menu_at(const char *head, const char *item) {
    int i = 0, seen = !head;
    for (const char *p = G.test_menu; *p; i++) {
        size_t l = strcspn(p, "|"), o = *p == '!';
        const char *w = seen ? item : head;
        if (l - o == strlen(w) && !strncmp(p + o, w, l - o)) { if (seen) return i; seen = 1; }
        p += l + (p[l] == '|');
    }
    return -1;
}
static char *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *o = xcalloc((size_t)(sz > 0 ? sz : 0) + 1, 1);
    size_t g = sz > 0 ? fread(o, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (n) *n = g;
    return o;
}
static int br_idx(const char *nm) {
    for (int i = 0; i < git_info()->nbr; i++) if (!strcmp(git_info()->br[i].name, nm)) return i;
    return -1;
}
static int br_show(int bi) {
    for (int sy = 0; sy < 4000; sy += 40) {
        G.gitb_sy = sy;
        draw_offscreen();
        for (int i = 0; i < G.nhot; i++)
            if (G.hot[i].id == HOT_GIT_BRANCH && G.hot[i].arg == bi && G.hot[i].r.y >= G.r_git_br.y && G.hot[i].r.y + G.hot[i].r.h <= G.r_git_br.y + G.r_git_br.h) return 1;
    }
    return 0;
}
static int br_pick(const char *nm, const char *head, const char *item, int alert) {
    int bi = br_idx(nm);
    G.test_menu[0] = 0;
    if (!br_show(bi)) return 0;
    G.test_pick = -1;
    click_hot_right(HOT_GIT_BRANCH, bi);
    int k = menu_at(head, item);
    if (bi < 0 || k < 0) return 0;
    G.test_pick = k;
    G.test_alert = alert;
    GW_GEN = git_info()->gen;
    click_hot_right(HOT_GIT_BRANCH, bi);
    G.test_pick = -1;
    G.test_alert = 0;
    return 1;
}
static int git_head_row(void) {
    for (int i = 0; i < git_info()->nlog; i++) if (git_info()->log[i].head) return i;
    return -1;
}
static Doc *asm_find(void) {
    for (int i = 0; i < G.ndocs; i++) if (!strncmp(G.docs[i]->name, "Assembly · ", strlen("Assembly · "))) return G.docs[i];
    return NULL;
}
static const char *AS_WANT;
static int c_asm_has(void) {
    Doc *d = asm_find();
    if (!d) return 0;
    char *t = doc_text(d, 0, d->len);
    int ok = strstr(t, AS_WANT) != NULL;
    free(t);
    return ok;
}
static int c_asm_ready(void) {
    Doc *d = asm_find();
    if (!d) return 0;
    char *t = doc_text(d, 0, d->len);
    int ok = !strstr(t, "; compiling…");
    free(t);
    return ok;
}
static int line_with(Doc *d, const char *w) {
    char *t = doc_text(d, 0, d->len), *q = strstr(t, w);
    int L = -1;
    if (q) { L = 0; for (char *x = t; x < q; x++) L += *x == '\n'; }
    free(t);
    return L;
}
static void mem_xy(uint64_t a, double *x, double *y) {
    int64_t off = (int64_t)(a - G.mem_addr), cols = PAP_MAX(G.mem_cols, 8), row = off / cols;
    G.mem_sy = PAP_MAX(0.0, (double)(row - 2) * G.lh);
    draw_offscreen();
    *x = G.mem_colx[0] + (double)((off % cols) / G.mem_col_size[0]) * G.mem_colp[0] + 2;
    *y = G.mem_gy + (double)row * G.lh - G.mem_sy + G.lh / 2;
}
static int c_stopped(void) { return run_state() != RS_RUNNING; }
static Term *TH_T;
static const char *TH_S;
static int term_has(Term *t, const char *needle) {
    term_lock(t);
    char *s = term_text(t, term_dropped(t), 0, term_dropped(t) + term_lines(t) - 1, term_cols(t));
    term_unlock(t);
    int r = strstr(s, needle) != NULL;
    free(s);
    return r;
}
static int c_term(void) { return term_has(TH_T, TH_S); }
static int wait_term(Term *t, const char *s, double ms) { TH_T = t; TH_S = s; return wait_until(c_term, ms); }
static int c_sig(void) { return G.sig_open; }
static int c_hover(void) { return G.hover_visible; }
static int comp_has(const char *w) { for (int i = 0; i < G.ncomp; i++) if (!strcmp(G.comp[i].label, w)) return i + 1; return 0; }
static int c_lsp_on(void) { return lsp_active(app_doc()); }
static int c_paused_dbg(void) { return run_state() == RS_PAUSED && G.dbg_line >= 0; }
static int c_running(void) { return run_state() == RS_RUNNING; }
static DVar *local_var(const char *name) {
    int ns;
    DVar *sc = dap_scopes(&ns);
    for (int i = 0; ns && i < sc[0].nkids; i++) if (sc[0].kids[i].name && !strcmp(sc[0].kids[i].name, name)) return &sc[0].kids[i];
    return NULL;
}
static const char *VA_NAME;
static int VA_N;
static int c_viewed(void) { DVar *v = local_var(VA_NAME); return v && !v->loading && v->nkids == VA_N; }
static int c_local(void) { return local_var(VA_NAME) != NULL; }
static int c_diag(void) { const Diag *d; return lsp_diags(app_doc(), &d) > 0; }
static int c_lsp_items(void) { for (int i = 0; i < G.ncomp; i++) if (G.comp[i].lsp && !strncmp(G.comp[i].insert, "square", 6)) return 1; return 0; }
static int c_lsp_any(void) { for (int i = 0; i < G.ncomp; i++) if (G.comp[i].lsp) return 1; return 0; }
static int c_defline(void) { Doc *d = app_doc(); return d && doc_line_of(d, d->cur) == 1; }
static int c_search(void) { return !search_busy(); }
static int c_can_rename(void) { return lsp_can_rename(app_doc()); }
static int c_rename_done(void) { return !G.rename_busy; }
static int c_mem(void) { return G.mem_len > 0 || G.mem_err[0]; }
static int c_frames(void) { const DFrame *f; return dap_frames(&f) > 0 && dap_local("p", 1, NULL) != NULL; }
static void print_console_tail(int lines) {
    size_t n;
    char *s = con_copy_from(0, &n);
    const char *p = s + n;
    int k = 0;
    while (p > s && k <= lines) { p--; if (*p == '\n') k++; }
    printf("---- console (tail) ----\n%s\n------------------------\n", p == s ? p : p + 1);
    free(s);
}
static void type_overlay(const char *txt) {
    app_command("deleteToBeginningOfLine:");
    app_insert_text(txt);
    app_command("insertNewline:");
}
static FILE *xfopen(const char *p, const char *mode) {
    FILE *f = fopen(p, mode);
    if (!f) { fprintf(stderr, "selftest: cannot open %s\n", p); exit(2); }
    return f;
}
static char AUTO_REL[64];
static int c_auto_row(void) { return G.proj && proj_find_rel(G.proj, AUTO_REL) >= 0; }
static int c_auto_gone(void) { return !c_auto_row(); }
static int selftest(int argc, char **argv) {
    static char dir[PATH_MAX];
    mkdir(argc > 0 ? argv[0] : "/tmp", 0755);
    if (!realpath(argc > 0 ? argv[0] : "/tmp", dir)) { fprintf(stderr, "selftest: bad folder\n"); return 2; }
    const char *snap = argc > 1 ? argv[1] : NULL;
    G.headless = 1;
    app_init();
    app_resize(1280, 820);
    int fails = 0;
    char path[1024];
    snprintf(path, sizeof(path), "%s/sq.c", dir);
    FILE *f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n"
               "int main(void) {\n"
               "    int a[8];\n"
               "    for (int i = 0; i < 8; i++) a[i] = i * i;\n"
               "    int *p = a;\n"
               "    printf(\"sum=%%d\\n\", p[0] + p[7]);\n"
               "    return 0;\n"
               "}\n");
    fclose(f);
    app_open_path(path);
    app_menu(M_RUN);
    int ok = wait_until(c_idle, 30000);
    size_t n;
    char *con = con_copy_from(0, &n);
    int ran = ok && strstr(con, "sum=49") != NULL;
    free(con);
    printf("[%s] run C program (compile + run, output captured)\n", ran ? " ok " : "FAIL");
    fails += !ran;
    app_menu(M_GOTO_LINE);
    type_overlay("6");
    app_menu(M_TOGGLE_BP);
    app_menu(M_DEBUG);
    ok = wait_until(c_paused_dbg, 45000);
    printf("[%s] debug: stopped at breakpoint (line %lld)\n", ok && G.dbg_line == 5 ? " ok " : "FAIL", (long long)G.dbg_line + 1);
    fails += !(ok && G.dbg_line == 5);
    if (ok) {
        if (dap_active()) {
            int fr = wait_until(c_frames, 5000);
            const DFrame *fs;
            int nf = dap_frames(&fs);
            printf("[%s] dap: call stack (%d frames, top = %s) + locals (p = %s)\n", fr ? " ok " : "FAIL", nf,
                   nf ? fs[0].name : "?", dap_local("p", 1, NULL) ? dap_local("p", 1, NULL) : "?");
            fails += !fr;
            dap_watch_add("a[3] + a[4]");
            int nw;
            DWatch *w = dap_watches(&nw);
            double t0 = now_ms();
            while (now_ms() - t0 < 3000 && !(nw && w[nw - 1].value)) { app_on_wakeup(); usleep(10000); w = dap_watches(&nw); }
            int wok = nw && w[nw - 1].value && !strcmp(w[nw - 1].value, "25");
            printf("[%s] dap: watch a[3] + a[4] = %s\n", wok ? " ok " : "FAIL", nw && w[nw - 1].value ? w[nw - 1].value : "?");
            fails += !wok;
            VA_NAME = "p";
            VA_N = 8;
            wait_until(c_local, 5000);
            int va = dap_view_as_array(local_var("p"), 8) && wait_until(c_viewed, 5000);
            DVar *pv = local_var("p");
            printf("[%s] View as Array (right click): p → %d elements in the tree:", va ? " ok " : "FAIL", pv ? pv->nkids : 0);
            for (int i = 0; pv && i < pv->nkids; i++) printf(" %s", pv->kids[i].value ? pv->kids[i].value : "?");
            printf("\n");
            fails += !(va && pv && pv->nkids == 8 && pv->kids[7].value && !strcmp(pv->kids[7].value, "49"));
            app_menu(M_VIEW_MEMORY);
            app_command("deleteToBeginningOfLine:");
            app_insert_text("a");
            app_command("insertNewline:");
            wait_until(c_mem, 5000);
            int64_t mo = (int64_t)(G.mem_target - G.mem_addr);
            int mok = G.mem_len >= mo + 32 && G.mem[mo + 4] == 1 && G.mem[mo + 8] == 4;
            printf("[%s] memory view of “a”: %lld bytes, a[1] = %d, a[2] = %d\n", mok ? " ok " : "FAIL", (long long)G.mem_len,
                   G.mem_len > mo + 8 ? G.mem[mo + 4] : -1, G.mem_len > mo + 8 ? G.mem[mo + 8] : -1);
            fails += !mok;
            G.show_panel = 1;
            G.panel_tab = PT_WATCH;
            click_hot(HOT_WATCH_ADD, 0);
            int wopen = G.ov == OV_WATCH;
            app_command("deleteToBeginningOfLine:");
            app_insert_text("a[2] * 10");
            app_command("insertNewline:");
            w = dap_watches(&nw);
            t0 = now_ms();
            while (now_ms() - t0 < 3000 && !(nw && w[nw - 1].value)) { app_on_wakeup(); usleep(10000); w = dap_watches(&nw); }
            int wv = nw && w[nw - 1].value && !strcmp(w[nw - 1].value, "40");
            int before = nw;
            click_hot(HOT_WATCH_DEL, nw - 1);
            dap_watches(&nw);
            int wdel = nw == before - 1;
            G.panel_tab = PT_MEMORY;
            G.mem_len = 0;
            click_hot(HOT_MEM_ADDR, 0);
            int mopen = G.ov == OV_MEMORY;
            app_command("deleteToBeginningOfLine:");
            app_insert_text("&a[1]");
            app_command("insertNewline:");
            wait_until(c_mem, 5000);
            int64_t mo2 = (int64_t)(G.mem_target - G.mem_addr);
            int m2 = G.mem_len >= mo2 + 16 && G.mem[mo2] == 1 && G.mem[mo2 + 4] == 4;
            printf("[%s] Watches tab: + Add Watch… opens (%s), a[2] * 10 = 40 (%s), ✕ removes it (%s); Memory tab: Address… opens (%s), &a[1] shows 1, 4 (%s)\n",
                   wopen && wv && wdel && mopen && m2 ? " ok " : "FAIL", wopen ? "✓" : "✗", wv ? "✓" : "✗", wdel ? "✓" : "✗", mopen ? "✓" : "✗", m2 ? "✓" : "✗");
            fails += !(wopen && wv && wdel && mopen && m2);
            G.panel_tab = PT_DEBUG;
        }
        if (snap) {
            G.panel_tab = PT_DEBUG;
            app_layout();
            CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            CGContextRef c = CGBitmapContextCreate(NULL, 1280 * 2, 820 * 2, 8, 0, cs, kCGImageAlphaPremultipliedLast);
            CGContextTranslateCTM(c, 0, 820 * 2);
            CGContextScaleCTM(c, 2, -2);
            app_draw(c);
            CGImageRef img = CGBitmapContextCreateImage(c);
            write_png(img, snap);
            CGImageRelease(img);
            CGContextRelease(c);
            CGColorSpaceRelease(cs);
            G.panel_tab = 0;
        }
        app_menu(M_RUN);
        ok = wait_until(c_idle, 20000);
        printf("[%s] debug: continue → program finished, debugger exited\n", ok ? " ok " : "FAIL");
        fails += !ok;
    }
    if (dap_available("lldb-dap")) {
        snprintf(path, sizeof(path), "%s/pts.c", dir);
        f = xfopen(path, "w");
        fprintf(f, "#include <stdio.h>\n#include <stdlib.h>\n"
                   "typedef struct { int x, y; } Pt;\n"
                   "int main(void) {\n"
                   "    int n = 5;\n"
                   "    Pt *pts = malloc(n * sizeof(Pt));\n"
                   "    for (int i = 0; i < n; i++) { pts[i].x = i; pts[i].y = i * 10; }\n"
                   "    float *data = malloc(1000 * sizeof(float));\n"
                   "    for (int i = 0; i < 1000; i++) data[i] = i * 0.5f;\n"
                   "    printf(\"%%d %%f\\n\", pts[2].y, data[999]);\n"
                   "    data[0] = 1;\n"
                   "    return 0;\n"
                   "}\n");
        fclose(f);
        app_open_path(path);
        app_menu(M_GOTO_LINE);
        type_overlay("10");
        app_menu(M_TOGGLE_BP);
        app_menu(M_DEBUG);
        ok = wait_until(c_paused_dbg, 45000);
        if (ok) {
            VA_NAME = "pts";
            VA_N = 5;
            wait_until(c_local, 5000);
            G.va_count = 1;
            G.msg[0] = 0;
            app_va_open(local_var("pts"), 1);
            double tb = now_ms();
            while (!strstr(G.msg, "Showing all") && !strstr(G.msg, "does not point") && now_ms() - tb < 10000) wait_until(c_never, 50);
            int whole = G.va_count == 5 && strstr(G.msg, "Showing all 5 elements") != NULL && wait_until(c_viewed, 5000);
            printf("[%s] Show the Whole malloc Block: pts → %d elements from malloc(40) (%s)\n", whole ? " ok " : "FAIL", G.va_count, G.msg);
            fails += !whole;
            int sv = dap_view_as_array(local_var("pts"), 5) && wait_until(c_viewed, 5000);
            DVar *pv = local_var("pts");
            if (sv && pv) { dap_toggle(&pv->kids[2]); double t0 = now_ms(); while (now_ms() - t0 < 3000 && pv->kids[2].nkids < 2) { app_on_wakeup(); usleep(5000); pv = local_var("pts"); if (!pv) break; } }
            int sok = sv && pv && pv->kids[2].nkids == 2 && pv->kids[2].kids[1].value && !strcmp(pv->kids[2].kids[1].value, "20");
            printf("[%s] View as Array of a struct pointer: pts → 5 Pt, pts[2] expands to x = %s, y = %s\n", sok ? " ok " : "FAIL",
                   sok ? pv->kids[2].kids[0].value : "?", sok ? pv->kids[2].kids[1].value : "?");
            fails += !sok;
            VA_NAME = "data";
            VA_N = 1000;
            double t1 = now_ms();
            int dv = dap_view_as_array(local_var("data"), 1000) && wait_until(c_viewed, 10000);
            DVar *dvv = local_var("data");
            int dok = dv && dvv && dvv->kids[999].value && !strcmp(dvv->kids[999].value, "499.5");
            printf("[%s] View as Array: data → 1000 floats in %.0f ms, data[999] = %s\n", dok ? " ok " : "FAIL", now_ms() - t1,
                   dok ? dvv->kids[999].value : "?");
            fails += !dok;
            app_menu(M_STEP_OVER);
            wait_until(c_paused_dbg, 10000);
            VA_NAME = "pts";
            VA_N = 5;
            int kept = wait_until(c_viewed, 5000);
            printf("[%s] the view is remembered after a step: pts still shows %d elements\n", kept ? " ok " : "FAIL",
                   local_var("pts") ? local_var("pts")->nkids : 0);
            fails += !kept;
            if (snap) {
                char sp[1024];
                snprintf(sp, sizeof(sp), "%.*s_vars.png", (int)(strlen(snap) - 4), snap);
                G.show_panel = 1;
                G.panel_tab = PT_DEBUG;
                snapshot_to(sp);
            }
            app_menu(M_STOP);
            wait_until(c_idle, 5000);
        } else {
            printf("[FAIL] pts.c did not stop at its breakpoint\n");
            fails++;
        }
    }
    if (dap_available("lldb-dap")) {
        snprintf(path, sizeof(path), "%s/threads.c", dir);
        f = xfopen(path, "w");
        fputs("#include <pthread.h>\n#include <unistd.h>\nstatic volatile int go;\n"
              "static void *worker(void *a) {\n    int mine = 42;\n    while (!go) usleep(1000);\n    return a ? a : (void *)(long)mine;\n}\n"
              "int main(void) {\n    pthread_t t;\n    pthread_create(&t, 0, worker, 0);\n    usleep(200000);\n    int here = 7;\n    go = here;\n    pthread_join(t, 0);\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        app_menu(M_GOTO_LINE);
        type_overlay("14");
        app_menu(M_TOGGLE_BP);
        app_menu(M_DEBUG);
        int stop = wait_until(c_paused_dbg, 45000);
        double t0 = now_ms();
        const DThread *th = NULL;
        while (stop && dap_threads(&th) < 2 && now_ms() - t0 < 5000) wait_until(c_never, 20);
        int nth = dap_threads(&th), other = -1;
        for (int i = 0; i < nth; i++) if (th[i].id != dap_thread()) other = i;
        int64_t main_id = dap_thread();
        G.show_panel = 1;
        G.panel_tab = PT_DEBUG;
        G.test_pick = -1;
        click_hot(HOT_THREAD, 0);
        int listed = nth >= 2 && strstr(G.test_menu, "✓ ") != NULL;
        G.test_pick = other;
        click_hot(HOT_THREAD, 0);
        G.test_pick = -1;
        const DFrame *fr = NULL;
        DVar *mv = NULL;
        t0 = now_ms();
        while (now_ms() - t0 < 10000 && !((mv = local_var("mine")) && mv->value)) wait_until(c_never, 20);
        int nf = dap_frames(&fr), sel = dap_selected_frame();
        int sw = other >= 0 && dap_thread() != main_id && sel >= 0 && sel < nf && fr[sel].name && strstr(fr[sel].name, "worker") && mv && mv->value && !strcmp(mv->value, "42");
        int64_t wid = dap_thread();
        if (snap) {
            char sp[PATH_MAX];
            snprintf(sp, sizeof(sp), "%.*s-threads.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        app_menu(M_RUN);
        int done = wait_until(c_idle, 20000);
        printf("[%s] threads: the debugger lists %d threads (%s), picking the worker shows its stack and mine = 42 (%s), Continue finishes (%s)\n",
               listed && sw && done ? " ok " : "FAIL", nth, listed ? "✓" : "✗", sw ? "✓" : "✗", done ? "✓" : "✗");
        if (!(listed && sw && done)) printf("       stop %d menu “%s” thread %lld main %lld frame “%s” mine “%s”\n", stop, G.test_menu, (long long)wid, (long long)main_id,
                                            sel >= 0 && sel < nf && fr[sel].name ? fr[sel].name : "", mv && mv->value ? mv->value : "");
        fails += !(listed && sw && done);
        if (!done) { app_menu(M_STOP); wait_until(c_idle, 5000); }
    }
    snprintf(path, sizeof(path), "%s/lsp.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n"
               "static int square(int x) { return x * x; }\n"
               "int main(void) {\n"
               "    int value = square(4);\n"
               "    printf(\"%%d\\n\", valu);\n"
               "    return 0;\n"
               "}\n");
    fclose(f);
    app_open_path(path);
    ok = wait_until(c_diag, 20000);
    {
        const Diag *dg;
        int nd = lsp_diags(app_doc(), &dg);
        int good = ok && nd > 0 && dg[0].line == 4 && dg[0].severity == 1;
        printf("[%s] clangd diagnostics: %d — line %d: %s\n", good ? " ok " : "FAIL", nd, nd ? dg[0].line + 1 : 0, nd ? dg[0].msg : "(none)");
        fails += !good;
    }
    app_menu(M_GOTO_LINE);
    type_overlay("6:14");
    app_command("insertNewline:");
    app_insert_text("s");
    app_insert_text("q");
    app_insert_text("u");
    ok = wait_until(c_lsp_items, 8000);
    printf("[%s] clangd completion for “squ”: %d items, first = %s%s%s\n", ok ? " ok " : "FAIL", G.ncomp,
           G.ncomp ? G.comp[0].label : "-", G.ncomp && G.comp[0].detail ? " — " : "", G.ncomp && G.comp[0].detail ? G.comp[0].detail : "");
    fails += !ok;
    if (ok) {
        app_command("insertNewline:");
        Doc *d = app_doc();
        uint64_t L = doc_line_of(d, d->cur);
        char *t = doc_text(d, doc_line_start(d, L), doc_line_end(d, L));
        int acc = strstr(t, "square") != NULL;
        printf("[%s] accept completion → line now “%s”\n", acc ? " ok " : "FAIL", t);
        fails += !acc;
        free(t);
    }
    if (snap) {
        char sp[1024];
        snprintf(sp, sizeof(sp), "%.*s_lsp.png", (int)(strlen(snap) - 4), snap);
        app_insert_text("(");
        app_command("deleteBackward:");
        app_command("deleteWordBackward:");
        app_insert_text("s");
        app_insert_text("q");
        wait_until(c_lsp_items, 5000);
        G.show_panel = 1;
        G.panel_tab = PT_PROBLEMS;
        snapshot_to(sp);
        app_command("cancelOperation:");
    }
    app_menu(M_GOTO_LINE);
    type_overlay("4:19");
    app_menu(M_GOTO_DEFINITION);
    ok = wait_until(c_defline, 5000);
    printf("[%s] go to definition of square → line %llu\n", ok ? " ok " : "FAIL", (unsigned long long)doc_line_of(app_doc(), app_doc()->cur) + 1);
    fails += !ok;
    snprintf(path, sizeof(path), "%s/cmp.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n#include <string.h>\nstruct point { int x; int y; };\nint main(void) {\n    struct point p = { 1, 2 };\n    \n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        wait_until(c_lsp_on, 15000);
        d->cur = d->anchor = doc_line_end(d, 5);
        G.sig_open = 0;
        type_chars("printf");
        int pop = wait_until(c_lsp_any, 8000) && G.comp_open && !strncmp(G.comp[0].label, "printf(", 7);
        app_command("insertTab:");
        wait_until(c_sig, 5000);
        char *t = doc_text(d, doc_line_start(d, 5), doc_line_end(d, 5));
        int ph = strstr(t, "printf(const char *") != NULL && d->cur > d->anchor;
        int sig = G.sig_open && strstr(G.sig_label, "printf(") && strstr(G.sig_label + G.sig_a, "const char");
        printf("[%s] C: typing the whole word “printf” opens the list (%s), Tab inserts “%s” with the argument selected (%s), signature “%s” (%s)\n",
               pop && ph && sig ? " ok " : "FAIL", pop ? "✓" : "✗", t + 4, ph ? "✓" : "✗", G.sig_open ? G.sig_label : "-", sig ? "✓" : "✗");
        fails += !(pop && ph && sig);
        free(t);
        app_command("cancelOperation:");
        d->anchor = doc_line_start(d, 5);
        d->cur = doc_line_end(d, 5);
        app_insert_text("    printf(\"hi\");");
        app_command("insertNewline:");
        type_chars("p.");
        int mem = wait_until(c_lsp_any, 8000) && G.ncomp == 2 && !strcmp(G.comp[0].label, "x") && !strcmp(G.comp[1].label, "y");
        app_command("cancelOperation:");
        d->anchor = doc_line_start(d, 6);
        d->cur = doc_line_end(d, 6);
        app_insert_text("    ");
        type_chars("strc");
        wait_until(c_lsp_any, 8000);
        int macro = 0;
        for (int i = 0; i < G.ncomp; i++) if (!strncmp(G.comp[i].label, "strcat(dest", 11)) macro = 1;
        int real = G.ncomp && !strcmp(G.comp[0].label, "strcat(char *, const char *)");
        printf("[%s] C: “p.” lists only the members x, y (%s); “strc” shows the real strcat, not the fortify macro (%s)\n",
               mem && real && !macro ? " ok " : "FAIL", mem ? "✓" : "✗", real && !macro ? "✓" : "✗");
        if (!(mem && real && !macro)) for (int i = 0; i < G.ncomp && i < 6; i++) printf("       %s\n", G.comp[i].label);
        fails += !(mem && real && !macro);
        app_command("cancelOperation:");
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/vec.cpp", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <vector>\nint main() {\n    std::vector<int> v;\n    \n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        wait_until(c_lsp_on, 15000);
        d->cur = d->anchor = doc_line_end(d, 3);
        G.sig_open = 0;
        type_chars("v.pu");
        int one = wait_until(c_lsp_any, 10000) && G.ncomp == 1 && !strncmp(G.comp[0].label, "push_back", 9);
        const char *what = one ? "push_back" : G.ncomp ? G.comp[0].label : "nothing";
        app_command("insertTab:");
        int sig = wait_until(c_sig, 5000) && strstr(G.sig_label, "push_back(");
        printf("[%s] C++: “v.pu” → only %s (no keywords or snippets after “.”), signature %s\n", one && sig ? " ok " : "FAIL",
               what, G.sig_open ? G.sig_label : "-");
        if (!(one && sig)) printf("       ncomp %d lsp %d pending %d status %s line “%s”\n", G.ncomp, G.ncomp_lsp, G.comp_pending, lsp_status(d) ? lsp_status(d) : "-",
                                  doc_text(d, doc_line_start(d, 3), doc_line_end(d, 3)));
        fails += !(one && sig);
        app_command("cancelOperation:");
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/words.adb", dir);
    f = xfopen(path, "w");
    fprintf(f, "var print_total: integer;\nvar printer_queue: integer;\n");
    fclose(f);
    app_open_path(path);
    app_menu(M_SELECT_ALL);
    app_command("moveToEndOfDocument:");
    app_insert_text("p");
    app_insert_text("r");
    int wk = 0;
    for (int i = 0; i < G.ncomp; i++) if (!strcmp(G.comp[i].insert, "print_total") || !strcmp(G.comp[i].insert, "printer_queue")) wk++;
    printf("[%s] word completion (no language server): “pr” → %d items incl. print_total / printer_queue\n", wk == 2 ? " ok " : "FAIL", G.ncomp);
    fails += wk != 2;
    app_command("cancelOperation:");
    snprintf(path, sizeof(path), "%s/broken.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "int main(void) {\n    int x = ;\n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    app_menu(M_RUN);
    wait_until(c_idle, 20000);
    {
        int got = 0;
        for (int i = 0; i < G.ncprob; i++) if (strstr(G.cprob[i].path, "broken.c") && G.cprob[i].line == 1) got = 1;
        printf("[%s] compiler problems from Run: %d (broken.c:2 %s)\n", got ? " ok " : "FAIL", G.ncprob, got ? "found" : "missing");
        fails += !got;
    }
    snprintf(path, sizeof(path), "%s/shapes.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n"
               "typedef struct { int w, h; } Rect;\n"
               "struct Node { int v; };\n"
               "static int area(Rect r) {\n"
               "    int a = r.w * r.h;\n"
               "    return a;\n"
               "}\n"
               "int main(void) {\n"
               "    Rect r = { 3, 4 };\n"
               "    printf(\"%%d\\n\", area(r));\n"
               "    return 0;\n"
               "}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        Sym *sy;
        int ns = struct_symbols(d, &sy);
        int has_area = 0, has_main = 0, has_node = 0;
        for (int i = 0; i < ns; i++) {
            if (!strcmp(sy[i].name, "area")) has_area = 1;
            if (!strcmp(sy[i].name, "main")) has_main = 1;
            if (!strcmp(sy[i].name, "Node")) has_node = 1;
        }
        printf("[%s] symbols: %d found (area, main, struct Node)\n", has_area && has_main && has_node ? " ok " : "FAIL", ns);
        fails += !(has_area && has_main && has_node);
        free(sy);
        app_menu(M_GOTO_LINE);
        type_overlay("4");
        app_menu(M_FOLD);
        int folded = d->nfold == 1 && d->fs[0] == 3 && d->fe[0] == 5;
        app_command("moveDown:");
        int skipped = doc_line_of(d, d->cur) == 6;
        printf("[%s] fold area(): body (lines 5–6) hidden, ↓ from the header lands on line %llu\n", folded && skipped ? " ok " : "FAIL",
               (unsigned long long)doc_line_of(d, d->cur) + 1);
        fails += !(folded && skipped);
        if (snap) {
            char sp[1024];
            snprintf(sp, sizeof(sp), "%.*s_fold.png", (int)(strlen(snap) - 4), snap);
            G.show_panel = 0;
            app_menu(M_GOTO_SYMBOL);
            snapshot_to(sp);
            app_command("cancelOperation:");
            G.show_panel = 1;
        }
        app_menu(M_UNFOLD_ALL);
        app_menu(M_GOTO_LINE);
        type_overlay("11:99");
        app_insert_text(" ");
        app_insert_text("f");
        app_insert_text("(");
        int paired = doc_byte(d, d->cur) == ')' && doc_byte(d, d->cur - 1) == '(';
        uint64_t ba, bb;
        int br = app_bracket_pair(d, &ba, &bb) && bb == ba + 1;
        app_insert_text(")");
        int stepped = doc_byte(d, d->cur - 1) == ')' && doc_byte(d, d->cur) != ')';
        printf("[%s] auto-pairs: “(” → “()”, bracket match, “)” steps over\n", paired && br && stepped ? " ok " : "FAIL");
        fails += !(paired && br && stepped);
        app_menu(M_UNDO);
        app_menu(M_UNDO);
    }
    app_open_path(dir);
    if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
    app_menu(M_FIND_IN_PROJECT);
    app_command("deleteToBeginningOfLine:");
    app_insert_text("square");
    app_command("insertNewline:");
    wait_until(c_search, 10000);
    {
        const SearchHit *h;
        int nh = search_results(&h), files;
        double ms;
        search_stats(&files, &ms);
        int in_lsp = 0;
        for (int i = 0; i < nh; i++) if (strstr(search_path(h[i].file), "lsp.c")) in_lsp++;
        draw_offscreen();
        app_command("insertNewline:");
        int opened = G.ov == OV_NONE && app_doc() && strstr(search_path(h[0].file), app_doc()->name);
        printf("[%s] find in project “square”: %d matches (%d in lsp.c) across %d files in %.1f ms, listed in the search window, Return opens the first (%s)\n",
               in_lsp >= 2 && opened ? " ok " : "FAIL", nh, in_lsp, files, ms, opened ? "✓" : "✗");
        fails += in_lsp < 2 || !opened;
    }
    snprintf(path, sizeof(path), "%s/shapes.c", dir);
    app_open_path(path);
    app_menu(M_SELECT_ALL);
    app_command("moveToBeginningOfDocument:");
    app_menu(M_FIND);
    app_command("deleteToBeginningOfLine:");
    app_insert_text("/ar[a-z]+\\(/");
    app_command("cancelOperation:");
    {
        Doc *d = app_doc();
        char *t = doc_text(d, PAP_MIN(d->cur, d->anchor), PAP_MAX(d->cur, d->anchor));
        int ok2 = !strcmp(t, "area(");
        printf("[%s] regex find /ar[a-z]+\\(/ → “%s”\n", ok2 ? " ok " : "FAIL", t);
        fails += !ok2;
        free(t);
    }
    snprintf(path, sizeof(path), "%s/multi.txt", dir);
    f = xfopen(path, "w");
    fprintf(f, "foo bar foo baz foo\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        app_command("moveToBeginningOfDocument:");
        app_menu(M_ADD_NEXT);
        app_menu(M_SELECT_ALL_OCC);
        int cursors = d->nx + 1;
        app_insert_text("X");
        char *t = doc_text(d, 0, d->len);
        int ok3 = cursors == 3 && !strcmp(t, "X bar X baz X\n");
        printf("[%s] multiple cursors: %d cursors, typing X → “%.*s”\n", ok3 ? " ok " : "FAIL", cursors, (int)strlen(t) - 1, t);
        fails += !ok3;
        free(t);
        app_menu(M_UNDO);
        t = doc_text(d, 0, d->len);
        int ok4 = !strcmp(t, "foo bar foo baz foo\n");
        printf("[%s] one undo restores all three\n", ok4 ? " ok " : "FAIL");
        fails += !ok4;
        free(t);
        G.find[0] = 0;
        snprintf(G.find, sizeof(G.find), "foo");
        app_menu(M_REPLACE_ALL);
        app_insert_text("qux");
        app_command("insertNewline:");
        t = doc_text(d, 0, d->len);
        int ok5 = !strcmp(t, "qux bar qux baz qux\n");
        printf("[%s] replace all foo → qux: “%.*s”\n", ok5 ? " ok " : "FAIL", (int)strlen(t) - 1, t);
        fails += !ok5;
        free(t);
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/greek.txt", dir);
    f = xfopen(path, "wb");
    const unsigned char cp1253[] = { 0xCA, 0xE1, 0xEB, 0xE7, 0xEC, 0xDD, 0xF1, 0xE1, ' ', 0xEA, 0xFC, 0xF3, 0xEC, 0xE5, '\n' };
    fwrite(cp1253, 1, sizeof(cp1253), f);
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        char *t = doc_text(d, 0, d->len);
        int ok6 = !strcmp(t, "Καλημέρα κόσμε\n") && d->enc;
        printf("[%s] Windows-1253 file opened as “%.*s” (%s)\n", ok6 ? " ok " : "FAIL", (int)strlen(t) - 1, t, doc_encoding_name(d));
        fails += !ok6;
        free(t);
        app_command("moveToEndOfDocument:");
        app_insert_text("!");
        app_menu(M_SAVE);
        f = xfopen(path, "rb");
        unsigned char back[64];
        size_t bn = fread(back, 1, sizeof(back), f);
        fclose(f);
        int ok7 = bn == sizeof(cp1253) + 1 && back[0] == 0xCA && back[bn - 1] == '!';
        printf("[%s] saved back as Windows-1253: %zu bytes, first byte 0x%02X\n", ok7 ? " ok " : "FAIL", bn, back[0]);
        fails += !ok7;
    }
    snprintf(path, sizeof(path), "%s/wrap.md", dir);
    f = xfopen(path, "w");
    fprintf(f, "# Notes\n");
    for (int i = 0; i < 40; i++) fprintf(f, "word%d ", i);
    fprintf(f, "\n- item ");
    for (int i = 0; i < 25; i++) fprintf(f, "alpha%d ", i);
    fprintf(f, "\nend\n");
    fclose(f);
    app_open_path(path);
    {
        app_resize(900, 700);
        app_layout();
        Doc *d = app_doc();
        int W = d->wrap_cols;
        int64_t rows = app_visual_lines(d), lines = (int64_t)doc_line_count(d);
        int ok1 = d->wrap && W > 20 && d->nw == 2 && rows > lines;
        printf("[%s] soft wrap (markdown, on by default): %lld lines → %lld rows at %d columns\n", ok1 ? " ok " : "FAIL",
               (long long)lines, (long long)rows, W);
        fails += !ok1;
        uint64_t l1 = doc_line_start(d, 1), l1e = doc_line_end(d, 1);
        d->cur = d->anchor = l1;
        app_command("moveDown:");
        int stay = doc_line_of(d, d->cur) == 1 && d->cur > l1;
        app_command("moveToEndOfLine:");
        int eor = doc_line_of(d, d->cur) == 1 && d->cur < l1e;
        double cx, cy, ch;
        app_caret_rect(&cx, &cy, &ch);
        int inside = cx < G.r_text.x + G.r_text.w;
        d->cur = d->anchor = l1;
        for (int k = 0; k < 1 + wrap_extra(d, 1); k++) app_command("moveDown:");
        int item = doc_line_of(d, d->cur) == 2;
        printf("[%s] wrapped cursor: ↓ stays on the line (%s), End stops at the row (%s, caret inside the window %s), ↓ reaches the next line (%s)\n",
               stay && eor && inside && item ? " ok " : "FAIL", stay ? "✓" : "✗", eor ? "✓" : "✗", inside ? "✓" : "✗", item ? "✓" : "✗");
        fails += !(stay && eor && inside && item);
        double x2, y2;
        uint64_t target = l1 + (l1e - l1) * 3 / 4;
        draw_offscreen();
        app_off_xy(d, target, &x2, &y2);
        app_mouse(0, x2 + 1, y2 + G.lh / 2, 1, 0);
        app_mouse(2, x2 + 1, y2 + G.lh / 2, 1, 0);
        int64_t dist = (int64_t)d->cur - (int64_t)target;
        int click = doc_line_of(d, d->cur) == 1 && dist >= -1 && dist <= 1 && y2 > G.r_text.y + G.lh * 1.5;
        printf("[%s] click on a wrapped row → offset %lld (wanted %llu)\n", click ? " ok " : "FAIL", (long long)d->cur, (unsigned long long)target);
        fails += !click;
        srand(7);
        static const char *ins[] = { "x", "longer words here ", "a\n", "b\n- ", "and a much longer piece of text that will wrap by itself for sure ", "\t",
                                     "ελληνικά ", "c\n\n", "one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen\n" };
        int mism = 0, maxw = 0;
        for (int k = 0; k < 400; k++) {
            uint64_t off = d->len ? (uint64_t)rand() % (d->len + 1) : 0;
            while (off > 0 && off < d->len && (doc_byte(d, off) & 0xC0) == 0x80) off--;
            d->cur = d->anchor = off;
            d->nx = 0;
            if (rand() % 4) app_insert_text(ins[rand() % (int)PAP_COUNTOF(ins)]);
            else {
                d->anchor = off > 12 ? off - (uint64_t)(rand() % 12) : 0;
                while (d->anchor > 0 && (doc_byte(d, d->anchor) & 0xC0) == 0x80) d->anchor--;
                app_command("deleteBackward:");
            }
            G.comp_open = 0;
            if (k % 50 == 49) {
                int n1 = d->nw;
                int64_t *l1c = xmalloc(sizeof(int64_t) * (size_t)(n1 + 1));
                int32_t *x1c = xmalloc(sizeof(int32_t) * (size_t)(n1 + 1));
                memcpy(l1c, d->wl, sizeof(int64_t) * (size_t)n1);
                memcpy(x1c, d->wx, sizeof(int32_t) * (size_t)n1);
                wrap_build(d, W);
                if (n1 != d->nw || memcmp(l1c, d->wl, sizeof(int64_t) * (size_t)n1) || memcmp(x1c, d->wx, sizeof(int32_t) * (size_t)n1)) mism++;
                if (n1 > maxw) maxw = n1;
                free(l1c);
                free(x1c);
            }
        }
        printf("[%s] 400 random edits: patched wrap index = full rebuild at 8 checkpoints (up to %d wrapped lines, %llu lines)\n",
               !mism ? " ok " : "FAIL", maxw, (unsigned long long)doc_line_count(d));
        fails += mism != 0;
        int64_t total = app_visual_lines(d), bad = 0, prev = -1;
        for (int64_t r = 0; r < total; r++) {
            int sg = 0;
            int64_t L = app_row_to_lineseg(d, r, &sg);
            if (app_line_to_row(d, L) + sg != r || sg > wrap_extra(d, L) || L < prev) bad++;
            prev = L;
        }
        printf("[%s] row ↔ line mapping consistent over %lld rows\n", !bad ? " ok " : "FAIL", (long long)total);
        fails += bad != 0;
        if (d->lf > 12) {
            d->capfold = 4;
            d->fs = xrealloc(d->fs, 4 * sizeof(int64_t));
            d->fe = xrealloc(d->fe, 4 * sizeof(int64_t));
            d->fs[0] = 3; d->fe[0] = 9; d->nfold = 1;
            int64_t hidden = 6 + wrap_before(d, 10) - wrap_before(d, 4);
            int64_t t2 = app_visual_lines(d), bad2 = 0;
            for (int64_t r = 0; r < t2; r++) {
                int sg = 0;
                int64_t L = app_row_to_lineseg(d, r, &sg);
                if ((L > 3 && L <= 9) || app_line_to_row(d, L) + sg != r || sg > wrap_extra(d, L)) bad2++;
            }
            int fok = !bad2 && t2 == total - hidden && app_row_to_line(d, app_line_to_row(d, 3) + 1 + wrap_extra(d, 3)) == 10;
            printf("[%s] fold over wrapped lines: %lld rows hidden, mapping consistent\n", fok ? " ok " : "FAIL", (long long)hidden);
            fails += !fok;
            d->nfold = 0;
        }
        app_menu(M_SOFT_WRAP);
        int off_ok = !d->wrap && app_visual_lines(d) == (int64_t)doc_line_count(d);
        app_menu(M_SOFT_WRAP);
        int on_ok = d->wrap && app_visual_lines(d) == total;
        printf("[%s] Soft Wrap toggle (⌥⌘W): off → one row per line, on → %lld rows again\n", off_ok && on_ok ? " ok " : "FAIL", (long long)total);
        fails += !(off_ok && on_ok);
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/snip.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "void f(void) {\n    \n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        d->cur = d->anchor = doc_line_end(d, 1);
        G.comp_open = 0;
        app_insert_text("for");
        G.comp_open = 0;
        app_command("insertTab:");
        char *t = doc_text(d, 0, d->len);
        int ex = strstr(t, "    for (int i = 0; i < n; i++)\n    {\n        \n    }") != NULL;
        int mirrors = d->nx == 2 && d->cur - d->anchor == 1;
        free(t);
        app_insert_text("k");
        app_command("insertTab:");
        app_insert_text("len");
        app_command("insertBacktab:");
        int back = d->nx == 2 && d->cur - d->anchor == 1;
        app_command("insertTab:");
        app_command("insertTab:");
        t = doc_text(d, 0, d->len);
        int filled = strstr(t, "for (int k = 0; k < len; k++)\n    {") != NULL;
        uint64_t L = doc_line_of(d, d->cur);
        int at0 = L == 3 && d->cur - doc_line_start(d, L) == 8 && !d->nx;
        printf("[%s] snippet “for” + Tab: expanded with indentation (%s), mirrored field (%s), ⇧Tab back (%s), filled “%s” (%s), ends in the body (%s)\n",
               ex && mirrors && back && filled && at0 ? " ok " : "FAIL", ex ? "✓" : "✗", mirrors ? "✓" : "✗", back ? "✓" : "✗",
               "k, len", filled ? "✓" : "✗", at0 ? "✓" : "✗");
        fails += !(ex && mirrors && back && filled && at0);
        free(t);
        uint64_t before = d->len;
        app_command("insertTab:");
        int plain = d->len == before + 4;
        app_command("deleteBackward:");
        d->cur = d->anchor = d->len;
        app_command("insertNewline:");
        app_insert_text("m");
        app_insert_text("a");
        app_insert_text("i");
        int listed = 0;
        for (int i = 0; i < G.ncomp; i++) if (G.comp[i].kind == CK_SNIPPET && !strcmp(G.comp[i].label, "main")) { listed = 1; G.comp_sel = i; }
        if (listed) app_command("insertTab:");
        t = doc_text(d, 0, d->len);
        int mainx = strstr(t, "int main(void)\n{\n    \n    return 0;\n}") != NULL;
        free(t);
        app_command("cancelOperation:");
        d->cur = d->anchor = d->len;
        app_command("insertNewline:");
        app_insert_text("w");
        app_insert_text("h");
        app_insert_text("i");
        app_insert_text("l");
        app_insert_text("e");
        int popup = G.comp_open;
        app_command("insertNewline:");
        t = doc_text(d, 0, d->len);
        int wexp = strstr(t, "while (cond)\n{\n    \n}") != NULL;
        free(t);
        app_command("cancelOperation:");
        d->cur = d->anchor = d->len;
        app_command("insertNewline:");
        type_chars("struct");
        app_command("insertNewline:");
        char sn[16] = "";
        uint64_t sa0 = PAP_MIN(d->cur, d->anchor), sb0 = PAP_MAX(d->cur, d->anchor);
        if (sb0 - sa0 < sizeof(sn)) { doc_read(d, sa0, sb0 - sa0, sn); sn[sb0 - sa0] = 0; }
        t = doc_text(d, 0, d->len);
        int sexp = strstr(t, "struct Name\n{\n    \n};") != NULL && !strcmp(sn, "Name");
        free(t);
        app_command("cancelOperation:");
        d->cur = d->anchor = d->len;
        app_command("insertNewline:");
        type_chars("guard");
        uint64_t n0 = d->len;
        app_command("insertNewline:");
        t = doc_text(d, 0, d->len);
        int nl = d->len <= n0 + 8 && !strstr(t, "#ifndef");
        free(t);
        int okSn = listed && mainx && plain && nl && wexp && sexp;
        printf("[%s] snippet from completion: “mai” lists main (%s), Tab expands it (%s); Enter after “while” (popup %s) writes the loop (%s), after “struct” the whole struct with Name selected (%s), after “guard” is a new line (%s); Tab indents after a snippet (%s)\n",
               okSn ? " ok " : "FAIL", listed ? "✓" : "✗", mainx ? "✓" : "✗", popup ? "open" : "closed", wexp ? "✓" : "✗", sexp ? "✓" : "✗", nl ? "✓" : "✗", plain ? "✓" : "✗");
        fails += !okSn;
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/split.md", dir);
    f = xfopen(path, "w");
    for (int i = 0; i < 30; i++) {
        fprintf(f, "Line %d:", i);
        for (int k = 0; k < (i % 3) * 12; k++) fprintf(f, " word%d", k);
        fprintf(f, "\n");
    }
    fclose(f);
    app_open_path(path);
    {
        app_resize(1280, 800);
        app_layout();
        Doc *d = app_doc();
        d->cur = d->anchor = doc_line_start(d, 5);
        app_menu(M_SPLIT);
        draw_offscreen();
        int two = G.npane == 2 && G.fpane == 1 && G.pane[0].doc == d && G.pane[1].doc == d;
        app_command("moveToEndOfDocument:");
        int indep = G.pane[0].vdoc == d && G.pane[0].v.cur == doc_line_start(d, 5) && d->cur == d->len;
        app_command("moveToBeginningOfDocument:");
        app_command("insertNewline:");
        app_command("insertNewline:");
        int follow = G.pane[0].v.cur == doc_line_start(d, 7);
        G.split_frac = 0.3;
        app_layout();
        draw_offscreen();
        int w1 = d->wrap_cols, w0 = G.pane[0].v.wrap_cols;
        for (int k = 0; k < 20; k++) { d->cur = d->anchor = doc_line_end(d, (uint64_t)(3 + k)); app_insert_text(" more words to wrap"); }
        app_command("insertNewline:");
        int n0 = G.pane[0].v.nw;
        int64_t *l0 = xmalloc(sizeof(int64_t) * (size_t)(n0 + 1));
        memcpy(l0, G.pane[0].v.wl, sizeof(int64_t) * (size_t)n0);
        app_pane_begin(0);
        wrap_build(app_doc(), app_doc()->wrap_cols);
        int same0 = app_doc()->nw == n0 && !memcmp(l0, app_doc()->wl, sizeof(int64_t) * (size_t)n0);
        app_pane_end();
        free(l0);
        int widths = w0 > 0 && w1 > 0 && w0 < w1 && same0;
        uint64_t right_cur = d->cur;
        app_menu(M_FOCUS_OTHER);
        int foc = G.fpane == 0 && d->cur == doc_line_start(d, 7) && G.pane[1].v.cur == right_cur;
        printf("[%s] split editor: same file twice (%s), independent cursors (%s), the other view follows edits (%s), wrap %d vs %d columns kept exact (%s), ⌃⌘O swaps cursors (%s)\n",
               two && indep && follow && widths && foc ? " ok " : "FAIL", two ? "✓" : "✗", indep ? "✓" : "✗", follow ? "✓" : "✗", w0, w1,
               same0 ? "✓" : "✗", foc ? "✓" : "✗");
        fails += !(two && indep && follow && widths && foc);
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef b = CGBitmapContextCreate(NULL, 1280 * 2, 800 * 2, 8, 0, cs, kCGImageAlphaPremultipliedLast);
        CGContextRef cf = CGBitmapContextCreate(NULL, 1280 * 2, 800 * 2, 8, 0, cs, kCGImageAlphaPremultipliedLast);
        CGContextTranslateCTM(b, 0, 800 * 2); CGContextScaleCTM(b, 2, -2);
        CGContextTranslateCTM(cf, 0, 800 * 2); CGContextScaleCTM(cf, 2, -2);
        app_draw(b);
        app_insert_text("z");
        PRect E = G.r_edit, O = G.pane[1].r, S = G.r_status;
        app_dirty_add(E.x, E.y, E.w, E.h);
        app_dirty_add(O.x, O.y, O.w, O.h);
        app_dirty_add(0, S.y, G.w, S.h);
        app_draw(b);
        app_draw(cf);
        const unsigned char *pb = CGBitmapContextGetData(b), *pf = CGBitmapContextGetData(cf);
        size_t bytes = CGBitmapContextGetBytesPerRow(b) * CGBitmapContextGetHeight(b), diff = 0;
        for (size_t i = 0; i < bytes; i++) diff += pb[i] != pf[i];
        printf("[%s] split partial redraw: %zu differing bytes\n", diff == 0 ? " ok " : "FAIL", diff);
        fails += diff != 0;
        CGContextRelease(b);
        CGContextRelease(cf);
        CGColorSpaceRelease(cs);
        app_menu(M_SAVE);
        snprintf(path, sizeof(path), "%s/shapes.c", dir);
        app_open_path(path);
        int other = G.pane[0].doc == app_doc() && G.pane[1].doc == d && G.pane[0].doc != d;
        int di = -1;
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == d) di = i;
        app_menu(M_FOCUS_OTHER);
        app_menu(M_FOCUS_OTHER);
        hot_close_tab_for_test(di);
        draw_offscreen();
        int moved = G.npane == 2 && G.pane[1].doc != NULL && G.pane[1].doc != d && G.pane[0].doc == app_doc();
        app_menu(M_SPLIT);
        draw_offscreen();
        int one = G.npane == 1 && G.pane[0].doc == app_doc();
        printf("[%s] split: another file on the left (%s), closing the right one's file keeps two panes (%s), unsplit keeps the focused side (%s)\n",
               other && moved && one ? " ok " : "FAIL", other ? "✓" : "✗", moved ? "✓" : "✗", one ? "✓" : "✗");
        fails += !(other && moved && one);
    }
    snprintf(path, sizeof(path), "%s/ren.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "static int total_count(int x) { return x * 2; }\nint main(void) {\n    int a = total_count(3);\n    return total_count(a) - a;\n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        int ready = wait_until(c_can_rename, 20000);
        char *t = doc_text(d, 0, d->len);
        const char *hit = strstr(t, "total_count(3)");
        d->cur = d->anchor = hit ? (uint64_t)(hit - t) + 3 : 0;
        free(t);
        app_menu(M_RENAME);
        int pre = G.ov == OV_RENAME && !strcmp(G.ov_text, "total_count");
        app_command("deleteWordBackward:");
        app_insert_text("sum_twice");
        app_command("insertNewline:");
        int done = wait_until(c_rename_done, 10000);
        t = doc_text(d, 0, d->len);
        int cnt = 0;
        for (const char *q = t; (q = strstr(q, "sum_twice")); q++) cnt++;
        int old_gone = !strstr(t, "total_count");
        free(t);
        uint64_t L = doc_line_of(d, d->cur);
        int on_name = L == 2;
        app_menu(M_UNDO);
        t = doc_text(d, 0, d->len);
        int undone = !strstr(t, "sum_twice") && strstr(t, "total_count(a)") != NULL;
        free(t);
        int rok = ready && pre && done && cnt == 3 && old_gone && on_name && undone;
        printf("[%s] rename with clangd: overlay shows the old name (%s), %d references renamed (%s), cursor stays (%s), one undo restores (%s)\n",
               rok ? " ok " : "FAIL", pre ? "✓" : "✗", cnt, old_gone ? "✓" : "✗", on_name ? "✓" : "✗", undone ? "✓" : "✗");
        if (!ready) printf("       (clangd never offered rename for ren.c)\n");
        fails += !rok;
        app_menu(M_SAVE);
    }
    {
        char p1[PATH_MAX], p2[PATH_MAX];
        snprintf(p1, sizeof(p1), "%s/ren_a.txt", dir);
        snprintf(p2, sizeof(p2), "%s/ren_b.txt", dir);
        for (int k = 0; k < 2; k++) { f = xfopen(k ? p2 : p1, "w"); fprintf(f, "alpha beta alpha\n"); fclose(f); }
        app_open_path(p1);
        char r1[PATH_MAX], r2[PATH_MAX];
        realpath(p1, r1);
        realpath(p2, r2);
        char om[] = "omega";
        LspEdit e[4] = {
            { r1, 0, 0, 0, 5, om }, { r1, 0, 11, 0, 16, om }, { r2, 0, 11, 0, 16, om }, { r2, 0, 0, 0, 5, om },
        };
        int before = G.ndocs;
        app_apply_edits_for_test(e, 4);
        int opened = G.ndocs == before + 1;
        app_menu(M_SAVE_ALL);
        int okf = 1;
        for (int k = 0; k < 2; k++) {
            char buf[64] = "";
            f = xfopen(k ? p2 : p1, "r");
            size_t got = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            buf[got] = 0;
            if (strcmp(buf, "omega beta omega\n")) okf = 0;
        }
        printf("[%s] rename across files: the closed file opened in a tab (%s), Save All wrote both (%s)\n", opened && okf ? " ok " : "FAIL",
               opened ? "✓" : "✗", okf ? "✓" : "✗");
        fails += !(opened && okf);
    }
    snprintf(path, sizeof(path), "%s/ren.adb", dir);
    f = xfopen(path, "w");
    fprintf(f, "for count := 0;\ncount := count + 1;\nfor counter := count; -- count\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        d->cur = d->anchor = 2;
        app_menu(M_RENAME);
        int kw = G.ov != OV_RENAME;
        G.ov = OV_NONE;
        d->cur = d->anchor = 6;
        int nolsp = !lsp_can_rename(d);
        app_menu(M_RENAME);
        app_command("deleteWordBackward:");
        app_insert_text("total");
        app_command("insertNewline:");
        char *t = doc_text(d, 0, d->len);
        int lok = !strcmp(t, "for total := 0;\ntotal := total + 1;\nfor counter := total; -- total\n");
        printf("[%s] rename without a language server%s: count → total, whole words only (“counter” kept), keyword “for” refused (%s)\n",
               lok && kw ? " ok " : "FAIL", nolsp ? "" : " (Ada server present, fallback not exercised)", kw ? "✓" : "✗");
        fails += !(lok && kw);
        free(t);
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/partial.c", dir);
    f = xfopen(path, "w");
    for (int i = 0; i < 60; i++) fprintf(f, "int value_%d = %d * 2; /* line %d */\n", i, i, i);
    fclose(f);
    app_open_path(path);
    {
        app_resize(1280, 820);
        app_layout();
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef b = CGBitmapContextCreate(NULL, 1280 * 2, 820 * 2, 8, 0, cs, kCGImageAlphaPremultipliedLast);
        CGContextRef cfull = CGBitmapContextCreate(NULL, 1280 * 2, 820 * 2, 8, 0, cs, kCGImageAlphaPremultipliedLast);
        CGContextTranslateCTM(b, 0, 820 * 2); CGContextScaleCTM(b, 2, -2);
        CGContextTranslateCTM(cfull, 0, 820 * 2); CGContextScaleCTM(cfull, 2, -2);
        app_draw(b);
        app_command("moveToEndOfLine:");
        app_insert_text("x");
        app_draw(b);
        int hots_full = G.nhot;
        app_command("moveLeft:");
        app_insert_text("y");
        PRect E = G.r_edit, S = G.r_status;
        app_dirty_add(E.x, E.y, E.w, E.h);
        app_dirty_add(0, S.y, G.w, S.h);
        double t0 = now_ms();
        app_draw(b);
        double tp = now_ms() - t0;
        int hots_part = G.nhot;
        t0 = now_ms();
        app_draw(cfull);
        double tf = now_ms() - t0;
        const unsigned char *pb = CGBitmapContextGetData(b), *pf = CGBitmapContextGetData(cfull);
        size_t bytes = CGBitmapContextGetBytesPerRow(b) * CGBitmapContextGetHeight(b);
        size_t diff = 0;
        for (size_t i = 0; i < bytes; i++) diff += pb[i] != pf[i];
        int okp = diff == 0 && hots_part == G.nhot && hots_part == hots_full;
        printf("[%s] partial redraw after typing: %zu differing bytes, %d click zones, %.2f ms vs full %.2f ms\n",
               okp ? " ok " : "FAIL", diff, hots_part, tp, tf);
        fails += !okp;
        CGContextRelease(b);
        CGContextRelease(cfull);
        CGColorSpaceRelease(cs);
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/asan.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdlib.h>\nint main(void) {\n    int *a = malloc(4 * sizeof(int));\n    a[4] = 1;\n    free(a);\n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    app_menu(M_SAN_ASAN);
    app_menu(M_RUN);
    wait_until(c_idle, 30000);
    {
        int got = 0;
        for (int i = 0; i < G.ncprob; i++)
            if (strstr(G.cprob[i].path, "asan.c") && G.cprob[i].line == 3 && strstr(G.cprob[i].msg, "heap-buffer-overflow")) got = 1;
        int flag = strstr(G.run_cmd, "-fsanitize=address") != NULL;
        printf("[%s] AddressSanitizer: built with -fsanitize, heap overflow → problem at asan.c:4 (%s)\n",
               got && flag ? " ok " : "FAIL", got ? "found" : G.ncprob ? G.cprob[0].msg : "no problems parsed");
        fails += !(got && flag);
    }
    app_menu(M_SAN_NONE);
    {
        char pj[PATH_MAX];
        snprintf(pj, sizeof(pj), "%s/go.mod", dir);
        f = xfopen(pj, "w");
        fprintf(f, "module demo\n\ngo 1.22\n");
        fclose(f);
        snprintf(path, sizeof(path), "%s/main.go", dir);
        f = xfopen(path, "w");
        fprintf(f, "package main\n\nfunc main() { println(\"hi\") }\n");
        fclose(f);
        app_open_path(path);
        app_menu(M_RUN);
        wait_until(c_idle, 20000);
        int okn = !strcmp(G.run_cmd, "go run .");
        printf("[%s] project build system: go.mod → Run uses “%s”\n", okn ? " ok " : "FAIL", G.run_cmd);
        fails += !okn;
        unlink(pj);
    }
    {
        char repo[PATH_MAX], cmd[PATH_MAX * 3];
        snprintf(repo, sizeof(repo), "%s/gitrepo", dir);
        snprintf(cmd, sizeof(cmd),
                 "rm -rf '%s' && mkdir -p '%s' && cd '%s' && git init -q . && printf 'one\\ntwo\\nthree\\nfour\\nfive\\nsix\\n' > g.txt && "
                 "git add g.txt && git -c user.name=rosetta -c user.email=selftest@localhost commit -qm init && "
                 "printf 'one\\nTWO\\nthree\\nfour\\nnew\\nfive\\n' > g.txt", repo, repo, repo);
        int gok = system(cmd) == 0;
        if (gok) {
            snprintf(path, sizeof(path), "%s/g.txt", repo);
            app_open_path(path);
            const GitMark *gm = NULL;
            int ng = 0;
            for (double t0 = now_ms(); now_ms() - t0 < 5000 && !(ng = git_marks(path, &gm));) wait_until(c_idle, 5);
            int m1 = 0, a4 = 0, d5 = 0;
            for (int i = 0; i < ng; i++) {
                if (gm[i].line == 1 && gm[i].kind == 'm') m1 = 1;
                if (gm[i].line == 4 && gm[i].kind == 'a') a4 = 1;
                if (gm[i].line == 5 && gm[i].kind == 'd') d5 = 1;
            }
            gok = m1 && a4 && d5;
            printf("[%s] git gutter: %d marks (line 2 modified %s, line 5 added %s, deletion after line 6 %s)\n", gok ? " ok " : "FAIL", ng,
                   m1 ? "✓" : "✗", a4 ? "✓" : "✗", d5 ? "✓" : "✗");
        } else {
            printf("[FAIL] git gutter: could not create a test repository\n");
        }
        fails += !gok;
    }
    snprintf(path, sizeof(path), "%s/loop.sh", dir);
    f = xfopen(path, "w");
    fprintf(f, "n=0\nwhile :; do\n    n=$((n + 1))\n    echo tick $n\n    sleep 0.05\ndone\n");
    fclose(f);
    app_open_path(path);
    app_menu(M_RUN);
    wait_until(c_running, 5000);
    usleep(500000);
    app_menu(M_PAUSE);
    int paused = run_state() == RS_PAUSED;
    usleep(150000);
    app_on_wakeup();
    uint64_t e1 = con_end();
    usleep(400000);
    app_on_wakeup();
    uint64_t e2 = con_end();
    app_menu(M_PAUSE);
    usleep(400000);
    app_on_wakeup();
    uint64_t e3 = con_end();
    printf("[%s] pause: output frozen while paused (%llu → %llu bytes), resumes after (%llu)\n",
           paused && e2 == e1 && e3 > e2 ? " ok " : "FAIL", (unsigned long long)e1, (unsigned long long)e2, (unsigned long long)e3);
    fails += !(paused && e2 == e1 && e3 > e2);
    app_menu(M_STOP);
    ok = wait_until(c_idle, 5000);
    printf("[%s] stop: process terminated\n", ok ? " ok " : "FAIL");
    fails += !ok;
    G.no_lsp = 1;
    snprintf(path, sizeof(path), "%s/api.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <string.h>\n#include <time.h>\nint main(void) {\n    struct tm *t = 0;\n    char d[8], s[8] = \"x\";\n    \n    \n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        d->cur = d->anchor = doc_line_end(d, 5);
        G.sig_open = 0;
        type_chars("memc");
        int k = comp_has("memcpy");
        int doc = k && G.comp[k - 1].doc && strstr(G.comp[k - 1].doc, "copy memory area");
        if (k) { G.comp_sel = k - 1; app_command("insertTab:"); }
        char *t = doc_text(d, doc_line_start(d, 5), doc_line_end(d, 5));
        int ins = strstr(t, "memcpy(dst, src, n)") != NULL && d->anchor != d->cur;
        int sig = G.sig_open && G.sig_b - G.sig_a == 9 && !strncmp(G.sig_label + G.sig_a, "void *dst", 9);
        free(t);
        app_command("cancelOperation:");
        d->cur = d->anchor = doc_line_end(d, 6);
        type_chars("t->tm_y");
        int mem = comp_has("tm_year") && !comp_has("memcpy");
        app_command("cancelOperation:");
        printf("[%s] C without clangd: “memc” → memcpy with its man summary (%s), Tab → memcpy(dst, src, n) (%s), signature on dst (%s), “t->” → struct tm fields (%s)\n",
               k && doc && ins && sig && mem ? " ok " : "FAIL", doc ? "✓" : "✗", ins ? "✓" : "✗", sig ? "✓" : "✗", mem ? "✓" : "✗");
        fails += !(k && doc && ins && sig && mem);
        double x, y;
        t = doc_text(d, 0, d->len);
        uint64_t at = (uint64_t)(strstr(t, "memcpy") - t) + 2;
        free(t);
        draw_offscreen();
        app_off_xy(d, at, &x, &y);
        G.hover_visible = 0;
        app_mouse_moved(x + 1, y + G.lh / 2);
        int hov = wait_until(c_hover, 3000) && strstr(G.hover_text, "void *memcpy(void *dst") && strstr(G.hover_text, "\ncopy memory area");
        d->cur = d->anchor = at;
        app_menu(M_DOCS);
        Doc *m = app_doc();
        char mp[1024];
        int have = api_man("memcpy", NULL, mp, sizeof(mp));
        t = m != d ? doc_text(m, 0, PAP_MIN(m->len, 4000)) : NULL;
        int man = !have || (m != d && m->ro && !strcmp(m->name, "memcpy(3)") && t && strstr(t, "SYNOPSIS") && strstr(t, "memcpy"));
        free(t);
        uint64_t len0 = m->len;
        app_insert_text("x");
        app_command("deleteBackward:");
        int ro = m == d || m->len == len0;
        printf("[%s] hover shows prototype + summary (%s); Documentation opens %s (%s); the man page is read-only (%s)\n",
               hov && man && ro ? " ok " : "FAIL", hov ? "✓" : "✗", have ? "memcpy(3)" : "the summary (no SDK man pages)", man ? "✓" : "✗", ro ? "✓" : "✗");
        if (!hov) printf("       hover “%s”\n", G.hover_text);
        fails += !(hov && man && ro);
        if (m != d) app_menu(M_CLOSE_TAB);
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/api.go", dir);
    f = xfopen(path, "w");
    fprintf(f, "package main\n\nimport (\n\t\"bufio\"\n\t\"fmt\"\n\t\"os\"\n\t\"strings\"\n)\n\nfunc main() {\n\tvar b strings.Builder\n\tsc := bufio.NewScanner(os.Stdin)\n\t\n\t\n\t\n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        d->cur = d->anchor = doc_line_end(d, 12);
        type_chars("b.WriteS");
        int b1 = G.ncomp == 1 && comp_has("WriteString");
        app_command("cancelOperation:");
        d->cur = d->anchor = doc_line_end(d, 13);
        type_chars("sc.Sc");
        int b2 = comp_has("Scan") && !comp_has("WriteString");
        app_command("cancelOperation:");
        d->cur = d->anchor = doc_line_end(d, 14);
        G.sig_open = 0;
        type_chars("fmt.Printf(\"%%d\", ");
        int sig = G.sig_open && strstr(G.sig_label, "Printf(string, ...any)") && !strncmp(G.sig_label + G.sig_a, "...any", 6);
        printf("[%s] Go without gopls: “b.” → strings.Builder methods (%s), “sc.” → bufio.Scanner from NewScanner's result (%s), Printf signature on ...any (%s)\n",
               b1 && b2 && sig ? " ok " : "FAIL", b1 ? "✓" : "✗", b2 ? "✓" : "✗", sig ? "✓" : "✗");
        if (!sig) printf("       signature “%s” [%d,%d)\n", G.sig_open ? G.sig_label : "-", G.sig_a, G.sig_b);
        fails += !(b1 && b2 && sig);
        app_command("cancelOperation:");
        app_menu(M_SAVE);
    }
    snprintf(path, sizeof(path), "%s/api.cpp", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <map>\n#include <string>\nint main() {\n    std::map<std::string, int> m;\n    \n}\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        d->cur = d->anchor = doc_line_end(d, 4);
        type_chars("m.ins");
        int a = comp_has("insert") && comp_has("insert_or_assign") && !comp_has("push_back");
        app_command("cancelOperation:");
        type_chars("\n    std::uniq");
        int b = comp_has("unique") && comp_has("unique_ptr");
        app_command("cancelOperation:");
        printf("[%s] C++ without clangd: “m.” on std::map → insert, insert_or_assign (%s); “std::uniq” → unique, unique_ptr (%s)\n", a && b ? " ok " : "FAIL",
               a ? "✓" : "✗", b ? "✓" : "✗");
        fails += !(a && b);
        app_menu(M_SAVE);
    }
    {
        app_menu(M_NEW);
        Doc *d = app_doc();
        int plain = d->lang == LANG_NONE;
        app_menu(M_LANG);
        int open = G.ov == OV_LANG;
        app_insert_text("go");
        app_command("insertNewline:");
        int go = !strcmp(lang_get(d->lang)->id, "go") && G.ov == OV_NONE;
        type_chars("fmt.Spri");
        int comp = comp_has("Sprintf") != 0;
        app_command("cancelOperation:");
        printf("[%s] language picker: new file is Plain Text (%s), ⌃⌘L opens the list (%s), “go” + Enter → Go (%s), Go completion follows (%s)\n",
               plain && open && go && comp ? " ok " : "FAIL", plain ? "✓" : "✗", open ? "✓" : "✗", go ? "✓" : "✗", comp ? "✓" : "✗");
        fails += !(plain && open && go && comp);
        d->saved_gen = d->gen;
        app_menu(M_CLOSE_TAB);
    }
    G.no_lsp = 0;
    snprintf(path, sizeof(path), "%s/ask.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n#include <unistd.h>\nint main(void) {\n    char name[64];\n    printf(\"\\x1b[32mname?\\x1b[0m %%s \", isatty(1) ? \"tty\" : \"pipe\");\n    fflush(stdout);\n"
               "    if (scanf(\"%%63s\", name) == 1) printf(\"hello %%s\\n\", name);\n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    {
        app_menu(M_RUN);
        int asked = wait_term(run_term(), "name? tty", 30000);
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        G.focus = FOCUS_CONSOLE;
        app_insert_text("Ada");
        app_command("insertNewline:");
        int done = wait_until(c_idle, 10000) && wait_term(run_term(), "hello Ada", 3000);
        Term *t = run_term();
        int green = 0;
        term_lock(t);
        for (int64_t i = 0; i < term_lines(t) && !green; i++) {
            int cnt;
            const TCell *c = term_line(t, i, &cnt, NULL);
            for (int k = 0; c && k + 4 < cnt; k++)
                if (TC_CP(c[k].ch) == 'n' && TC_CP(c[k + 1].ch) == 'a' && TC_CP(c[k + 4].ch) == '?') { green = c[k].fg == TCOL_IDX(2); break; }
        }
        term_unlock(t);
        printf("[%s] Run tab is a terminal: program sees a tty (%s), green prompt drawn green (%s), typed “Ada⏎” reaches scanf (%s)\n",
               asked && green && done ? " ok " : "FAIL", asked ? "✓" : "✗", green ? "✓" : "✗", done ? "✓" : "✗");
        fails += !(asked && green && done);
        draw_offscreen();
        double cx = G.r_con.x + 8 + 2.5 * G.cw, cy;
        term_lock(t);
        int rows;
        int64_t first = app_term_first(t, PT_CONSOLE, &rows), hit = -1;
        for (int64_t i = first; i < first + rows && hit < 0; i++) {
            char *l = term_text(t, term_dropped(t) + i, 0, term_dropped(t) + i, term_cols(t));
            if (!strncmp(l, "hello Ada", 9)) hit = i - first;
            free(l);
        }
        term_unlock(t);
        cy = G.r_con.y + 6 + (double)hit * G.lh + G.lh / 2;
        app_mouse(0, cx, cy, 2, 0);
        app_mouse(2, cx, cy, 2, 0);
        int word = G.tsel_on && G.tsel_c0 == 0 && G.tsel_c1 == 5;
        app_mouse(0, G.r_con.x + 8 + 6 * G.cw, cy, 1, 0);
        app_mouse(1, G.r_con.x + 8 + 9 * G.cw, cy, 1, 0);
        app_mouse(2, G.r_con.x + 8 + 9 * G.cw, cy, 1, 0);
        term_lock(t);
        char *sel = term_text(t, G.tsel_l0, G.tsel_c0, G.tsel_l1, G.tsel_c1);
        term_unlock(t);
        int drag = hit >= 0 && G.tsel_on && !strcmp(sel, "Ada");
        printf("[%s] terminal selection: double-click selects “hello” (%s), drag selects “%s” (%s)\n", word && drag ? " ok " : "FAIL",
               word ? "✓" : "✗", sel, drag ? "✓" : "✗");
        free(sel);
        fails += !(word && drag);
        G.tsel_on = 0;
        G.focus = FOCUS_EDITOR;
    }
    snprintf(path, sizeof(path), "%s/loop.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n#include <unistd.h>\nint main(void) {\n    for (int i = 0; i < 600; i++) { printf(\"tick %%d\\n\", i); fflush(stdout); usleep(50000); }\n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    {
        app_menu(M_RUN);
        int t1 = wait_term(run_term(), "tick 3", 30000);
        app_menu(M_RUN);
        int restarted = G.rerun == 1 || run_state() != RS_IDLE;
        uint64_t mark = con_end();
        int t2 = wait_until(c_idle, 5000) || 1;
        size_t cn;
        TH_S = NULL;
        double t0 = now_ms();
        int again = 0;
        while (now_ms() - t0 < 30000 && !again) {
            wait_until(c_running, 200);
            char *cs = con_copy_from(mark, &cn);
            again = strstr(cs, "tick 2") != NULL;
            free(cs);
        }
        app_menu(M_STOP);
        wait_until(c_idle, 5000);
        printf("[%s] Rerun: ⌘R while running stops and starts again (%s, %s)\n", t1 && t2 && restarted && again ? " ok " : "FAIL",
               restarted ? "✓" : "✗", again ? "✓" : "✗");
        fails += !(t1 && t2 && restarted && again);
    }
    {
        app_menu(M_TERMINAL);
        int foc = app_term_focused() && G.panel_tab == PT_TERM;
        int up = wait_until(shell_alive, 5000);
        usleep(300000);
        app_insert_text("echo pap$((6*7))");
        app_command("insertNewline:");
        int out = wait_term(shell_term(), "pap42", 10000);
        app_menu(M_TERMINAL);
        int back = !app_term_focused();
        printf("[%s] Terminal tab: ⌃` opens a shell and focuses it (%s), “echo pap$((6*7))” → pap42 (%s), ⌃` returns to the editor (%s)\n",
               foc && up && out && back ? " ok " : "FAIL", foc && up ? "✓" : "✗", out ? "✓" : "✗", back ? "✓" : "✗");
        fails += !(foc && up && out && back);
    }
    snprintf(path, sizeof(path), "%s/dbgin.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\nint main(void) {\n    int x = 0;\n    printf(\"x? \");\n    fflush(stdout);\n    if (scanf(\"%%d\", &x) != 1) return 1;\n"
               "    int y = x * 2;\n    printf(\"y=%%d\\n\", y);\n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    if (dap_available("lldb-dap")) {
        app_menu(M_GOTO_LINE);
        type_overlay("8");
        app_menu(M_TOGGLE_BP);
        G.dbg_line = -1;
        app_menu(M_DEBUG);
        int asked = wait_term(run_term(), "x?", 45000);
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        G.focus = FOCUS_CONSOLE;
        app_insert_text("21");
        app_command("insertNewline:");
        int stop = wait_until(c_paused_dbg, 20000) && G.dbg_line == 7;
        G.panel_tab = PT_LLDB;
        G.focus = FOCUS_CONSOLE;
        app_insert_text("p y");
        app_command("insertNewline:");
        int lldb = wait_term(lldb_term(), "42", 10000);
        G.focus = FOCUS_EDITOR;
        app_menu(M_RUN);
        int fin = wait_term(run_term(), "y=42", 15000);
        wait_until(c_idle, 10000);
        printf("[%s] Debug with input: program prompt in the Run tab (%s), “21⏎” typed into it (%s), LLDB tab “p y” → 42 (%s), continue prints y=42 (%s)\n",
               asked && stop && lldb && fin ? " ok " : "FAIL", asked ? "✓" : "✗", stop ? "✓" : "✗", lldb ? "✓" : "✗", fin ? "✓" : "✗");
        if (!(asked && stop && lldb && fin)) printf("       state %d dbg_line %lld\n", run_state(), (long long)G.dbg_line);
        fails += !(asked && stop && lldb && fin);
        app_menu(M_GOTO_LINE);
        type_overlay("8");
        app_menu(M_TOGGLE_BP);
    }
    snprintf(path, sizeof(path), "%s/lang_a.h", dir);
    f = xfopen(path, "w");
    fprintf(f, "int a(void);\n");
    fclose(f);
    snprintf(path, sizeof(path), "%s/lang_b.h", dir);
    f = xfopen(path, "w");
    fprintf(f, "int b(void);\n");
    fclose(f);
    snprintf(path, sizeof(path), "%s/lang_a.h", dir);
    app_open_path(path);
    {
        Doc *a = app_doc();
        draw_offscreen();
        PRect lr = rect(0, 0, 0, 0);
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_LANG) lr = G.hot[i].r;
        int hit = lr.w > 0 && lr.x > 80;
        app_menu(M_LANG);
        app_insert_text("c++");
        app_command("insertNewlineShift:");
        int cpp = !strcmp(lang_get(a->lang)->id, "cpp");
        snprintf(path, sizeof(path), "%s/lang_b.h", dir);
        app_open_path(path);
        int both = !strcmp(lang_get(app_doc()->lang)->id, "cpp");
        printf("[%s] language: status-bar label clickable on the language itself (%s), ⇧⏎ sets C++ for every .h file — this one (%s) and the next opened (%s)\n",
               hit && cpp && both ? " ok " : "FAIL", hit ? "✓" : "✗", cpp ? "✓" : "✗", both ? "✓" : "✗");
        fails += !(hit && cpp && both);
        app_menu(M_LANG);
        app_insert_text("C");
        app_command("insertNewlineShift:");
    }
    snprintf(path, sizeof(path), "%s/in.txt", dir);
    f = xfopen(path, "w");
    fprintf(f, "line from file\n");
    fclose(f);
    snprintf(path, sizeof(path), "%s/cfg.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n#include <stdlib.h>\nint main(int argc, char **argv) {\n    char l[64] = \"\";\n    if (!fgets(l, sizeof l, stdin)) l[0] = 0;\n"
               "    printf(\"argc=%%d %%s|%%s|%%s|%%s\", argc, argc > 1 ? argv[1] : \"\", argc > 2 ? argv[2] : \"\", getenv(\"PAP_X\") ? getenv(\"PAP_X\") : \"\", l);\n    return 0;\n}\n");
    fclose(f);
    app_open_path(path);
    {
        app_menu(M_RUNCFG);
        int open = G.ov == OV_RUNCFG;
        click_hot(HOT_CFG, 300);
        app_command("deleteToBeginningOfLine:");
        app_insert_text("With input");
        click_hot(HOT_CFG, 101);
        app_insert_text("one 'two words'");
        app_command("insertTab:");
        app_command("insertTab:");
        app_insert_text("PAP_X=42");
        app_command("insertTab:");
        app_insert_text("in.txt");
        click_hot(HOT_CFG, 201);
        int rel = G.cfg_n == 1 && G.cfg_list[0].release == 1;
        app_command("insertNewline:");
        char lbl[128];
        app_cfg_label(lbl, sizeof(lbl));
        int named = !strcmp(lbl, "With input") && G.ov == OV_NONE;
        uint64_t mark = con_end();
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        int fin = wait_until(c_idle, 30000);
        size_t cn;
        char *out = con_copy_from(mark, &cn);
        int good = fin && strstr(out, "argc=3 one|two words|42|line from file") != NULL && strstr(out, "-O2 -DNDEBUG") != NULL;
        printf("[%s] run configurations window: + adds “With input” (%s), Release selected (%s), toolbar shows it (%s), Run uses arguments, environment, stdin and -O2 (%s)\n",
               open && rel && named && good ? " ok " : "FAIL", open ? "✓" : "✗", rel ? "✓" : "✗", named ? "✓" : "✗", good ? "✓" : "✗");
        if (!good) printf("       %s\n", out);
        free(out);
        fails += !(open && rel && named && good);
        if (dap_available("lldb-dap")) {
            app_menu(M_DEBUG);
            int dok = wait_term(run_term(), "argc=3 one|two words|42|line from file", 45000);
            wait_until(c_idle, 10000);
            printf("[%s] run configuration in Debug: lldb-dap gets the same arguments, environment and stdin (%s)\n", dok ? " ok " : "FAIL", dok ? "✓" : "✗");
            fails += !dok;
        }
        G.test_pick = 0;
        click_hot(HOT_CFGSEL, 0);
        G.test_pick = -1;
        app_cfg_label(lbl, sizeof(lbl));
        int back = strstr(G.test_menu, "Language default|✓ With input|-|Edit Configurations…|New Configuration") != NULL && !strcmp(lbl, G.proj ? G.proj->name : "cfg.c");
        printf("[%s] toolbar configuration menu lists the configurations and switches back to the language default (%s)\n", back ? " ok " : "FAIL", back ? "✓" : "✗");
        if (!back) printf("       %s · %s\n", G.test_menu, lbl);
        fails += !back;
    }
    {
        Doc *d = app_doc();
        draw_offscreen();
        double gy = G.r_text.y + 2.5 * G.lh;
        G.test_pick = 0;
        app_mouse(3, G.r_gutter.x + 4, gy, 1, 0);
        int gut = strstr(G.test_menu, "Add Breakpoint|!Disable Breakpoint|Edit Breakpoint Condition…") != NULL && bp_has(d, 2);
        G.test_pick = 1;
        app_mouse(3, G.r_gutter.x + 4, gy, 1, 0);
        int dis = app_bp_off(d, 2) && bp_has(d, 2);
        app_menu(M_BPLIST);
        app_insert_text("cfg.c");
        int listed = G.ov == OV_BPLIST && G.ov_nres == 1;
        app_command("insertTab:");
        int en = !app_bp_off(d, 2);
        app_command("deleteForward:");
        int gone = !bp_has(d, 2);
        app_command("cancelOperation:");
        app_mouse_moved(G.r_gutter.x + 6, G.r_text.y + 3.5 * G.lh);
        int hov = G.gut_hover == 3 && app_cursor_at(G.r_gutter.x + 6, G.r_text.y + 3.5 * G.lh) == 4;
        app_mouse_moved(G.r_text.x + 100, G.r_text.y + 3.5 * G.lh);
        printf("[%s] breakpoints: disable from the gutter menu (%s), View Breakpoints lists it (%s), Tab re-enables (%s), ⌫ removes (%s), gutter hover shows the dot and a hand cursor (%s)\n",
               dis && listed && en && gone && hov ? " ok " : "FAIL", dis ? "✓" : "✗", listed ? "✓" : "✗", en ? "✓" : "✗", gone ? "✓" : "✗", hov ? "✓" : "✗");
        fails += !(dis && listed && en && gone && hov);
        G.test_pick = -1;
        app_mouse(3, G.r_text.x + 40, G.r_text.y + 3.5 * G.lh, 1, 0);
        int ed = strstr(G.test_menu, "Run ‘cfg.c’|Debug ‘cfg.c’|!Run to Cursor|-|Toggle Breakpoint|!Evaluate Expression…") != NULL;
        int nd0 = G.ndocs;
        PRect tr = rect(0, 0, 0, 0);
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_TAB && G.docs[G.hot[i].arg] == d) tr = G.hot[i].r;
        G.test_pick = 1;
        app_mouse(3, tr.x + tr.w / 2, tr.y + tr.h / 2, 1, 0);
        int tabs = nd0 > 1 && G.ndocs == 1 && app_doc() == d && strstr(G.test_menu, "Close|Close Others|") != NULL;
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        draw_offscreen();
        G.test_pick = 4;
        app_mouse(3, G.r_con.x + 40, G.r_con.y + 20, 1, 0);
        int cm = strstr(G.test_menu, "Copy|Paste|Select All|-|Clear All|-|Rerun") != NULL && strstr(G.test_menu, "Edit Configurations…") != NULL;
        G.test_pick = -1;
        printf("[%s] right-click menus: gutter adds/removes a breakpoint (%s), editor has Run/Debug/Run to Cursor/Evaluate (%s), tab “Close Others” (%s), Run tab has Clear/Rerun/Edit Run Configuration (%s)\n",
               gut && ed && tabs && cm ? " ok " : "FAIL", gut ? "✓" : "✗", ed ? "✓" : "✗", tabs ? "✓" : "✗", cm ? "✓" : "✗");
        if (!(gut && ed && tabs && cm)) printf("       last menu: %s · docs %d → %d · tab %.0f,%.0f %.0fx%.0f\n", G.test_menu, nd0, G.ndocs, tr.x, tr.y, tr.w, tr.h);
        fails += !(gut && ed && tabs && cm);
        app_menu(M_SIDE_RIGHT);
        app_menu(M_PANEL_RIGHT);
        app_layout();
        int sr = G.r_side.x > G.r_editors.x + G.r_editors.w - 1 && G.r_side.x + G.r_side.w >= G.w - 1;
        int pr = G.r_panel.x >= G.r_editors.x + G.r_editors.w && G.r_panel.h >= G.r_editors.h && G.r_con.h > 0;
        if (snap) {
            char sp[1100];
            snprintf(sp, sizeof(sp), "%.*s-right.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        app_menu(M_SIDE_RIGHT);
        app_menu(M_PANEL_RIGHT);
        app_layout();
        printf("[%s] layout: sidebar on the right (%s), panel on the right of the editor (%s)\n", sr && pr ? " ok " : "FAIL", sr ? "✓" : "✗", pr ? "✓" : "✗");
        fails += !(sr && pr);
    }
    {
        static const char *const progs[][2] = {
            { "crash_seg.c", "#include <stdio.h>\nint main(void) {\n    int *p = 0;\n    puts(\"before\");\n    fflush(stdout);\n    *p = 42;\n    return 0;\n}\n" },
            { "crash_abort.c", "#include <stdio.h>\n#include <stdlib.h>\nint main(void) {\n    puts(\"abort now\");\n    fflush(stdout);\n    abort();\n}\n" },
            { "crash_stack.c", "static int f(int n) {\n    volatile char b[4096];\n    b[0] = (char)n;\n    return f(n + 1) + b[0];\n}\nint main(void) { return f(0); }\n" },
            { "crash_flood.c", "#include <stdio.h>\nint main(void) {\n    for (long i = 0;; i++) {\n        printf(\"\\x1b[3%ldmline %ld \\x1b[0m\\n\", i % 8, i);\n        if (i == 400000) { int *p = 0; *p = 1; }\n    }\n}\n" },
        };
        int all = 1;
        for (int k = 0; k < 4; k++) {
            snprintf(path, sizeof(path), "%s/%s", dir, progs[k][0]);
            f = xfopen(path, "w");
            fputs(progs[k][1], f);
            fclose(f);
            app_open_path(path);
            uint64_t mark = con_end();
            app_menu(M_RUN);
            wait_until(c_running, 20000);
            double t0 = now_ms(), worst = 0;
            while (run_state() != RS_IDLE && now_ms() - t0 < 30000) {
                double a = now_ms();
                wait_until(c_never, 5);
                draw_offscreen();
                worst = PAP_MAX(worst, now_ms() - a);
            }
            size_t cn;
            char *out = con_copy_from(mark, &cn);
            const char *want = k == 1 ? "Crashed: SIGABRT" : "Crashed: SIG";
            int rok = run_state() == RS_IDLE && strstr(out, want) != NULL && worst < FRAME_LIMIT;
            printf("[%s] crash in Run (%s): editor stays alive, reports “%s…”, UI frame ≤ %.0f ms\n", rok ? " ok " : "FAIL", progs[k][0], want, worst);
            if (!rok) printf("       %s\n", cn > 400 ? out + cn - 400 : out);
            free(out);
            all &= rok;
            if (k == 3 || !dap_available("lldb-dap")) continue;
            G.dbg_line = -1;
            app_menu(M_DEBUG);
            int stop = wait_until(c_paused_dbg, 45000);
            draw_offscreen();
            int line = (int)G.dbg_line;
            for (int i = 0; i < 4 && run_state() != RS_IDLE; i++) { if (run_state() == RS_PAUSED) app_menu(M_PAUSE); wait_until(c_never, 300); draw_offscreen(); }
            app_menu(M_STOP);
            int idle = wait_until(c_idle, 15000);
            draw_offscreen();
            int dok = stop && idle && G.crash[0];
            if (!dok) {
                size_t dn;
                char *dc = con_copy_from(0, &dn);
                printf("       state %d dap %d line %lld crash “%s” msg “%s” console: %s\n", run_state(), dap_active(), (long long)G.dbg_line, dap_crash(), G.msg, dn > 600 ? dc + dn - 600 : dc);
                free(dc);
            }
            printf("[%s] crash in Debug (%s): stops at line %d with “%s”, continue/stop survive (%s)\n", dok ? " ok " : "FAIL", progs[k][0], line + 1, G.crash, idle ? "✓" : "✗");
            all &= dok;
        }
        fails += !all;
    }
    {
        char pf[PATH_MAX];
        snprintf(pf, sizeof(pf), "%s/stopall.pids", dir);
        snprintf(path, sizeof(path), "%s/stopall.c", dir);
        f = xfopen(path, "w");
        fprintf(f, "#include <signal.h>\n#include <stdio.h>\n#include <unistd.h>\n"
                   "static void deaf(void) { signal(SIGTERM, SIG_IGN); signal(SIGHUP, SIG_IGN); signal(SIGINT, SIG_IGN); }\n"
                   "int main(void) {\n    int fd[2];\n    if (pipe(fd)) return 1;\n"
                   "    pid_t a = fork();\n    if (!a) { deaf(); for (;;) pause(); }\n"
                   "    pid_t b = fork();\n    if (!b) { setsid(); pid_t c = fork(); if (c) { write(fd[1], &c, sizeof c); _exit(0); } deaf(); for (;;) pause(); }\n"
                   "    pid_t c = 0;\n    if (read(fd[0], &c, sizeof c) != sizeof c) return 2;\n"
                   "    pid_t d = fork();\n    if (!d) { setpgid(0, 0); deaf(); for (;;) pause(); }\n"
                   "    deaf();\n    FILE *f = fopen(\"%s\", \"w\");\n    fprintf(f, \"%%d %%d %%d %%d\\n\", (int)getpid(), (int)a, (int)c, (int)d);\n    fclose(f);\n"
                   "    puts(\"spawned\");\n    fflush(stdout);\n    for (volatile long i = 0;; i++) {}\n}\n", pf);
        fclose(f);
        unlink(pf);
        app_open_path(path);
        app_menu(M_RUN);
        int pids[4] = { 0 }, got = 0;
        double t0 = now_ms();
        while (!got && now_ms() - t0 < 30000) {
            wait_until(c_never, 50);
            FILE *g = fopen(pf, "r");
            if (g) { got = fscanf(g, "%d %d %d %d", &pids[0], &pids[1], &pids[2], &pids[3]) == 4; fclose(g); }
        }
        wait_until(c_never, 700);
        double ts = now_ms();
        app_menu(M_STOP);
        int idle = wait_until(c_idle, 2000);
        double tidle = now_ms() - ts;
        int dead = 0;
        for (int w = 0; w < 100 && dead < 4; w++) {
            dead = 0;
            for (int i = 0; i < 4; i++) dead += pids[i] > 0 && !reap_alive(pids[i]);
            if (dead < 4) wait_until(c_never, 20);
        }
        size_t cn;
        char *out = con_copy_from(0, &cn);
        int sok = got && idle && dead == 4 && strstr(out, "[Stopped") && !G.rerun && !G.pending_dap;
        printf("[%s] stop kills everything: program, deaf child, own process group, setsid double-fork daemon (%d/4 gone), idle in %.0f ms\n", sok ? " ok " : "FAIL", dead, tidle);
        if (!sok) printf("       got %d idle %d pids %d %d %d %d msg “%s” tail: %s\n", got, idle, pids[0], pids[1], pids[2], pids[3], G.msg, cn > 300 ? out + cn - 300 : out);
        free(out);
        for (int i = 0; i < 4; i++) if (pids[i] > 1 && reap_alive(pids[i])) kill(pids[i], SIGKILL);
        fails += !sok;
        app_menu(M_DEBUG);
        wait_until(c_never, 30);
        int building = G.pending_dap;
        app_menu(M_STOP);
        int idle2 = wait_until(c_idle, 2000);
        wait_until(c_never, 200);
        int ok2 = idle2 && !G.pending_dap && !dap_active() && !strstr(G.msg, "Build failed");
        printf("[%s] stop during the debug build cancels the build and the pending debugger (building %d)\n", ok2 ? " ok " : "FAIL", building);
        if (!ok2) printf("       idle %d pending %d dap %d msg “%s”\n", idle2, G.pending_dap, dap_active(), G.msg);
        fails += !ok2;
        if (dap_available("lldb-dap")) {
            unlink(pf);
            app_menu(M_DEBUG);
            got = 0;
            t0 = now_ms();
            while (!got && now_ms() - t0 < 45000) {
                wait_until(c_never, 50);
                FILE *g = fopen(pf, "r");
                if (g) { got = fscanf(g, "%d %d %d %d", &pids[0], &pids[1], &pids[2], &pids[3]) == 4; fclose(g); }
            }
            int ap = dap_adapter_pid();
            wait_until(c_never, 700);
            ts = now_ms();
            app_menu(M_STOP);
            int gone = !dap_active() && run_state() == RS_IDLE;
            tidle = now_ms() - ts;
            dead = 0;
            for (int w = 0; w < 100 && dead < 5; w++) {
                dead = !reap_alive(ap);
                for (int i = 0; i < 4; i++) dead += pids[i] > 0 && !reap_alive(pids[i]);
                if (dead < 5) wait_until(c_never, 20);
            }
            int ok3 = got && gone && dead == 5;
            printf("[%s] stop while debugging kills debuggee, its children and lldb-dap (%d/5 gone), idle in %.0f ms\n", ok3 ? " ok " : "FAIL", dead, tidle);
            if (!ok3) printf("       got %d gone %d ap %d pids %d %d %d %d\n", got, gone, ap, pids[0], pids[1], pids[2], pids[3]);
            for (int i = 0; i < 4; i++) if (pids[i] > 1 && reap_alive(pids[i])) kill(pids[i], SIGKILL);
            fails += !ok3;
        }
        unlink(pf);
    }
    snprintf(path, sizeof(path), "%s/perf_demo.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <pthread.h>\n#include <stdlib.h>\n#include <string.h>\n#include <unistd.h>\n#include <time.h>\n"
               "static void *spin(void *a) { volatile double x = 0; time_t t = time(0); while (time(0) - t < 4) x += 1; (void)a; return 0; }\n"
               "int main(void) {\n    char *m = malloc(200u << 20);\n    memset(m, 1, 200u << 20);\n    pthread_t a, b;\n"
               "    pthread_create(&a, 0, spin, 0);\n    pthread_create(&b, 0, spin, 0);\n    pthread_join(a, 0);\n    pthread_join(b, 0);\n    return m[5] - 1;\n}\n");
    fclose(f);
    app_open_path(path);
    {
        G.show_panel = 1;
        G.panel_tab = PT_PERF;
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        double t0 = now_ms();
        while (run_state() != RS_IDLE && now_ms() - t0 < 40000) { wait_until(c_never, 100); draw_offscreen(); }
        const Perf *pf = perf_get();
        int pok = pf->n >= 4 && pf->peak_mem > 150e6 && pf->peak_cpu > 100 && pf->nth >= 3 && !strcmp(pf->name, "perf_demo");
        printf("[%s] CPU & Memory tab: “%s” sampled %d times, peak CPU %.0f%%, peak memory %.0f MB, %d threads listed\n", pok ? " ok " : "FAIL",
               pf->name, pf->n, pf->peak_cpu, pf->peak_mem / 1e6, pf->nth);
        fails += !pok;
        G.panel_tab = PT_CONSOLE;
    }
    {
        draw_offscreen();
        G.test_pick = 0;
        app_mouse(3, G.r_side.x + 20, G.r_side.y + 6, 1, 0);
        app_layout();
        int moved = G.side_right && G.r_side.x > G.w / 2 && strstr(G.test_menu, "Move Sidebar to the Right") != NULL;
        draw_offscreen();
        app_mouse(3, G.r_side.x + 20, G.r_side.y + 6, 1, 0);
        app_layout();
        int back = !G.side_right && G.r_side.x == 0;
        G.test_pick = -1;
        printf("[%s] sidebar: right-click → Move Sidebar to the Right (%s) and back to the Left (%s)\n", moved && back ? " ok " : "FAIL", moved ? "✓" : "✗", back ? "✓" : "✗");
        if (!(moved && back)) printf("       menu “%.300s” side_right %d side %.0f,%.0f ov %d\n", G.test_menu, G.side_right, G.r_side.x, G.r_side.y, G.ov);
        fails += !(moved && back);
    }
    {
        char p2[PATH_MAX], p3[PATH_MAX];
        snprintf(path, sizeof(path), "%s/code.txt", dir);
        snprintf(p2, sizeof(p2), "%s/code.c", dir);
        unlink(p2);
        f = xfopen(path, "w");
        fprintf(f, "int main(void) {\n    return 0;\n}\n");
        fclose(f);
        app_open_path(path);
        Doc *d = app_doc();
        int wrap0 = d->wrap;
        app_menu(M_LANG);
        app_insert_text("C");
        app_command("insertNewline:");
        int lang = !strcmp(lang_get(d->lang)->id, "c") && wrap0 && !d->wrap;
        app_insert_text(" ");
        G.test_alert = 1;
        app_menu(M_SAVE);
        G.test_alert = 0;
        int ren = !strcmp(d->name, "code.c") && access(p2, R_OK) == 0 && access(path, F_OK) != 0 && !doc_modified(d);
        snprintf(p3, sizeof(p3), "%s/notes.txt", dir);
        f = xfopen(p3, "w");
        fprintf(f, "SELECT 1;\n");
        fclose(f);
        app_open_path(p3);
        Doc *e = app_doc();
        app_menu(M_LANG);
        app_insert_text("SQL");
        app_command("insertNewline:");
        G.test_alert = 2;
        app_menu(M_CLOSE_TAB);
        G.test_alert = 0;
        int kept = access(p3, R_OK) == 0 && app_doc() != e;
        printf("[%s] language change: highlighting and wrap follow C (%s), Save offers code.txt → code.c and renames it (%s), Close with “Keep the Name” keeps notes.txt (%s)\n",
               lang && ren && kept ? " ok " : "FAIL", lang ? "✓" : "✗", ren ? "✓" : "✗", kept ? "✓" : "✗");
        fails += !(lang && ren && kept);
    }
    {
        int clean = 1;
        for (int i = 0; i < keys_count(); i++) { const char *sy; if (keys_conflict(i, &sy) >= 0 || sy) { clean = 0; printf("       default conflict: %s\n", keys_at(i)->title); } }
        int run = -1, fnext = -1;
        for (int i = 0; i < keys_count(); i++) {
            if (keys_at(i)->tag == M_RUN) run = i;
            if (keys_at(i)->tag == M_FIND_NEXT) fnext = i;
        }
        app_menu(M_SETTINGS);
        int open = G.ov == OV_SETTINGS && G.ov_nres > 60;
        app_insert_text("Run");
        int filt = G.ov_nres > 0 && G.ov_nres < 30;
        G.ov_len = 0;
        G.ov_text[0] = 0;
        app_command("deleteBackward:");
        click_hot(HOT_KEYREC, run);
        int rec = app_key_recording() && G.key_rec == run;
        app_key_record("x", 0);
        int refused = app_key_recording();
        app_key_record("g", MOD_CMD);
        int conf = keys_conflict(run, NULL) == fnext && keys_conflict(fnext, NULL) == run;
        click_hot(HOT_KEYREC, fnext);
        int inplace = G.key_rec == fnext;
        app_key_record("F9", 0);
        int fixed = keys_conflict(run, NULL) < 0 && keys_conflict(fnext, NULL) < 0 && !strcmp(keys_at(fnext)->key, "F9");
        char lb[64];
        keys_label(keys_at(run)->key, keys_at(run)->mods, lb, sizeof(lb));
        int lab = !strcmp(lb, "⌘G");
        click_hot(HOT_SETBTN, 0);
        int reset = !keys_modified(run) && !keys_modified(fnext);
        click_hot(HOT_SETBTN, 1);
        printf("[%s] settings: defaults have no conflicts (%s), opens with all commands (%s), search (%s), record ⌘G for Run (%s, plain key refused %s), conflict with Find Next shown (%s), fixed in place with F9 (%s, %s), Reset All (%s)\n",
               clean && open && filt && rec && refused && conf && inplace && fixed && lab && reset ? " ok " : "FAIL", clean ? "✓" : "✗", open ? "✓" : "✗",
               filt ? "✓" : "✗", rec ? "✓" : "✗", refused ? "✓" : "✗", conf ? "✓" : "✗", inplace ? "✓" : "✗", fixed ? "✓" : "✗", reset ? "✓" : "✗");
        fails += !(clean && open && filt && rec && refused && conf && inplace && fixed && lab && reset && G.ov == OV_NONE);
    }
    {
        snprintf(path, sizeof(path), "%s/sq.c", dir);
        app_open_path(path);
        G.show_panel = 1;
        G.panel_tab = PT_PERF;
        app_menu(M_RUN);
        int keep = G.panel_tab == PT_PERF && G.show_panel;
        wait_until(c_idle, 30000);
        int sp = G.show_panel, ss = G.show_side;
        click_hot(HOT_TOGGLE_PANEL, 0);
        int p1 = G.show_panel == !sp;
        click_hot(HOT_TOGGLE_PANEL, 0);
        click_hot(HOT_TOGGLE_SIDE, 0);
        int s1 = G.show_side == !ss;
        click_hot(HOT_TOGGLE_SIDE, 0);
        int back = G.show_panel == sp && G.show_side == ss;
        printf("[%s] Run keeps the open panel tab (%s); status-bar arrow toggles the panel (%s); toolbar button toggles the file explorer (%s)\n",
               keep && p1 && s1 && back ? " ok " : "FAIL", keep ? "✓" : "✗", p1 ? "✓" : "✗", s1 ? "✓" : "✗");
        fails += !(keep && p1 && s1 && back);
        G.panel_tab = PT_CONSOLE;
    }
    G.no_lsp = 1;
    snprintf(path, sizeof(path), "%s/typing.c", dir);
    f = xfopen(path, "w");
    fprintf(f, "#include <stdio.h>\n#include <string.h>\n");
    fclose(f);
    app_open_path(path);
    {
        Doc *d = app_doc();
        app_command("moveToEndOfDocument:");
        type_chars("int main(void) {");
        app_command("insertNewline:");
        type_chars("printf(\"x\";");
        app_command("insertNewline:");
        type_chars("for (int i = 0;");
        app_command("moveToEndOfLine:");
        app_command("insertNewline:");
        app_command("insertNewline:");
        type_chars("memc");
        int k = 0;
        for (int i = 0; i < G.ncomp; i++) if (!strcmp(G.comp[i].label, "memcpy")) k = i + 1;
        if (k) { G.comp_sel = k - 1; app_command("insertTab:"); }
        app_command("cancelOperation:");
        app_command("moveToEndOfLine:");
        app_command("insertNewline:");
        type_chars("size_t n = strl");
        k = 0;
        for (int i = 0; i < G.ncomp; i++) if (!strcmp(G.comp[i].label, "strlen")) k = i + 1;
        if (k) { G.comp_sel = k - 1; app_command("insertTab:"); }
        app_command("cancelOperation:");
        app_command("moveToEndOfDocument:");
        app_command("insertNewline:");
        type_chars("struct P {");
        app_command("insertNewline:");
        char *t = doc_text(d, 0, d->len);
        int blk = strstr(t, "int main(void) {\n    printf(\"x\");\n") != NULL;
        int forok = strstr(t, "for (int i = 0;)") != NULL;
        int semi = strstr(t, "memcpy(dst, src, n);") != NULL;
        int nosemi = strstr(t, "size_t n = strlen(s)") != NULL && !strstr(t, "strlen(s);");
        int strc = strstr(t, "struct P {\n") && strstr(t, "\n};");
        int closed = 0;
        for (const char *q = t; (q = strstr(q, "\n}")); q++) closed++;
        printf("[%s] typing help: { + Return makes the block (%s), ; jumps out of printf(…) (%s) but not in for (%s), completion adds ; at a statement (%s) not in an expression (%s), struct gets }; (%s)\n",
               blk && forok && semi && nosemi && strc && closed >= 2 ? " ok " : "FAIL", blk ? "✓" : "✗", blk ? "✓" : "✗", forok ? "✓" : "✗", semi ? "✓" : "✗", nosemi ? "✓" : "✗", strc ? "✓" : "✗");
        if (!(blk && forok && semi && nosemi && strc && closed >= 2)) printf("%s\n", t);
        fails += !(blk && forok && semi && nosemi && strc && closed >= 2);
        free(t);
        d->saved_gen = d->gen;
    }
    {
        static const struct { const char *name, *bytes; size_t n; const char *want; uint32_t enc; } EF[] = {
            { "enc_mixed.c", "// \xce\x9a\xce\xb1\xce\xbb\xce\xb7\xce\xbc\xce\xad\xcf\x81\xce\xb1\nint x; /* \xa9 */\n", 0, "// Καλημέρα", 0 },
            { "enc_u16.txt", "\x93\x03\xb5\x03\xb9\x03\xac\x03\x20\x00\xc3\x03\xbf\x03\xc5\x03\x0a\x00", 18, "Γειά σου\n", kCFStringEncodingUTF16LE },
            { "enc_1253.txt", "\xc3\xe5\xe9\xdc \xf3\xef\xf5 \xea\xfc\xf3\xec\xe5\n", 0, "Γειά σου κόσμε\n", kCFStringEncodingWindowsGreek },
        };
        int eok = 1;
        char got[3][80];
        for (int k = 0; k < 3; k++) {
            snprintf(path, sizeof(path), "%s/%s", dir, EF[k].name);
            f = xfopen(path, "wb");
            fwrite(EF[k].bytes, 1, EF[k].n ? EF[k].n : strlen(EF[k].bytes), f);
            fclose(f);
            app_open_path(path);
            Doc *ed = app_doc();
            char *t = doc_text(ed, 0, ed->len);
            int okx = ed->enc == EF[k].enc && !strncmp(t, EF[k].want, strlen(EF[k].want));
            draw_offscreen();
            int hot = 0;
            for (int i = 0; i < G.nhot; i++) hot |= G.hot[i].id == HOT_ENC;
            snprintf(got[k], sizeof(got[k]), "%s%s", doc_encoding_name(ed), okx && hot ? "" : " ✗");
            eok &= okx && hot;
            free(t);
        }
        snprintf(path, sizeof(path), "%s/enc_conv.txt", dir);
        f = xfopen(path, "w");
        fputs("Καλημέρα\n", f);
        fclose(f);
        app_open_path(path);
        G.test_pick = 14;
        click_hot(HOT_ENC, 0);
        f = xfopen(path, "rb");
        char raw[64] = "";
        size_t rn = fread(raw, 1, sizeof(raw) - 1, f);
        fclose(f);
        raw[rn] = 0;
        int conv = !strcmp(raw, "\xca\xe1\xeb\xe7\xec\xdd\xf1\xe1\n") && app_doc()->enc == kCFStringEncodingWindowsGreek;
        G.test_pick = 1;
        click_hot(HOT_ENC, 0);
        int reo = app_doc()->enc == 0 && app_doc()->enc_forced;
        G.test_pick = 4;
        click_hot(HOT_ENC, 0);
        char *t2 = doc_text(app_doc(), 0, app_doc()->len);
        int back = app_doc()->enc == kCFStringEncodingWindowsGreek && !strcmp(t2, "Καλημέρα\n");
        free(t2);
        G.test_pick = -1;
        int okE = eok && conv && reo && back;
        printf("[%s] encodings: %s · %s · %s shown next to the language; Save with Windows-1253 (%s), Reopen as UTF-8 (%s) and back (%s)\n",
               okE ? " ok " : "FAIL", got[0], got[1], got[2], conv ? "✓" : "✗", reo ? "✓" : "✗", back ? "✓" : "✗");
        fails += !okE;
    }
    {
        snprintf(path, sizeof(path), "%s/enc_mixed.c", dir);
        app_open_path(path);
        G.gutter_set = 0;
        app_layout();
        draw_offscreen();
        double w0 = G.gutter_w, gx = G.r_gutter.x + G.r_gutter.w + 1, gy = G.r_gutter.y + 40;
        int cur = app_cursor_at(gx, gy);
        app_mouse(0, gx, gy, 1, 0);
        app_mouse(1, gx + 80, gy, 1, 0);
        app_mouse(2, gx + 80, gy, 1, 0);
        app_layout();
        double w1 = G.gutter_w;
        double gx2 = G.r_gutter.x + G.r_gutter.w + 1;
        app_mouse(0, gx2, gy, 2, 0);
        app_mouse(2, gx2, gy, 2, 0);
        app_layout();
        double w2 = G.gutter_w;
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        click_hot(HOT_PANEL_CLOSE, 0);
        int closed = !G.show_panel;
        click_hot(HOT_TOGGLE_PANEL, 0);
        int opened = G.show_panel;
        int okx = cur == 2 && fabs(w1 - w0 - 80) < 2 && fabs(w2 - w0) < 0.5 && closed && opened;
        printf("[%s] line-number column: resize cursor (%s), drag widens %.0f → %.0f px, double-click resets (%s); panel ▼ closes (%s), status ▲ opens (%s)\n",
               okx ? " ok " : "FAIL", cur == 2 ? "✓" : "✗", w0, w1, fabs(w2 - w0) < 0.5 ? "✓" : "✗", closed ? "✓" : "✗", opened ? "✓" : "✗");
        fails += !okx;
    }
    {
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        draw_offscreen();
        double tx = -1, ty = -1, fx = 1e9;
        for (int i = 0; i < G.nhot; i++) {
            if (G.hot[i].id != HOT_PANEL_TAB) continue;
            if (G.hot[i].arg == PT_GIT) { tx = G.hot[i].r.x + G.hot[i].r.w / 2; ty = G.hot[i].r.y + G.hot[i].r.h / 2; }
            fx = PAP_MIN(fx, G.hot[i].r.x);
        }
        app_mouse(0, tx, ty, 1, 0);
        for (double x = tx; x > fx - 30; x -= 15) { app_mouse(1, x, ty + 3, 1, 0); draw_offscreen(); }
        app_mouse(2, fx - 30, ty, 1, 0);
        int tabs = G.tab_order[0] == PT_GIT && G.panel_tab == PT_CONSOLE;
        draw_offscreen();
        double sx = -1, sy = -1, rx = 1e9;
        for (int i = 0; i < G.nhot; i++) {
            if (!in_rect(G.r_tool, G.hot[i].r.x + 1, G.hot[i].r.y + 1)) continue;
            if (G.hot[i].id == HOT_STOP) { sx = G.hot[i].r.x + G.hot[i].r.w / 2; sy = G.hot[i].r.y + G.hot[i].r.h / 2; }
            if (G.hot[i].id == HOT_RUN) rx = G.hot[i].r.x;
        }
        app_mouse(0, sx, sy, 1, 0);
        for (double x = sx; x > rx - 20; x -= 10) { app_mouse(1, x, sy, 1, 0); draw_offscreen(); }
        app_mouse(2, rx - 20, sy, 1, 0);
        int ps = -1, pr = -1;
        for (int i = 0; i < TI_COUNT; i++) { if (G.tool_order[i] == TI_STOP) ps = i; if (G.tool_order[i] == TI_RUN) pr = i; }
        int tools = ps >= 0 && ps < pr && run_state() == RS_IDLE;
        draw_offscreen();
        G.test_pick = 0;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_PANEL_TAB) { app_mouse(3, G.hot[i].r.x + 4, G.hot[i].r.y + 4, 1, 0); break; }
        draw_offscreen();
        app_mouse(3, G.w - 20, G.r_tool.y + G.r_tool.h / 2, 1, 0);
        G.test_pick = -1;
        int reset = 1;
        for (int i = 0; i < PT_COUNT; i++) reset &= G.tab_order[i] == i;
        static const int DEF_TOOLS[TI_COUNT] = { TI_STEPS, TI_MAPTOOLS, TI_CFG, TI_RUN, TI_MAP, TI_DEBUG, TI_PAUSE, TI_STOP, TI_SIDE };
        for (int i = 0; i < TI_COUNT; i++) reset &= G.tool_order[i] == DEF_TOOLS[i];
        int okx = tabs && tools && reset;
        printf("[%s] reorder: drag the Git tab to the front (%s), drag Stop before Run (%s), right-click → Reset Order (%s)\n",
               okx ? " ok " : "FAIL", tabs ? "✓" : "✗", tools ? "✓" : "✗", reset ? "✓" : "✗");
        if (!okx) { printf("       tabs:"); for (int i = 0; i < PT_COUNT; i++) printf(" %d", G.tab_order[i]); printf("  tools:"); for (int i = 0; i < TI_COUNT; i++) printf(" %d", G.tool_order[i]); printf("\n"); }
        fails += !okx;
    }
    {
        snprintf(path, sizeof(path), "%s/enc_mixed.c", dir);
        app_open_path(path);
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        draw_offscreen();
        double hx = -1, hy = -1, gxr = -1;
        for (int i = 0; i < G.nhot; i++) {
            if (G.hot[i].id == HOT_LANG) { hx = G.hot[i].r.x + G.hot[i].r.w / 2; hy = G.hot[i].r.y + G.hot[i].r.h / 2; }
            if (G.hot[i].id == HOT_GIT_TOGGLE) gxr = G.hot[i].r.x + 4;
        }
        app_mouse(0, hx, hy, 1, 0);
        for (double x = hx; x < gxr; x += 25) { app_mouse(1, x, hy, 1, 0); draw_offscreen(); }
        app_mouse(2, gxr, hy, 1, 0);
        int pl = -1, psp = -1;
        for (int i = 0; i < ST_COUNT; i++) { if (G.status_order[i] == ST_LANG) pl = i; if (G.status_order[i] == ST_SPACER) psp = i; }
        draw_offscreen();
        double lx = -1;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_LANG) lx = G.hot[i].r.x;
        int sb = pl > psp && lx > G.w / 2;
        double cx = -1, cy = -1, clx = -1;
        for (int i = 0; i < G.nhot; i++) {
            if (G.hot[i].id == HOT_PANEL_CLOSE) { cx = G.hot[i].r.x + G.hot[i].r.w / 2; cy = G.hot[i].r.y + G.hot[i].r.h / 2; }
            if (G.hot[i].id == HOT_CLEAR) clx = G.hot[i].r.x;
        }
        app_mouse(0, cx, cy, 1, 0);
        for (double x = cx; x > clx - 10; x -= 8) { app_mouse(1, x, cy, 1, 0); draw_offscreen(); }
        app_mouse(2, clx - 10, cy, 1, 0);
        int ph = G.phdr_order[0] == 1 && G.show_panel;
        int nd0 = G.ndocs, i0 = G.cur;
        Doc *mine = app_doc();
        draw_offscreen();
        double tx = -1, ty = -1, fx = 1e9;
        for (int i = 0; i < G.nhot; i++) {
            if (G.hot[i].id != HOT_TAB) continue;
            fx = PAP_MIN(fx, G.hot[i].r.x);
            if (G.hot[i].arg == i0) { tx = G.hot[i].r.x + G.hot[i].r.w / 2; ty = G.hot[i].r.y + G.hot[i].r.h / 2; }
        }
        app_mouse(0, tx, ty, 1, 0);
        for (double x = tx; x > fx - 10; x -= 20) { app_mouse(1, x, ty, 1, 0); draw_offscreen(); }
        app_mouse(2, fx - 10, ty, 1, 0);
        int i1 = -1;
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == mine) i1 = i;
        int ft = tx > 0 && i1 >= 0 && i1 < i0 && app_doc() == mine && G.ndocs == nd0;
        draw_offscreen();
        G.test_pick = 0;
        app_mouse(3, G.w / 2, G.r_status.y + G.r_status.h / 2, 1, 0);
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_CLEAR) { app_mouse(3, G.hot[i].r.x + 4, G.hot[i].r.y + 4, 1, 0); break; }
        G.test_pick = -1;
        int rs = 1;
        for (int i = 0; i < ST_COUNT; i++) rs &= G.status_order[i] == i;
        for (int i = 0; i < 2; i++) rs &= G.phdr_order[i] == i;
        int okx = sb && ph && ft && rs;
        printf("[%s] reorder everywhere: status-bar “C” dragged to the right side (%s), ▼ before Clear (%s), file tab moved to the front and opened (%s), Reset Order (%s)\n",
               okx ? " ok " : "FAIL", sb ? "✓" : "✗", ph ? "✓" : "✗", ft ? "✓" : "✗", rs ? "✓" : "✗");
        if (!okx) { printf("       status:"); for (int i = 0; i < ST_COUNT; i++) printf(" %d", G.status_order[i]); printf(" lx %.0f phdr %d %d tab %d → %d\n", lx, G.phdr_order[0], G.phdr_order[1], i0, i1); }
        fails += !okx;
    }
    {
        snprintf(path, sizeof(path), "%s/rep.c", dir);
        f = xfopen(path, "w");
        fprintf(f, "#include <stdio.h>\nstatic int unused_fn(void) { return 1; }\nint main(void) {\n    int x;\n    if (x = 3) {}\n"
                   "    fprintf(stderr, \"==1==ERROR: AddressSanitizer: heap-use-after-free on address 0x6020 at pc 0x1\\nREAD of size 4 at 0x6020 thread T0\\n"
                   "    #0 0x100003f00 in main %s/rep.c:8:12\\n    #1 0x18d6 in start+0x9a4 (dyld:arm64e+0xff)\\n\\nfreed by thread T0 here:\\n    #0 0x1006 in free+0x70 (libclang_rt.asan_osx_dynamic.dylib:arm64e+0x3e)\\n    #1 0x100003e9 in main %s/rep.c:7:5\\n\\n"
                   "SUMMARY: AddressSanitizer: heap-use-after-free %s/rep.c:8:12 in main\\nShadow bytes around the buggy address:\\n  0x6020: fa fa\\n==1==ABORTING\\n"
                   "\\n=================================================================\\n==2==ERROR: LeakSanitizer: detected memory leaks\\n\\nDirect leak of 16 byte(s) in 1 object(s) allocated from:\\n    #0 0x1006 in malloc+0x70 (libclang_rt.asan_osx_dynamic.dylib:arm64e+0x3e)\\n    #1 0x100003e9 in main %s/rep.c:6:9\\n\\n"
                   "SUMMARY: AddressSanitizer: 16 byte(s) leaked in 1 allocation(s).\\n\");\n    return 0;\n}\n", dir, dir, dir, dir);
        fclose(f);
        app_open_path(path);
        uint64_t mark = con_end();
        (void)mark;
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        wait_until(c_idle, 30000);
        const Problem *all;
        int na = app_problems(&all), asan = -1, lsan = -1, warn = 0, kids = 0, frame8 = 0;
        for (int i = 0; i < na; i++) {
            if (all[i].depth) continue;
            if (strstr(all[i].msg, "heap-use-after-free") && all[i].src == PS_SAN) asan = i;
            if (strstr(all[i].msg, "Direct leak of 16")) lsan = i;
            warn += all[i].severity == 2 && strstr(all[i].path, "rep.c") != NULL;
        }
        for (int i = asan + 1; asan >= 0 && i < na && all[i].depth; i++) { kids++; frame8 |= !strncmp(all[i].msg, "#0 main", 7) && all[i].line == 7; }
        const PRow *rows;
        int nr = app_prob_rows(&rows), open_kids = 0;
        for (int i = 0; i < nr; i++) open_kids += rows[i].kind == 2;
        G.prob_hide[2] = 1;
        snprintf(G.prob_filter, sizeof(G.prob_filter), "use-after");
        int nr2 = app_prob_rows(&rows), only = nr2 >= 2 && rows[1].kind == 1 && strstr(all[rows[1].idx].msg, "use-after") != NULL;
        G.prob_hide[2] = 0;
        G.prob_filter[0] = 0;
        G.show_panel = 1;
        G.panel_tab = PT_PROBLEMS;
        draw_offscreen();
        click_hot(HOT_PROB_ROW, 0);
        int nr3 = app_prob_rows(&rows);
        click_hot(HOT_PROB_ROW, 0);
        int okP = asan >= 0 && lsan >= 0 && warn >= 2 && kids >= 4 && frame8 && open_kids >= 4 && only && nr3 < nr;
        printf("[%s] problems: ASan report as a tree (%d children, #0 main → rep.c:8 %s), LeakSanitizer leak (%s), %d compiler warnings, filter by text and severity (%s), collapse a file (%s)\n",
               okP ? " ok " : "FAIL", kids, frame8 ? "✓" : "✗", lsan >= 0 ? "✓" : "✗", warn, only ? "✓" : "✗", nr3 < nr ? "✓" : "✗");
        if (!okP) for (int i = 0; i < na && i < 30; i++) printf("       d%d s%d src%d %s:%d %s [%s]\n", all[i].depth, all[i].severity, all[i].src, all[i].path, all[i].line + 1, all[i].msg, all[i].code);
        fails += !okP;
        snprintf(path, sizeof(path), "%s/an.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdlib.h>\n#include <string.h>\nint use(int n) {\n    char *s = malloc(8);\n    strcpy(s, \"hi\");\n    return n;\n}\n", f);
        fclose(f);
        app_open_path(path);
        app_menu(M_ANALYZE);
        double t0 = now_ms();
        int done = 0, total = 0;
        while (an_progress(&done, &total) && now_ms() - t0 < 60000) wait_until(c_never, 50);
        wait_until(c_never, 100);
        na = app_problems(&all);
        int an = -1, steps = 0;
        for (int i = 0; i < na; i++) if (!all[i].depth && all[i].src == PS_ANALYZER && strstr(all[i].code, "Malloc") && strstr(all[i].path, "an.c")) an = i;
        for (int i = an + 1; an >= 0 && i < na && all[i].depth; i++) steps++;
        int okA = an >= 0 && steps >= 1;
        printf("[%s] static analysis: clang --analyze finds “%s” [%s] with %d path step%s\n", okA ? " ok " : "FAIL", an >= 0 ? all[an].msg : "nothing", an >= 0 ? all[an].code : "", steps, steps == 1 ? "" : "s");
        if (!okA) printf("       %s\n", G.msg);
        fails += !okA;
        int saved_lsp = G.no_lsp;
        G.no_lsp = 0;
        snprintf(path, sizeof(path), "%s/fix.c", dir);
        f = xfopen(path, "w");
        fputs("int main(void) {\n    printf(\"hello\\n\");\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        Doc *fd = app_doc();
        int fixable = -1;
        t0 = now_ms();
        while (fixable < 0 && now_ms() - t0 < 25000) {
            wait_until(c_never, 100);
            const Diag *dg;
            int nd = lsp_diags(fd, &dg);
            for (int i = 0; i < nd; i++) if (dg[i].nfix) fixable = i;
        }
        int fixed = 0;
        if (fixable >= 0) {
            G.show_panel = 1;
            G.panel_tab = PT_PROBLEMS;
            draw_offscreen();
            int fr = -1;
            const PRow *prs;
            const Problem *pa;
            int npr = app_prob_rows(&prs), npa = app_problems(&pa);
            for (int i = 0; i < G.nhot; i++) {
                int a = G.hot[i].arg;
                if (G.hot[i].id == HOT_PROB_FIX && a >= 0 && a < npr && prs[a].idx >= 0 && prs[a].idx < npa && strstr(pa[prs[a].idx].path, "/fix.c")) fr = a;
            }
            if (fr >= 0) click_hot(HOT_PROB_FIX, fr);
            char *ft = doc_text(fd, 0, fd->len);
            fixed = strstr(ft, "#include <stdio.h>") != NULL;
            free(ft);
        }
        G.no_lsp = saved_lsp;
        int okF = fixable >= 0 && fixed;
        printf("[%s] quick-fix: clangd offers a fix for printf without its header (%s) and Fix inserts #include <stdio.h> (%s)\n", okF ? " ok " : "FAIL", fixable >= 0 ? "✓" : "✗", fixed ? "✓" : "✗");
        fails += !okF;
    }
    if (dap_available("lldb-dap")) {
        snprintf(path, sizeof(path), "%s/wpt.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\nstruct P { int x, y; };\nint main(void) {\n    struct P pts[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };\n    int total = 0;\n    double ratio = 0.5;\n"
              "    for (int i = 0; i < 3; i++) total += pts[i].x;\n    pts[1].y = 40;\n    printf(\"%d %d %f\\n\", total, pts[1].y, ratio);\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        app_menu(M_GOTO_LINE);
        type_overlay("7");
        app_menu(M_TOGGLE_BP);
        G.dbg_line = -1;
        app_menu(M_DEBUG);
        int st = wait_until(c_paused_dbg, 45000);
        int nw0;
        dap_watches(&nw0);
        for (int i = nw0 - 1; i >= 0; i--) dap_watch_remove(i);
        dap_watch_add("pts");
        dap_watch_add("total");
        dap_watch_add("pts[1].y");
        wait_until(c_never, 1200);
        int nw;
        DWatch *ws = dap_watches(&nw);
        dap_toggle(&ws[0].root);
        wait_until(c_never, 1000);
        ws = dap_watches(&nw);
        const WRow *wr;
        int nwr = app_watch_rows(&wr);
        int tree = nwr >= 6 && wr[1].depth == 1;
        ws[1].fmt = 1;
        char fv[64];
        app_watch_fmt("42", "int", 1, fv, sizeof(fv));
        int hex = !strcmp(fv, "0x0000002a");
        app_watch_fmt("-1", "short", 2, fv, sizeof(fv));
        int bin = !strcmp(fv, "0b1111_1111_1111_1111");
        int wp = dap_watch_wp(2, 1);
        double t0 = now_ms();
        while (!ws[2].wp && now_ms() - t0 < 8000) { wait_until(c_never, 50); ws = dap_watches(&nw); }
        int armed = ws[2].wp;
        app_menu(M_GOTO_LINE);
        type_overlay("7");
        app_menu(M_TOGGLE_BP);
        G.dbg_line = -1;
        app_menu(M_PAUSE);
        wait_until(c_running, 3000);
        int hit = wait_until(c_paused_dbg, 15000);
        wait_until(c_never, 800);
        ws = dap_watches(&nw);
        int line = (int)G.dbg_line + 1;
        int changed = ws[2].value && !strcmp(ws[2].value, "40");
        G.setval_var = &ws[1].root;
        app_ov_open(OV_SETVAL);
        app_insert_text("123");
        app_command("insertNewline:");
        wait_until(c_never, 1500);
        ws = dap_watches(&nw);
        int setv = ws[1].value && !strcmp(ws[1].value, "123");
        int okW = st && tree && hex && bin && wp && armed && hit && line >= 8 && line <= 9 && changed && setv;
        printf("[%s] watches: struct array opens as a tree (%s), hex/binary formats (%s), watchpoint armed (%s) stops after “pts[1].y = 40” at line %d with value 40 (%s), Set Value on a watch (%s)\n",
               okW ? " ok " : "FAIL", tree ? "✓" : "✗", hex && bin ? "✓" : "✗", armed ? "✓" : "✗", line, changed ? "✓" : "✗", setv ? "✓" : "✗");
        if (!okW) printf("       st %d rows %d wp %d hit %d val “%s” total “%s” msg “%s”\n", st, nwr, wp, hit, ws[2].value ? ws[2].value : "", ws[1].value ? ws[1].value : "", G.msg);
        fails += !okW;
        app_menu(M_STOP);
        wait_until(c_idle, 10000);
        for (int i = nw - 1; i >= 0; i--) dap_watch_remove(i);
        app_menu(M_GOTO_LINE);
        type_overlay("7");
        app_menu(M_TOGGLE_BP);
        G.dbg_line = -1;
        app_menu(M_DEBUG);
        st = wait_until(c_paused_dbg, 45000);
        wait_until(c_never, 800);
        app_menu(M_VIEW_MEMORY);
        type_overlay("pts");
        t0 = now_ms();
        while (!G.mem_len && now_ms() - t0 < 5000) wait_until(c_never, 50);
        G.show_panel = 1;
        G.panel_tab = PT_MEMORY;
        int own = 0;
        t0 = now_ms();
        while (now_ms() - t0 < 4000) {
            wait_until(c_never, 100);
            own = 0;
            for (int i = 0; i < app_mem_owners(); i++) { uint64_t oa, os; const char *on = app_mem_owner_info(i, &oa, &os); own += on && os && (!strcmp(on, "pts") ? os == 24 : !strcmp(on, "total") ? os == 4 : 0); }
            if (own == 2) break;
        }
        int pidx = -1;
        for (int i = 0; i < app_mem_owners(); i++) { uint64_t oa, os; const char *on = app_mem_owner_info(i, &oa, &os); if (on && !strcmp(on, "total")) pidx = i; }
        uint64_t ta = 0, ts = 0;
        if (pidx >= 0) app_mem_owner_info(pidx, &ta, &ts);
        G.dbg_line = -1;
        app_menu(M_STEP_OVER);
        wait_until(c_paused_dbg, 8000);
        t0 = now_ms();
        int red = 0;
        while (!red && now_ms() - t0 < 4000) { wait_until(c_never, 100); red = ta && app_mem_changed(ta); }
        G.mem_sel = G.mem_sel0 = (int64_t)G.mem_target;
        G.mem_unit = 1;
        G.mem_kind = 0;
        app_ov_open(OV_MEMSET);
        app_insert_text("2a");
        app_command("insertNewline:");
        t0 = now_ms();
        int wrote = 0;
        while (!wrote && now_ms() - t0 < 4000) { wait_until(c_never, 100); wrote = G.mem && G.mem_target >= G.mem_addr && G.mem[G.mem_target - G.mem_addr] == 0x2a; }
        uint64_t a0 = G.mem_addr;
        G.mem_sy = 0;
        app_scroll(G.r_con.x + 100, G.r_con.y + 80, 0, 1, 1);
        t0 = now_ms();
        while (G.mem_addr == a0 && now_ms() - t0 < 3000) wait_until(c_never, 50);
        int up = G.mem_addr < a0;
        int okM = st && G.mem_len > 0 && own == 2 && red && wrote && up;
        printf("[%s] memory: locals pts (24 B) and total (4 B) coloured (%s), changed bytes after a step (%s), write 0x2a in place (%s), scroll up loads more (%s)\n",
               okM ? " ok " : "FAIL", own == 2 ? "✓" : "✗", red ? "✓" : "✗", wrote ? "✓" : "✗", up ? "✓" : "✗");
        if (!okM) printf("       st %d len %lld own %d err “%s” msg “%s” target %llx addr %llx val %02x sel %llx\n", st, (long long)G.mem_len, own, G.mem_err, G.msg, (unsigned long long)G.mem_target, (unsigned long long)G.mem_addr, G.mem && G.mem_target >= G.mem_addr && G.mem_target < G.mem_addr + (uint64_t)G.mem_len ? G.mem[G.mem_target - G.mem_addr] : 0, (unsigned long long)G.mem_sel);
        fails += !okM;
        app_menu(M_STOP);
        wait_until(c_idle, 10000);
    }
    {
        snprintf(path, sizeof(path), "%s/memx.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\ntypedef struct { char tag; int id; double w; short s; } Rec;\nint gcount = 7;\n"
              "static char *mk(int n) { return malloc((size_t)n); }\nstatic int foo(Rec *r, int k) {\n    int local = k * 2;\n    r->id += local;\n    return local;\n}\n"
              "int main(void) {\n    Rec r = { 'A', 5, 2.5, 3 };\n    int arr[4] = { 1, 2, 3, 4 };\n    char *msg = mk(48);\n    strcpy(msg, \"hello heap αβ\");\n    int x = 0;\n"
              "    x = foo(&r, 3);\n    arr[1] = 42;\n    printf(\"%d %s %d %d\\n\", x, msg, arr[1], gcount);\n    free(msg);\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        Doc *d = app_doc();
        app_menu(M_GOTO_LINE);
        type_overlay("18");
        app_menu(M_TOGGLE_BP);
        G.show_panel = 1;
        G.panel_tab = PT_MEMORY;
        G.mem_unit = 1;
        G.mem_kind = 0;
        G.dbg_line = -1;
        uint64_t cmark = con_end();
        app_menu(M_DEBUG);
        int st = wait_until(c_paused_dbg, 45000);
        const MemInfo *mi = app_meminfo();
        double t0 = now_ms();
        int rv = -1;
        while (now_ms() - t0 < 8000) {
            wait_until(c_never, 100);
            rv = -1;
            for (int i = 0; i < mi->nvar; i++) if (!strcmp(mi->var[i].name, "r") && mi->var[i].size == 24) rv = i;
            if (rv >= 0 && mi->nfr && mi->nreg) break;
        }
        uint64_t ra = rv >= 0 ? mi->var[rv].addr : 0;
        int fid = -1, fw = -1;
        for (int i = 0; i < mi->nvar; i++) { if (!strcmp(mi->var[i].name, "r.id")) fid = i; if (!strcmp(mi->var[i].name, "r.w")) fw = i; }
        int layout = rv >= 0 && fid >= 0 && fw >= 0 && mi->var[fid].addr == ra + 4 && mi->var[fid].size == 4 && mi->var[fw].addr == ra + 8;
        int frames = mi->nfr >= 1 && strstr(mi->fr[0].name, "main") && mi->sp && mi->sp <= ra;
        app_mem_where(ra);
        int wstack = strstr(mi->where, "Stack") && strstr(mi->where, "main");
        char *tx = doc_text(d, 0, d->len);
        uint64_t ar = (uint64_t)(strstr(tx, "&r, 3") - tx) + 1, am = (uint64_t)(strstr(tx, "strcpy(msg") - tx) + 8;
        free(tx);
        double hx, hy;
        draw_offscreen();
        app_off_xy(d, ar, &hx, &hy);
        G.hover_visible = 0;
        app_mouse_moved(hx + 2, hy + G.lh / 2);
        t0 = now_ms();
        while (!(mi->hov.ok && mi->hov.nf >= 5 && mi->hov.f[0].size == 24) && now_ms() - t0 < 6000) wait_until(c_never, 50);
        int hov = mi->hov.ok && mi->hov.addr == ra && mi->hov.size == 24 && mi->hov.nb == 24 && mi->hov.b[0] == 'A' && mi->hov.nf >= 5 && mi->hov.f[2].addr == ra + 4 && mi->hov.f[1].size == 1;
        draw_offscreen();
        int rich = G.hover_r.w > 100 && G.hover_r.h > 100;
        if (snap) {
            char sp[PATH_MAX];
            snprintf(sp, sizeof(sp), "%.*s-hovermem.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        app_mouse(0, G.hover_r.x + 20, G.hover_r.y + 20, 1, 0);
        app_mouse(2, G.hover_r.x + 20, G.hover_r.y + 20, 1, 0);
        t0 = now_ms();
        while ((G.mem_target != ra || !G.mem) && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int opened = G.mem_target == ra && PAP_MIN(G.mem_sel, G.mem_sel0) == (int64_t)ra && PAP_MAX(G.mem_sel, G.mem_sel0) + G.mem_unit - 1 == (int64_t)ra + 23;
        app_off_xy(d, am, &hx, &hy);
        G.hover_visible = 0;
        app_mouse_moved(hx + 2, hy + G.lh / 2);
        t0 = now_ms();
        while (!(mi->hov.ok && mi->hov.npb && strstr(mi->hov.pwhere, "malloc at")) && now_ms() - t0 < 8000) wait_until(c_never, 50);
        uint64_t mp = mi->hov.ptr;
        int hp = mp && mi->hov.npb >= 5 && !memcmp(mi->hov.pb, "hello", 5) && strstr(mi->hov.pwhere, "48 bytes") && strstr(mi->hov.pwhere, "mk") && strstr(mi->hov.pwhere, "main");
        char hpw[200];
        snprintf(hpw, sizeof(hpw), "%s", mi->hov.pwhere);
        app_mem_where(mp + 3);
        t0 = now_ms();
        while (!strstr(mi->where, "malloc at") && now_ms() - t0 < 8000) wait_until(c_never, 50);
        int wheap = strstr(mi->where, "byte 3 of a 48-byte block") != NULL;
        char wh[240];
        snprintf(wh, sizeof(wh), "%s", mi->where);
        app_menu(M_VIEW_MEMORY);
        type_overlay("&gcount");
        t0 = now_ms();
        while (!G.mem_target && now_ms() - t0 < 5000) wait_until(c_never, 50);
        while (G.mem_target == ra && now_ms() - t0 < 5000) wait_until(c_never, 50);
        app_mem_where(G.mem_target);
        t0 = now_ms();
        while (!strstr(mi->where, "gcount") && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int wglob = strstr(mi->where, "Global") && strstr(mi->where, "gcount");
        app_menu(M_VIEW_MEMORY);
        type_overlay("&r");
        t0 = now_ms();
        while (G.mem_target != ra && now_ms() - t0 < 5000) wait_until(c_never, 50);
        click_hot(HOT_MEM_SNAP, 1);
        int snapd = mi->snap != NULL;
        G.dbg_line = -1;
        app_menu(M_STEP_OVER);
        wait_until(c_paused_dbg, 8000);
        t0 = now_ms();
        const MxHist *hh = NULL;
        while (now_ms() - t0 < 6000) {
            wait_until(c_never, 100);
            hh = mx_hist(ra + 4);
            if (hh && hh->step == mi->step && G.mem && ra + 4 >= G.mem_addr && G.mem[ra + 4 - G.mem_addr] == 11) break;
        }
        int hist = hh && hh->line == 18 && hh->old == 5 && hh->now == 11 && hh->single;
        int sdiff = snapd && mi->snap && G.mem && ra + 4 >= mi->snap_addr && mi->snap[ra + 4 - mi->snap_addr] == 5 && G.mem[ra + 4 - G.mem_addr] == 11;
        app_menu(M_VIEW_MEMORY);
        type_overlay("&msg");
        t0 = now_ms();
        while ((G.mem_target == ra || !G.mem) && now_ms() - t0 < 5000) wait_until(c_never, 50);
        wait_until(c_never, 300);
        uint64_t amsg = G.mem_target;
        double mx0, my0;
        mem_xy(amsg, &mx0, &my0);
        app_mouse(0, mx0, my0, 1, MOD_CMD);
        app_mouse(2, mx0, my0, 1, MOD_CMD);
        t0 = now_ms();
        while (G.mem_target != mp && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int follow = mp && G.mem_target == mp;
        click_hot(HOT_MEM_NAV, 0);
        t0 = now_ms();
        while (G.mem_target != amsg && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int back = G.mem_target == amsg;
        click_hot(HOT_MEM_NAV, 1);
        t0 = now_ms();
        while (G.mem_target != mp && now_ms() - t0 < 5000) wait_until(c_never, 50);
        wait_until(c_never, 300);
        G.mem_sel = G.mem_sel0 = (int64_t)mp;
        app_ov_open(OV_MEMFIND);
        app_insert_text("\"heap\"");
        int found = mi->nmatch >= 1 && G.mem_sel0 == (int64_t)mp + 6;
        app_command("cancelOperation:");
        app_menu(M_VIEW_MEMORY);
        type_overlay("&arr");
        t0 = now_ms();
        while (G.mem_target == mp && now_ms() - t0 < 5000) wait_until(c_never, 50);
        wait_until(c_never, 300);
        uint64_t aa = G.mem_target;
        G.mem_unit = 4;
        G.mem_kind = 2;
        mem_xy(aa + 4, &mx0, &my0);
        G.test_pick = 1;
        app_mouse(3, mx0, my0, 1, 0);
        G.test_pick = -1;
        t0 = now_ms();
        while (!(mi->nwp == 1 && mi->wp[0].id > 0) && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int wpset = mi->nwp == 1 && mi->wp[0].id > 0 && mi->wp[0].addr == aa + 4 && mi->wp[0].size == 4 && !strcmp(mi->wp[0].name, "arr[1]");
        G.dbg_line = -1;
        app_menu(M_PAUSE);
        wait_until(c_running, 3000);
        int whit = wait_until(c_paused_dbg, 15000);
        t0 = now_ms();
        while (G.mem_target != aa + 4 && now_ms() - t0 < 5000) wait_until(c_never, 50);
        t0 = now_ms();
        while (!((hh = mx_hist(aa + 4)) && hh->now == 42) && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int wl = (int)G.dbg_line + 1;
        int wpok = whit && strstr(G.msg, "Watchpoint") && strstr(G.msg, "arr[1]") && G.mem_target == aa + 4 && hh && hh->now == 42 && hh->line == 19 && !hh->single && wl >= 19 && wl <= 20;
        char wmsg[400];
        snprintf(wmsg, sizeof(wmsg), "%s · target %llx want %llx hist %d now %d line %d single %d", G.msg, (unsigned long long)G.mem_target, (unsigned long long)(aa + 4), hh != NULL, hh ? hh->now : -1, hh ? hh->line : -1, hh ? hh->single : -1);
        app_menu(M_VIEW_MEMORY);
        type_overlay("&arr");
        t0 = now_ms();
        while (G.mem_target != aa && now_ms() - t0 < 5000) wait_until(c_never, 50);
        wait_until(c_never, 300);
        G.mem_sel0 = (int64_t)aa;
        G.mem_sel = (int64_t)aa + 12;
        mem_xy(aa, &mx0, &my0);
        G.test_pick = 9;
        G.test_pick_next = 5;
        app_mouse(3, mx0, my0, 1, 0);
        G.test_pick = -1;
        int arr1 = mi->arr_kind == 1 && mi->arr_n == 4 && !strcmp(mi->arr_type, "int");
        app_menu(M_VIEW_MEMORY);
        type_overlay("&r");
        t0 = now_ms();
        while (G.mem_target != ra && now_ms() - t0 < 5000) wait_until(c_never, 50);
        wait_until(c_never, 300);
        G.mem_unit = 1;
        G.mem_kind = 0;
        G.mem_sel0 = (int64_t)ra;
        G.mem_sel = (int64_t)ra + 23;
        mem_xy(ra, &mx0, &my0);
        G.test_pick = 9;
        G.test_pick_next = 13;
        app_mouse(3, mx0, my0, 1, 0);
        G.test_pick = -1;
        t0 = now_ms();
        while (!(mi->arr_text && strstr(mi->arr_text, "tag = 'A'")) && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int arr2 = mi->arr_kind == 2 && !strcmp(mi->arr_type, "Rec") && mi->arr_text && strstr(mi->arr_text, "tag = 'A'") && strstr(mi->arr_text, "id = 11");
        draw_offscreen();
        click_hot(HOT_MEM_ARRX, 0);
        click_hot(HOT_MEM_HEAP, 1);
        t0 = now_ms();
        while ((mi->heap_busy || !mi->nblk) && now_ms() - t0 < 15000) wait_until(c_never, 100);
        int bi = -1;
        for (int i = 0; i < mi->nblk; i++) if (mi->blk[i].lo == mp && mi->blk[i].hi - mi->blk[i].lo == 48 && strstr(mi->blk[i].where, "mk")) bi = i;
        if (snap) {
            char sp[PATH_MAX];
            snprintf(sp, sizeof(sp), "%.*s-heap.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        int nblk = mi->nblk;
        char hmsg[200];
        snprintf(hmsg, sizeof(hmsg), "%s", mi->heap_msg);
        if (bi >= 0) click_hot(HOT_MEM_BLOCK, bi);
        t0 = now_ms();
        while (G.mem_target != mp && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int blk = bi >= 0 && !mi->heap && G.mem_target == mp && PAP_MAX(G.mem_sel, G.mem_sel0) - PAP_MIN(G.mem_sel, G.mem_sel0) + G.mem_unit == 48;
        G.mem_sel = G.mem_sel0 = (int64_t)mp + 6;
        app_ov_open(OV_MEMMARK);
        app_insert_text("greeting");
        app_command("insertNewline:");
        app_menu(M_VIEW_MEMORY);
        type_overlay("&r");
        t0 = now_ms();
        while (G.mem_target != ra && now_ms() - t0 < 5000) wait_until(c_never, 50);
        app_menu(M_VIEW_MEMORY);
        type_overlay("greeting");
        t0 = now_ms();
        while (!(G.mem_target == mp + 6 && G.mem && mp + 6 >= G.mem_addr && mp + 6 < G.mem_addr + (uint64_t)G.mem_len) && now_ms() - t0 < 5000) wait_until(c_never, 50);
        int mark = mi->nmark >= 1 && G.mem_target == mp + 6 && G.mem && mp + 6 >= G.mem_addr;
        G.test_pick = 5;
        click_hot(HOT_MEM_MORE, 0);
        G.test_pick = 8;
        click_hot(HOT_MEM_ADDCOL, 0);
        G.test_pick = 21;
        click_hot(HOT_MEM_ADDCOL, 0);
        G.test_pick = -1;
        int view = mi->be && G.mem_ncol == 4 && G.mem_col_size[2] == 8 && G.mem_col_kind[2] == MXK_SIGNED && G.mem_col_kind[3] == MXK_UTF8;
        int mvm = 0;
        draw_offscreen();
        for (int i = G.nhot - 1; i >= 0; i--)
            if (G.hot[i].id == HOT_MEM_COLHDR && G.hot[i].arg == 3) {
                double qx = G.hot[i].r.x + G.hot[i].r.w / 2, qy = G.hot[i].r.y + G.hot[i].r.h / 2;
                app_mouse(0, qx, qy, 1, 0);
                app_mouse(1, qx - 20, qy, 1, 0);
                app_mouse(1, G.mem_colx[0] - 4, qy, 1, 0);
                app_mouse(2, G.mem_colx[0] - 4, qy, 1, 0);
                mvm = G.mem_col_kind[0] == MXK_UTF8 && G.mem_col_kind[3] == MXK_SIGNED;
                break;
            }
        draw_offscreen();
        for (int i = G.nhot - 1; i >= 0; i--)
            if (G.hot[i].id == HOT_MEM_COLHDR && G.hot[i].arg == 0) {
                double qx = G.hot[i].r.x + G.hot[i].r.w / 2, qy = G.hot[i].r.y + G.hot[i].r.h / 2, ex = G.mem_colx[3] + G.mem_colw[3] + 20;
                app_mouse(0, qx, qy, 1, 0);
                app_mouse(1, qx + 20, qy, 1, 0);
                app_mouse(1, ex, qy, 1, 0);
                app_mouse(2, ex, qy, 1, 0);
                mvm &= G.mem_col_kind[3] == MXK_UTF8 && G.mem_col_kind[2] == MXK_SIGNED;
                break;
            }
        if (!mvm) printf("       memory column move failed: kinds %d %d %d %d\n", G.mem_col_kind[0], G.mem_col_kind[1], G.mem_col_kind[2], G.mem_col_kind[3]);
        view &= mvm;
        G.mem_kind = 0;
        G.mem_unit = 1;
        G.mem_sel = G.mem_sel0 = (int64_t)mp;
        G.mem_hover = (int64_t)mp + 13;
        mem_xy(mp + 13, &G.mem_hx, &G.mem_hy);
        draw_offscreen();
        if (snap) {
            char sp[PATH_MAX];
            snprintf(sp, sizeof(sp), "%.*s-memx.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        G.mem_hover = -1;
        G.test_pick = 4;
        click_hot(HOT_MEM_MORE, 0);
        G.test_pick = 27;
        click_hot(HOT_MEM_COLHDR, 3);
        click_hot(HOT_MEM_COLHDR, 2);
        G.test_pick = -1;
        view &= G.mem_ncol == 2 && !mi->be;
        G.mem_kind = 0;
        G.mem_unit = 1;
        size_t cn;
        char *cout = con_copy_from(cmark, &cn);
        int quiet = !strstr(cout, "MallocStackLogging");
        app_open_path(path);
        d = app_doc();
        tx = doc_text(d, 0, d->len);
        d->cur = d->anchor = (uint64_t)(strstr(tx, "&r, 3") - tx) + 1;
        free(tx);
        G.hover_visible = 0;
        app_menu(M_DOCS);
        app_mouse_moved(G.r_text.x + 500, G.r_text.y + 400);
        app_mouse_moved(G.r_text.x + 30, G.r_text.y + 60);
        t0 = now_ms();
        while (!(G.hover_visible && strstr(G.hover_text, "r = ")) && now_ms() - t0 < 6000) {
            wait_until(c_never, 60);
            app_mouse_moved(G.r_text.x + 30 + fmod(now_ms(), 200.0), G.r_text.y + 60);
        }
        int dbgdoc = G.hover_visible && strstr(G.hover_text, "r = ") != NULL && G.hover_sticky;
        app_command("cancelOperation:");
        free(cout);
        app_menu(M_STOP);
        wait_until(c_idle, 10000);
        int okX = st && layout && frames && wstack && hov && rich && opened && hp && wheap && wglob && snapd && hist && sdiff && follow && back && found && wpset && wpok && arr1 && arr2 && blk && mark && view && quiet && dbgdoc;
        printf("[%s] memory+: struct fields r.id/r.w (%s), stack frame main + sp (%s), where = stack (%s) heap block (%s) global (%s), hover r shows 24 bytes + layout (%s) drawn (%s) click opens Memory with r selected (%s), hover msg → heap block from mk (%s)\n",
               okX ? " ok " : "FAIL", layout ? "✓" : "✗", frames ? "✓" : "✗", wstack ? "✓" : "✗", wheap ? "✓" : "✗", wglob ? "✓" : "✗", hov ? "✓" : "✗", rich ? "✓" : "✗", opened ? "✓" : "✗", hp ? "✓" : "✗");
        printf("       snapshot (%s) and history “r.id 05 → 0b by line 18” (%s %s), ⌘-click follows msg (%s) back (%s), find \"heap\" (%s), watchpoint on arr[1] (%s) stops at line %d (%s), view as int[4] (%s) as Rec (%s), malloc blocks %d (%s), bookmark (%s), big-endian + int64 and UTF-8 columns added and removed (%s), console quiet (%s), Help → Documentation on r while the mouse moves (%s)\n",
               snapd ? "✓" : "✗", hist ? "✓" : "✗", sdiff ? "✓" : "✗", follow ? "✓" : "✗", back ? "✓" : "✗", found ? "✓" : "✗", wpset ? "✓" : "✗", wl, wpok ? "✓" : "✗", arr1 ? "✓" : "✗", arr2 ? "✓" : "✗", nblk, blk ? "✓" : "✗", mark ? "✓" : "✗", view ? "✓" : "✗", quiet ? "✓" : "✗", dbgdoc ? "✓" : "✗");
        if (!okX) printf("       rv %d nvar %d nfr %d fr0 “%s” where heap “%s” pwhere “%s” hov ok %d addr %llx/%llx size %llu nb %d nf %d · msg “%s” · heap “%s” · arr “%s”\n", rv, mi->nvar, mi->nfr, mi->nfr ? mi->fr[0].name : "", wh, hpw, mi->hov.ok, (unsigned long long)mi->hov.addr, (unsigned long long)ra, (unsigned long long)mi->hov.size, mi->hov.nb, mi->hov.nf, wmsg, hmsg, mi->arr_text ? mi->arr_text : "");
        fails += !okX;
    }
    {
        snprintf(path, sizeof(path), "%s/prof.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\n#include <stdlib.h>\n#include <unistd.h>\n#include <math.h>\n"
              "static char *keep(int n) { char *p = malloc((size_t)n); p[0] = 1; return p; }\n"
              "static double heavy(int n) { double x = 0; for (long i = 0; i < 90000000L; i++) x += sqrt((double)(i % n)); return x; }\n"
              "int main(void) {\n    for (int i = 0; i < 3; i++) keep(48);\n    double s = 0;\n    for (int k = 0; k < 18; k++) s += heavy(7 + k % 6);\n    printf(\"%f\\n\", s);\n    sleep(3);\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        double t0 = now_ms();
        while (!(perf_get()->alive && !strcmp(perf_get()->name, "prof")) && now_ms() - t0 < 20000) wait_until(c_never, 50);
        wait_until(c_never, 600);
        G.prof_secs = 2;
        app_menu(M_PROFILE);
        app_menu(M_LEAKS);
        app_menu(M_VMMAP);
        const Prof *pr = prof_get();
        t0 = now_ms();
        while ((pr->busy[0] || pr->busy[1] || pr->busy[2]) && now_ms() - t0 < 30000) wait_until(c_never, 100);
        int hot = 0, hotsrc = 0;
        for (int i = 0; i < pr->nhot; i++) hot |= !strcmp(pr->hot[i].func, "heavy");
        for (int i = 0; i < pr->ntree; i++) hotsrc |= !strcmp(pr->tree[i].func, "heavy") && !strcmp(pr->tree[i].file, "prof.c");
        int lk = pr->leak_count >= 2;
        char lerr[300];
        snprintf(lerr, sizeof(lerr), "%d leaks · %s", pr->leak_count, pr->err[1]);
        int vm = pr->nreg > 5 && pr->heap_nodes > 0;
        int ctr = perf_get()->syscalls > 0 && perf_get()->csw > 0;
        G.show_panel = 1;
        G.panel_tab = PT_PERF;
        for (int v = 0; v < 4; v++) { G.perf_view = v; draw_offscreen(); }
        app_menu(M_STOP);
        wait_until(c_idle, 10000);
        app_menu(M_LEAKRUN);
        wait_until(c_running, 20000);
        wait_until(c_idle, 60000);
        wait_until(c_never, 300);
        int stack = 0;
        for (int i = 0; i < pr->nlframes; i++) stack |= !strcmp(pr->lframes[i].func, "keep") && !strcmp(pr->lframes[i].file, "prof.c") && pr->lframes[i].line == 5;
        int atexit = pr->leak_count >= 2 && pr->leak_stacks && stack;
        int okC = hot && hotsrc && lk && vm && ctr && atexit;
        printf("[%s] CPU & Memory: profiler finds “heavy” in prof.c (%s), leaks of the running program: %d (%s), memory map %d regions, %d heap blocks (%s), counters (%s), Run with Leak Check shows keep() at prof.c:5 (%s)\n",
               okC ? " ok " : "FAIL", hot && hotsrc ? "✓" : "✗", pr->leak_count, lk ? "✓" : "✗", pr->nreg, pr->heap_nodes, vm ? "✓" : "✗", ctr ? "✓" : "✗", atexit ? "✓" : "✗");
        if (!okC) printf("       sample err “%s” nhot %d ntree %d · check now “%s” · leak run “%s” · vmmap err “%s” · msg “%s”\n", pr->err[0], pr->nhot, pr->ntree, lerr, pr->err[1], pr->err[2], G.msg);
        fails += !okC;
    }
    {
        snprintf(path, sizeof(path), "%s/conv.c", dir);
        f = xfopen(path, "w");
        fputs("int x = 42;\n", f);
        fclose(f);
        app_open_path(path);
        Doc *cd = app_doc();
        cd->cur = cd->anchor = 9;
        app_menu(M_CONVERT);
        Doc *td = app_doc();
        char *t = doc_text(td, 0, td->len);
        int pre = td->tool && !strcmp(t, "42") && !strcmp(td->name, "Rosetta Toolkit");
        free(t);
        draw_offscreen();
        if (snap) {
            char sp[PATH_MAX];
            snprintf(sp, sizeof(sp), "%.*s-toolkit.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        int nbit = 0, nrow = 0, nasc = 0;
        for (int i = 0; i < G.nhot; i++) { nbit += G.hot[i].id == HOT_TOOL_BIT; nrow += G.hot[i].id == HOT_TOOL_ROW; nasc += G.hot[i].id == HOT_TOOL_ASCII; }
        int drawn = nbit == 8 && nrow >= 15 && nasc >= 64;
        click_hot(HOT_TOOL_BIT, 7);
        t = doc_text(td, 0, td->len);
        int flip = !strcmp(t, "0xAA");
        free(t);
        app_command("insertNewline:");
        app_insert_text("\"123456789\"");
        TkInput ti;
        TkRow *rr = xcalloc(400, sizeof(TkRow));
        t = doc_text(td, 0, td->len);
        tk_parse(t, &ti);
        free(t);
        int nr = tk_rows(&ti, rr, 400), ci = -1;
        for (int i = 0; i < nr; i++) if (!strcmp(rr[i].label, "CRC-32") && !strcmp(rr[i].value, "0xCBF43926")) ci = i;
        free(rr);
        G.msg[0] = 0;
        if (ci >= 0) {
            G.tool_h = 4000;
            td->sy = 0;
            draw_offscreen();
            for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_TOOL_ROW && G.hot[i].arg == ci) td->sy = PAP_MAX(0.0, G.hot[i].r.y - G.r_edit.y - 100);
            click_hot(HOT_TOOL_ROW, ci);
        }
        int crc = ci >= 0 && strstr(G.msg, "0xCBF43926") != NULL;
        G.tool_sy = 0;
        draw_offscreen();
        app_scroll(G.r_edit.x + 200, G.r_edit.y + 200, 0, -400, 1);
        app_layout();
        draw_offscreen();
        int scrolled = G.tool_sy >= 300;
        app_command("insertNewline:");
        app_insert_text("0000 0000 0001 0001");
        app_command("insertNewline:");
        t = doc_text(td, 0, td->len);
        tk_parse(t, &ti);
        free(t);
        int bin = ti.kind == TKK_NUMBER && ti.u == 17 && ti.nbits == 16 && strstr(ti.how, "binary") != NULL;
        draw_offscreen();
        G.tool_sy = PAP_MAX(0.0, G.tool_h - G.r_edit.h + 40);
        click_hot(HOT_TOOL_ASCII, 65);
        t = doc_text(td, 0, td->len);
        int asc = !strcmp(t, "65") && !doc_modified(td);
        free(t);
        app_open_path(path);
        cd = app_doc();
        G.test_pick = 0;
        draw_offscreen();
        app_mouse(3, G.r_text.x + 9.5 * G.cw, G.r_text.y + G.lh * 0.5 - cd->sy, 1, 0);
        G.test_pick = -1;
        t = doc_text(cd, 0, cd->len);
        int menu = strstr(t, "int x = 0x2A;") != NULL;
        free(t);
        char sum[200];
        int hov = conv_summary("0b101", sum, sizeof(sum)) && strstr(sum, "= 5 = 0x5") != NULL;
        int okC = pre && drawn && flip && crc && asc && menu && hov && scrolled && bin;
        printf("[%s] Rosetta Toolkit: ⌃⌘X opens it on 42 (%s), bits/rows/ASCII drawn %d/%d/%d (%s), click bit 7 → 0xAA (%s), \"123456789\" → CRC-32 0xCBF43926 copied (%s), click 'A' → 65, never unsaved (%s), right-click 42 → 0x2A in code (%s), hover summary (%s), page scrolls (%s), \"0000 0000 0001 0001\" = 17 binary 16-bit (%s)\n",
               okC ? " ok " : "FAIL", pre ? "✓" : "✗", nbit, nrow, nasc, drawn ? "✓" : "✗", flip ? "✓" : "✗", crc ? "✓" : "✗", asc ? "✓" : "✗", menu ? "✓" : "✗", hov ? "✓" : "✗", scrolled ? "✓" : "✗", bin ? "✓" : "✗");
        if (!okC) printf("       ci %d msg “%s”\n", ci, G.msg);
        fails += !okC;
    }
    {
        char ex[1200], d1[400];
        int ne = flags_explain("-Wall -O2 -Iinclude -lm -Wno-unused", ex, sizeof(ex));
        int d = flag_doc("-Wno-unused-parameter", d1, sizeof(d1)) && strstr(d1, "off") != NULL;
        int fl = ne == 5 && strstr(ex, "-Wall — turns on") && strstr(ex, "-Iinclude — adds include") && d;
        app_menu(M_FLAGS);
        Doc *md = app_doc();
        app_tool_set("sanitize=address");
        const int *rr;
        int rtot = 0, rn = app_ref_rows(3, "sanitize=address", &rr, &rtot);
        char rnm[96] = "", rgp[64], rsg[240], rdd[400];
        if (rn) app_ref_get(3, rr[0], rnm, rgp, rsg, rdd);
        int man1 = md->tool == 3 && !strcmp(md->name, "Compiler Flags") && rtot > 100 && !strcmp(rnm, "-fsanitize=address");
        char *mt;
        app_menu(M_MANUAL);
        md = app_doc();
        mt = doc_text(md, 0, md->len);
        int man3 = !strcmp(md->name, APP_NAME " Manual") && strstr(mt, "Rosetta Toolkit") && strstr(mt, "KEYBOARD SHORTCUTS");
        free(mt);
        snprintf(path, sizeof(path), "%s/Makefile", dir);
        f = xfopen(path, "w");
        fputs("CFLAGS = -Wall -Wshadow -O2\n", f);
        fclose(f);
        app_open_path(path);
        md = app_doc();
        md->cur = md->anchor = 18;
        G.hover_visible = 0;
        app_menu(M_DOCS);
        int hv = G.hover_visible && strstr(G.hover_text, "-Wshadow") && strstr(G.hover_text, "hides");
        snprintf(path, sizeof(path), "%s/kw.c", dir);
        f = xfopen(path, "w");
        fputs("static volatile int flag;\nstatic int helper(int a) { return a; }\nint main(void) { return helper(flag); }\n", f);
        fclose(f);
        app_open_path(path);
        md = app_doc();
        md->cur = md->anchor = 9;
        G.hover_visible = 0;
        app_menu(M_DOCS);
        int kwd = G.hover_visible && strstr(G.hover_text, "behind the compiler") != NULL;
        app_mouse_moved(G.r_text.x + 400, G.r_text.y + 300);
        app_mouse_moved(G.r_text.x + 10, G.r_text.y + 10);
        int sticky = G.hover_visible;
        app_command("cancelOperation:");
        int gone = !G.hover_visible;
        mt = doc_text(md, 0, md->len);
        md->cur = md->anchor = (uint64_t)(strstr(mt, "helper(flag)") - mt) + 2;
        free(mt);
        app_menu(M_DOCS);
        int sym = G.hover_visible && strstr(G.hover_text, "line 2") && strstr(G.hover_text, "static int helper(int a)");
        char symt[300];
        snprintf(symt, sizeof(symt), "%s", G.hover_text);
        app_command("cancelOperation:");
        int okF = fl && man1 && man3 && hv && kwd && sticky && gone && sym;
        printf("[%s] flags & docs: 5 flags explained (%s), Compiler Flags page (%s), Help → Manual (%s), ⌃⌘H on -Wshadow in a Makefile (%s), on volatile (%s) stays while the mouse moves (%s) and Esc closes it (%s), on your own function → its definition (%s)\n",
               okF ? " ok " : "FAIL", fl ? "✓" : "✗", man1 ? "✓" : "✗", man3 ? "✓" : "✗", hv ? "✓" : "✗", kwd ? "✓" : "✗", sticky ? "✓" : "✗", gone ? "✓" : "✗", sym ? "✓" : "✗");
        if (!sym) printf("       symbol tip: %s\n", symt);
        if (!okF) printf("       ex: %s\n       hover: %s\n", ex, G.hover_text);
        fails += !okF;
    }
    {
        snprintf(path, sizeof(path), "%s/std.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\nint main(void) {\n    printf(\"PAPY=%d STD=%ld\\n\", PAPY, (long)__STDC_VERSION__);\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        app_menu(M_RUNCFG);
        int was = G.cfg_sel;
        click_hot(HOT_CFG, 300);
        snprintf(G.cfg_list[G.cfg_sel].std, sizeof(G.cfg_list[0].std), "c99");
        click_hot(HOT_CFG, 107);
        app_command("deleteToBeginningOfLine:");
        app_insert_text("-DPAPY=7 -Wshadow");
        G.test_pick = 1;
        click_hot(HOT_CFG, 330);
        int addw = G.cfg_field == 7 && strstr(G.ov_text, "-Wshadow -Wall") != NULL;
        click_hot(HOT_CFG, 330);
        G.test_pick = -1;
        int remw = !strstr(G.ov_text, "-Wall") && !strcmp(G.ov_text, "-DPAPY=7 -Wshadow");
        char pv[1400];
        app_cfg_preview(pv, sizeof(pv));
        int prev = strstr(pv, "-std=c99") && !strstr(pv, "gnu17") && strstr(pv, "-DPAPY=7");
        click_hot(HOT_CFG, 400);
        uint64_t mark = con_end();
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        wait_until(c_idle, 30000);
        size_t cn2;
        char *out = con_copy_from(mark, &cn2);
        int ranR = strstr(out, "PAPY=7 STD=199901") != NULL;
        free(out);
        int okR = prev && ranR && addw && remw;
        printf("[%s] run configuration: Add Flag ▾ adds -Wall (%s) and removes it (%s), C99 standard and -DPAPY=7 reach the compiler (preview %s, program prints PAPY=7 STD=199901 %s)\n", okR ? " ok " : "FAIL", addw ? "✓" : "✗", remw ? "✓" : "✗", prev ? "✓" : "✗", ranR ? "✓" : "✗");
        if (!okR) printf("       preview: %s\n", pv);
        fails += !okR;
        app_menu(M_RUNCFG);
        click_hot(HOT_CFG, 301);
        G.cfg_sel = was;
        click_hot(HOT_CFG, 400);
    }
    {
        snprintf(path, sizeof(path), "%s/bomb.c", dir);
        f = xfopen(path, "w");
        fputs("#include <unistd.h>\nint main(void) {\n    for (;;) fork();\n}\n", f);
        fclose(f);
        app_open_path(path);
        int pbefore = reap_user_procs();
        G.bomb = 0;
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        double t0 = now_ms();
        int idle = wait_until(c_idle, 20000);
        double took = now_ms() - t0;
        int after = pbefore;
        for (int k = 0; k < 40; k++) { wait_until(c_never, 50); after = reap_user_procs(); if (after <= pbefore + 3) break; }
        int okB = idle && G.bomb > 0 && strstr(G.msg, "fork bomb") && after <= pbefore + 3;
        printf("[%s] fork bomb: stopped after %d processes in %.1f s, user processes %d → %d (%s)\n", okB ? " ok " : "FAIL", G.bomb, took / 1000.0, pbefore, after, after <= pbefore + 3 ? "all gone" : "LEFTOVERS");
        if (!okB) printf("       msg “%s”\n", G.msg);
        fails += !okB;
    }
    {
        snprintf(path, sizeof(path), "%s/semi.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\nint main(void) {\n    int x = 1\n    printf(\"%d\\n\", x);\n    return 0\n}\n", f);
        fclose(f);
        app_open_path(path);
        Doc *sd = app_doc();
        uint64_t cmk = con_end();
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        wait_until(c_idle, 30000);
        size_t cn3;
        char *co = con_copy_from(cmk, &cn3);
        int hidden = !strstr(co, "fix-it:");
        free(co);
        int nfx = app_fix_count();
        G.test_pick = 1;
        draw_offscreen();
        app_mouse(3, G.r_text.x + 6 * G.cw, G.r_text.y + 2.5 * G.lh - sd->sy, 1, 0);
        G.test_pick = -1;
        char *st = doc_text(sd, 0, sd->len);
        int one = strstr(st, "int x = 1;\n") != NULL && strstr(st, "return 0\n") != NULL;
        free(st);
        G.show_panel = 1;
        G.panel_tab = PT_PROBLEMS;
        click_hot(HOT_PROB_FIXALL, 0);
        st = doc_text(sd, 0, sd->len);
        int all = strstr(st, "int x = 1;\n") != NULL && strstr(st, "return 0;\n") != NULL;
        free(st);
        char menu1[300];
        snprintf(menu1, sizeof(menu1), "%s", G.test_menu);
        int okS = hidden && nfx >= 2 && one && all;
        printf("[%s] compiler fixes: %d fixable problems, fix-it lines hidden from Output (%s), right-click the error line → Fix: Insert ‘;’ (%s), Problems → Fix All fixes the rest (%s)\n",
               okS ? " ok " : "FAIL", nfx, hidden ? "✓" : "✗", one ? "✓" : "✗", all ? "✓" : "✗");
        if (!okS) printf("       menu “%.200s” msg “%s”\n", menu1, G.msg);
        fails += !okS;
    }
    {
        snprintf(path, sizeof(path), "%s/rules.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\n#include <stdlib.h>\nint f(int n) {\n    if (n > 3) goto out;\n    n = rand();\nout:\n    return n;\n}\n", f);
        fclose(f);
        app_open_path(path);
        G.show_panel = 1;
        G.panel_tab = PT_PROBLEMS;
        G.test_pick = 4;
        click_hot(HOT_PROB_RULES, 0);
        G.test_pick = -1;
        double t0 = now_ms();
        int done = 0, total = 0;
        wait_until(c_never, 100);
        while (an_progress(&done, &total) && now_ms() - t0 < 60000) wait_until(c_never, 50);
        wait_until(c_never, 100);
        const Problem *pr;
        int np = app_problems(&pr), go = 0, rnd = 0, io = 0, nm = 0, nc = 0;
        for (int i = 0; i < np; i++) {
            if (pr[i].depth || !strstr(pr[i].path, "/rules.c") || (pr[i].src != PS_MISRA && pr[i].src != PS_CERT)) continue;
            nm += pr[i].src == PS_MISRA;
            nc += pr[i].src == PS_CERT;
            go |= strstr(pr[i].code, "MISRA 15.1") && pr[i].line == 3;
            rnd |= strstr(pr[i].code, "MSC30-C") && pr[i].line == 4;
            io |= strstr(pr[i].code, "MISRA 21.6") && pr[i].line == 0;
        }
        int okR = go && rnd && io && nm && nc && !G.rules;
        printf("[%s] MISRA / CERT: Check This File → goto is MISRA 15.1 (%s), rand() is CERT MSC30-C (%s), <stdio.h> is MISRA 21.6 (%s), %d MISRA + %d CERT problems, Analyze stays as it was (%s)\n",
               okR ? " ok " : "FAIL", go ? "✓" : "✗", rnd ? "✓" : "✗", io ? "✓" : "✗", nm, nc, !G.rules ? "✓" : "✗");
        if (!okR) for (int i = 0; i < np && i < 40; i++) printf("       s%d src%d %s:%d %s [%s]\n", pr[i].severity, pr[i].src, pr[i].path, pr[i].line + 1, pr[i].msg, pr[i].code);
        fails += !okR;
    }
    {
        snprintf(path, sizeof(path), "%s/square.c", dir);
        f = xfopen(path, "w");
        fputs("int sq(int x) {\n    return x * x;\n}\nint tw(int x) {\n    return x << 3;\n}\n", f);
        fclose(f);
        app_open_path(path);
        Doc *sd = app_doc();
        app_menu(M_ASM);
        AS_WANT = "_tw:";
        int got = wait_until(c_asm_has, 20000);
        Doc *ad = asm_find();
        int side = got && G.npane == 2 && (G.pane[0].doc == ad || G.pane[1].doc == ad) && app_doc() == sd;
#if defined(__x86_64__)
        const char *wm = "imul", *wl = "shl", *wx = "imul";
#else
        const char *wm = "        mul ", *wl = "        lsl ", *wx = "imul";
#endif
        int km = ad ? line_with(ad, wm) : -1, kl = ad ? line_with(ad, wl) : -1;
        uint32_t b1 = 0, g1 = 0, b2 = 0, g2 = 0;
        int t1 = app_line_tint(sd, 1, &b1, &g1), t2 = km >= 0 ? app_line_tint(ad, km, &b2, &g2) : 0;
        int same = t1 && t2 && b1 == b2;
        sd->cur = sd->anchor = doc_line_start(sd, 4) + 8;
        app_layout();
        int hl = kl >= 0 && app_line_tint(ad, kl, &b2, &g2) == 2 && app_line_tint(sd, 4, &b1, &g1) == 2 && app_line_tint(sd, 1, &b1, &g1) == 1;
        char *st = doc_text(sd, 0, sd->len), *sh = strstr(st, "<< 3");
        if (sh) { sd->anchor = (uint64_t)(sh - st); sd->cur = sd->anchor + 4; }
        free(st);
        app_insert_text("+ 100");
        AS_WANT = "100";
        int live = sh && wait_until(c_asm_has, 20000);
        ad = asm_find();
        int ap = ad && G.pane[1].doc == ad ? 1 : 0;
        G.test_pick = 7;
        draw_offscreen();
        app_mouse(3, G.pane[ap].r.x + G.pane[ap].r.w / 2, G.pane[ap].r.y + 3.5 * G.lh, 1, 0);
        G.test_pick = -1;
        AS_WANT = wx;
        int x86 = wait_until(c_asm_has, 20000) && strstr(G.test_menu, "Intel (x86-64)");
        ad = asm_find();
        int ki = ad ? line_with(ad, wx) : -1;
        if (ad && app_doc() == ad && ki >= 0) { ad->cur = ad->anchor = doc_line_start(ad, (uint64_t)ki) + 9; app_menu(M_DOCS); }
        int doc = ki >= 0 && strstr(G.hover_text, "multiply") != NULL;
        app_menu(M_FOCUS_OTHER);
        sd->cur = sd->anchor = sd->len;
        app_insert_text("int bad(");
        AS_WANT = "The compiler stopped";
        int err = wait_until(c_asm_has, 20000);
        int okM = got && side && same && hl && live && x86 && doc && err;
        printf("[%s] assembly: Show Assembly opens beside square.c (%s), x * x and its instruction share a colour (%s), the cursor line lights up its instructions (%s), edits recompile (%s), right-click → x86-64 (%s), ⌃⌘H on imul (%s), errors shown (%s)\n",
               okM ? " ok " : "FAIL", side ? "✓" : "✗", same ? "✓" : "✗", hl ? "✓" : "✗", live ? "✓" : "✗", x86 ? "✓" : "✗", doc ? "✓" : "✗", err ? "✓" : "✗");
        if (!okM && ad) { char *t = doc_text(ad, 0, ad->len); printf("       km %d kl %d ki %d t %d/%d menu “%.160s” hover “%.80s” msg “%s”\n%s\n", km, kl, ki, t1, t2, G.test_menu, G.hover_text, G.msg, t); free(t); }
        fails += !okM;
        sd->saved_gen = sd->gen;
        for (int i = 0; ad && i < G.ndocs; i++) if (G.docs[i] == ad) { hot_close_tab_for_test(i); break; }
        if (G.npane > 1) app_menu(M_SPLIT);
    }
    {
        app_menu(M_CONVERT);
        app_tool_set("1234");
        Doc *td = app_doc();
        G.tool_sy = 0;
        draw_offscreen();
        G.focus = FOCUS_EDITOR;
        app_insert_text("7");
        app_insert_text("5");
        char *tt = doc_text(td, 0, td->len);
        int mid = !strcmp(tt, "75") && G.ov == OV_FIND;
        free(tt);
        app_command("insertNewline:");
        int sel = G.ov == OV_NONE && td->len == 2;
        click_hot(HOT_REF_CLEAR, 0);
        int rep = td->len == 0;
        app_tool_set("0x34");
        draw_offscreen();
        int hk = -1;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_COLW && G.hot[i].arg == TB_TOOL * 8) hk = i;
        double w0 = G.colcur[TB_TOOL][0], w1 = 0, w2 = 0;
        int cur = 0;
        if (hk >= 0) {
            PRect er = G.hot[hk].r;
            double ex = er.x + er.w / 2, ey = er.y + er.h / 2;
            cur = app_cursor_at(ex, ey) == 2;
            app_mouse(0, ex, ey, 1, 0);
            app_mouse(1, ex + 60, ey, 1, 0);
            app_mouse(2, ex + 60, ey, 1, 0);
            draw_offscreen();
            w1 = G.colcur[TB_TOOL][0];
            for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_COLW && G.hot[i].arg == TB_TOOL * 8) hk = i;
            er = G.hot[hk].r;
            app_mouse(0, er.x + er.w / 2, ey, 2, 0);
            app_mouse(2, er.x + er.w / 2, ey, 2, 0);
            draw_offscreen();
            w2 = G.colcur[TB_TOOL][0];
        }
        int drag = hk >= 0 && fabs(w1 - w0 - 60) < 1, fit = w2 > 60 && w2 < w1;
        draw_offscreen();
        int hv = -1, mv = 0, rs = 0;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_COLHDR && G.hot[i].arg == TB_TOOL * 8 + 1) hv = i;
        if (hv >= 0) {
            PRect hr = G.hot[hv].r;
            double hx = hr.x + hr.w / 2, hy = hr.y + hr.h / 2, to = G.colb[TB_TOOL][0] + 5;
            app_mouse(0, hx, hy, 1, 0);
            app_mouse(1, hx - 30, hy, 1, 0);
            app_mouse(1, to, hy, 1, 0);
            int mark = G.colm_to == 0;
            app_mouse(2, to, hy, 1, 0);
            draw_offscreen();
            mv = mark && G.colordn[TB_TOOL] == 3 && G.colshow[TB_TOOL][0] == 1 && G.colshow[TB_TOOL][1] == 0 && G.colb[TB_TOOL][0] < G.colb[TB_TOOL][1];
            for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_COLHDR && G.hot[i].arg == TB_TOOL * 8 + 1) hv = i;
            G.test_pick = 0;
            app_mouse(3, G.hot[hv].r.x + 10, hy, 1, 0);
            G.test_pick = -1;
            draw_offscreen();
            rs = G.colordn[TB_TOOL] == 0 && G.colshow[TB_TOOL][0] == 0 && G.colw[TB_TOOL][0] == 0;
        }
        app_tool_set("de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef de ad be ef");
        G.colw[TB_TOOL][1] = 0;
        draw_offscreen();
        int ti = -1;
        for (int i = 0; i < G.ntrunc; i++) if (!strncmp(draw_trunc_text(i), "11011110 10101101", 17)) ti = i;
        int tip = 0;
        if (ti >= 0) {
            PRect tr = G.trunc[ti].r;
            app_mouse_moved(tr.x + tr.w - 20, tr.y + tr.h / 2);
            double t0 = now_ms();
            while (!G.tip_on && now_ms() - t0 < 3000) wait_until(c_never, 50);
            tip = G.tip_on && strlen(G.tip_text) > 150 && !strncmp(G.tip_text, "11011110", 8);
            draw_offscreen();
        }
        G.tool_sy = 1000000;
        draw_offscreen();
        G.tool_sy = PAP_MAX(0.0, G.tool_h - G.r_edit.h + 40);
        draw_offscreen();
        int ascii = 1;
        for (int i = 0; i < G.ntrunc; i++) if (strstr(draw_trunc_text(i), "Transmission")) ascii = 0;
        double ay0 = -1, ay96 = -2;
        for (int i = 0; i < G.nhot; i++) {
            if (G.hot[i].id == HOT_TOOL_ASCII && G.hot[i].arg == 0) ay0 = G.hot[i].r.y;
            if (G.hot[i].id == HOT_TOOL_ASCII && G.hot[i].arg == 96) ay96 = G.hot[i].r.y;
        }
        ascii &= ay0 == ay96;
        int okT = mid && sel && rep && drag && cur && fit && mv && rs && tip && ascii;
        printf("[%s] columns & cursor: typing on the Toolkit opens the find window and sets the value (%s), Return closes it (%s), ✕ Clear empties it, resize cursor (%s), drag a column edge +60 px (%s), double-click fits it (%s · %.0f → %.0f → %.0f), drag VALUE before NAME (%s), right-click → Reset Columns (%s), cut-off text shows in full on hover (%s), ASCII names never cut (%s)\n",
               okT ? " ok " : "FAIL", mid ? "✓" : "✗", sel ? "✓" : "✗", cur ? "✓" : "✗", drag ? "✓" : "✗", fit ? "✓" : "✗", w0, w1, w2, mv ? "✓" : "✗", rs ? "✓" : "✗", tip ? "✓" : "✗", ascii ? "✓" : "✗");
        if (!okT) printf("       hk %d ti %d ntrunc %d tip “%.60s” anchor %llu cur %llu\n", hk, ti, G.ntrunc, G.tip_text, (unsigned long long)td->anchor, (unsigned long long)td->cur);
        fails += !okT;
        G.colw[TB_TOOL][0] = 0;
    }
    {
        char p1[PATH_MAX], p2[PATH_MAX];
        snprintf(p1, sizeof(p1), "%s/pane1.c", dir);
        snprintf(p2, sizeof(p2), "%s/pane2.c", dir);
        f = xfopen(p1, "w");
        fputs("int one;\n", f);
        fclose(f);
        f = xfopen(p2, "w");
        for (int i = 0; i < 40; i++) fprintf(f, "int v%d;\n", i);
        fclose(f);
        app_open_path(p1);
        app_open_path(p2);
        Doc *d2 = app_doc();
        if (G.npane > 1) app_menu(M_SPLIT);
        app_menu(M_SPLIT);
        int two = G.npane == 2;
        draw_offscreen();
        click_hot(HOT_PANE_CLOSE, 0);
        int other = G.npane == 1 && G.pane[0].doc == d2;
        app_menu(M_SPLIT);
        app_open_path(p1);
        draw_offscreen();
        click_hot(HOT_PANE_CLOSE, G.fpane);
        int focused = G.npane == 1 && G.pane[0].doc == d2 && app_doc() == d2;
        app_menu(M_GOTO_LINE);
        app_insert_text("3");
        app_command("insertNewline:");
        app_menu(M_TOGGLE_BP);
        G.gutter_set = 0;
        draw_offscreen();
        double aw = G.gutter_w, gy = G.r_gutter.y + 30;
        app_mouse(0, G.r_gutter.x + G.r_gutter.w + 1, gy, 1, 0);
        app_mouse(1, G.r_gutter.x + 4, gy, 1, 0);
        app_mouse(2, G.r_gutter.x + 4, gy, 1, 0);
        draw_offscreen();
        double nw = G.gutter_w;
        app_mouse(0, G.r_gutter.x + G.r_gutter.w + 1, gy, 2, 0);
        app_mouse(2, G.r_gutter.x + G.r_gutter.w + 1, gy, 2, 0);
        draw_offscreen();
        int gut = nw < aw - 25 && nw > 2 * G.cw && fabs(G.gutter_w - aw) < 1;
        app_menu(M_TOGGLE_BP);
        int okP = two && other && focused && gut;
        printf("[%s] split & gutter: ✕ closes the other pane (%s) and the focused one (%s), line numbers shrink %.0f → %.0f px and double-click restores them (%s)\n",
               okP ? " ok " : "FAIL", other ? "✓" : "✗", focused ? "✓" : "✗", aw, nw, gut ? "✓" : "✗");
        if (!okP) printf("       npane %d two %d\n", G.npane, two);
        fails += !okP;
    }
    {
        app_menu(M_REF_C);
        Doc *rd = app_doc();
        app_tool_set("strcpy");
        draw_offscreen();
        const int *rr;
        int rtot = 0, rn = app_ref_rows(2, "strcpy", &rr, &rtot);
        char rnm[96] = "", rgp[64] = "", rsg[240], rdd[400];
        if (rn) app_ref_get(2, rr[0], rnm, rgp, rsg, rdd);
        int cref = rd->tool == 2 && rtot > 500 && !strcmp(rnm, "strcpy") && !strcmp(rgp, "<string.h>");
        if (rn) click_hot(HOT_REF_ROW, rr[0]);
        int man = !strcmp(app_doc()->name, "strcpy(3)") || strstr(G.msg, "No manual page") != NULL;
        snprintf(path, sizeof(path), "%s/qfix.c", dir);
        f = xfopen(path, "w");
        fputs("#include <stdio.h>\nint main(void) {\n    char buf[8];\n    strcpy(buf, \"hi\");\n    printf(\"%s\\n\", buf);\n    return 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        Doc *qd = app_doc();
        app_menu(M_RUN);
        wait_until(c_running, 20000);
        wait_until(c_idle, 30000);
        qd->cur = qd->anchor = 0;
        qd->sy = 0;
        draw_offscreen();
        int pill = 0;
        for (int i = 0; i < G.nhot; i++) pill |= G.hot[i].id == HOT_QF_PILL && G.hot[i].arg == 3;
        if (pill) click_hot(HOT_QF_PILL, 3);
        int inc = -1, snp = -1;
        for (int i = 0; i < G.qf_n; i++) {
            if (!strcmp(G.qf_row[i].title, "Add #include <string.h>")) inc = i;
            if (strstr(G.qf_row[i].title, "snprintf(buf, sizeof(buf)")) snp = i;
        }
        int pop = G.qf_open && G.qf_nmsg >= 1 && inc >= 0 && snp >= 0;
        draw_offscreen();
        if (inc >= 0) click_hot(HOT_QF_ROW, inc);
        char *qt = doc_text(qd, 0, qd->len);
        int inc_ok = strstr(qt, "#include <stdio.h>\n#include <string.h>\n") != NULL && !G.qf_open;
        free(qt);
        qd->cur = qd->anchor = doc_line_start(qd, 4) + 6;
        app_menu(M_QUICKFIX);
        snp = -1;
        for (int i = 0; i < G.qf_n; i++) if (strstr(G.qf_row[i].title, "snprintf(buf, sizeof(buf)")) snp = i;
        if (snp >= 0) { G.qf_sel = snp; app_command("insertNewline:"); }
        qt = doc_text(qd, 0, qd->len);
        int key_ok = strstr(qt, "snprintf(buf, sizeof(buf), \"%s\", \"hi\");") != NULL;
        free(qt);
        app_menu(M_FIND);
        app_command("deleteToBeginningOfLine:");
        app_insert_text("buf");
        uint64_t fa = 0, fb = 0;
        int f1 = app_find_hl(qd, &fa, &fb) == 2 && fb - fa == 3 && qd->anchor == fa;
        app_command("cancelOperation:");
        int f2 = app_find_hl(qd, &fa, &fb) == 2;
        qd->cur = qd->anchor = 0;
        int f3 = app_find_hl(qd, &fa, &fb) == 0;
        G.show_panel = 1;
        G.panel_tab = PT_CONSOLE;
        draw_offscreen();
        int gp = -1;
        for (int i = 0; i < PT_COUNT; i++) if (G.tab_order[i] == PT_GIT) gp = i;
        G.test_pick = 2 + gp;
        click_hot_right(HOT_PANEL_TAB, PT_GIT);
        G.test_pick = -1;
        draw_offscreen();
        int gitvis = 0;
        for (int i = 0; i < G.nhot; i++) gitvis |= G.hot[i].id == HOT_PANEL_TAB && G.hot[i].arg == PT_GIT;
        int hid = (G.tab_hide >> PT_GIT & 1) && !gitvis;
        G.test_pick = 2 + gp;
        click_hot_right(HOT_PANEL_TAB, PT_CONSOLE);
        G.test_pick = -1;
        draw_offscreen();
        for (int i = 0; i < G.nhot; i++) gitvis |= G.hot[i].id == HOT_PANEL_TAB && G.hot[i].arg == PT_GIT;
        hid &= gitvis && !G.tab_hide;
        double cfx = -1, arr = 1e9;
        for (int i = 0; i < G.nhot; i++) {
            if (G.hot[i].id == HOT_CFGSEL) cfx = G.hot[i].r.x;
            if (G.hot[i].id == HOT_TOGGLE_PANEL) arr = G.hot[i].r.x + G.hot[i].r.w;
        }
        int bar = cfx >= G.r_tabs.x + G.r_tabs.w && arr <= G.w - 12;
        int okQ = cref && man && pill && pop && inc_ok && key_ok && f1 && f2 && f3 && hid && bar;
        printf("[%s] help & fixes: C Library search finds strcpy in <string.h> (%s) and opens its manual (%s), error pill on the line (%s) opens fixes (%s), Add #include <string.h> (%s), ⌥↩ → snprintf (%s), find highlight while searching (%s) after Esc (%s) gone after moving (%s), hide/show the Git tab (%s), toolbar and ▲ clear of tabs and the corner (%s)\n",
               okQ ? " ok " : "FAIL", cref ? "✓" : "✗", man ? "✓" : "✗", pill ? "✓" : "✗", pop ? "✓" : "✗", inc_ok ? "✓" : "✗", key_ok ? "✓" : "✗", f1 ? "✓" : "✗", f2 ? "✓" : "✗", f3 ? "✓" : "✗", hid ? "✓" : "✗", bar ? "✓" : "✗");
        if (!okQ) {
            printf("       rn %d tot %d name “%s” grp “%s” doc “%s” msg “%s” qf %d/%d menu “%.200s” cfx %.0f tabs %.0f arr %.0f w %.0f\n", rn, rtot, rnm, rgp, app_doc()->name, G.msg, G.qf_n, G.qf_nmsg, G.test_menu, cfx, G.r_tabs.x + G.r_tabs.w, arr, G.w);
            for (int i = 0; i < G.qf_n; i++) printf("       row %d [%d] %s\n", i, G.qf_row[i].kind, G.qf_row[i].title);
        }
        fails += !okQ;
        qd->saved_gen = qd->gen;
    }
    {
        app_menu(M_REF_RULES);
        Doc *rd = app_doc();
        app_tool_set("15.1");
        const int *rr;
        int rtot = 0, rn = app_ref_rows(4, "15.1", &rr, &rtot);
        char rnm[96] = "", rgp[64] = "", rsg[240] = "", rdd[400] = "";
        if (rn) app_ref_get(4, rr[0], rnm, rgp, rsg, rdd);
        int rules = rd->tool == 4 && rtot >= 90 && strstr(rnm, "MISRA 15.1") && strstr(rdd, "goto");
        if (rn) click_hot(HOT_REF_ROW, rr[0]);
        char *pg = app_doc() ? doc_text(app_doc(), 0, app_doc()->len) : NULL;
        int filt = pg && !strcmp(app_doc()->name, "MISRA 15.1") && strstr(pg, "WHY IT MATTERS") && strstr(pg, "BREAKS THE RULE") && strstr(pg, "goto fail");
        free(pg);
        int frows = 0, ftot0 = 0;
        app_menu(M_FLAGS);
        app_tool_set("-Wshadow");
        frows = app_ref_rows(3, "-Wshadow", &rr, &ftot0);
        if (frows) click_hot(HOT_REF_ROW, rr[0]);
        pg = app_doc() ? doc_text(app_doc(), 0, app_doc()->len) : NULL;
        int fpage = pg && strstr(pg, "WHAT IT DOES") && strstr(pg, "MISRA 5.3") && strstr(pg, "-Wno-shadow");
        free(pg);
        filt &= fpage;
        G.show_panel = 0;
        app_menu(M_FLAGS);
        double t0 = now_ms();
        while (app_flags_loading() && now_ms() - t0 < 10000) wait_until(c_never, 30);
        int ftot = 0;
        app_ref_rows(3, "", &rr, &ftot);
        char cc[PATH_MAX];
        int flags = !tool_resolve("clang", cc, sizeof(cc)) || ftot > 1000;
        app_tool_set("");
        G.tool_sy = 0;
        draw_offscreen();
        double h12 = G.tool_h, w12 = ui_text_width(FONT_ZSMALL, "WHAT IT DOES");
        app_menu(M_FONT_BIGGER);
        app_menu(M_FONT_BIGGER);
        app_menu(M_FONT_BIGGER);
        draw_offscreen();
        double h15 = G.tool_h, w15 = ui_text_width(FONT_ZSMALL, "WHAT IT DOES");
        app_menu(M_FONT_RESET);
        int zoom = h15 > h12 * 1.15 && w15 > w12 * 1.15;
        snprintf(path, sizeof(path), "%s/findme.c", dir);
        f = xfopen(path, "w");
        fputs("int alpha;\nint beta = alpha + alpha;\nint gamma = alpha;\n", f);
        fclose(f);
        app_open_path(path);
        Doc *fd = app_doc();
        fd->cur = fd->anchor = 0;
        app_menu(M_FIND);
        app_command("deleteToBeginningOfLine:");
        app_insert_text("alpha");
        char st[64];
        app_find_status(st, sizeof(st));
        int cnt = G.find_tot == 4 && G.find_idx == 1 && !strcmp(st, "1 of 4 matches");
        app_command("selectAll:");
        int all = G.ov_all;
        app_insert_text("beta");
        int repl = !strcmp(G.ov_text, "beta") && !G.ov_all && G.find_tot == 1;
        draw_offscreen();
        double ox = G.r_ov.x, oy = G.r_ov.y;
        app_mouse(0, G.r_ov.x + G.r_ov.w - 20, G.r_ov.y + G.r_ov.h - 8, 1, 0);
        app_mouse(1, G.r_ov.x + G.r_ov.w + 60, G.r_ov.y + G.r_ov.h + 40, 1, 0);
        app_mouse(2, G.r_ov.x + G.r_ov.w + 60, G.r_ov.y + G.r_ov.h + 40, 1, 0);
        draw_offscreen();
        int moved = G.ov && fabs(G.r_ov.x - ox - 80) < 1 && fabs(G.r_ov.y - oy - 48) < 1;
        app_command("cancelOperation:");
        G.ov_dx = G.ov_dy = 0;
        int okH = rules && filt && flags && zoom && cnt && all && repl && moved;
        printf("[%s] references & find: MISRA/CERT page in Help finds 15.1 → goto (%s), a click opens the rule’s page and a flag’s page (%s), Compiler Flags has every clang flag (%s, %d), Help pages grow with zoom (%s), ⌘F says 1 of 4 matches (%s), ⌘A selects the search text (%s) and typing replaces it (%s), the find window drags (%s)\n",
               okH ? " ok " : "FAIL", rules ? "✓" : "✗", filt ? "✓" : "✗", flags ? "✓" : "✗", ftot, zoom ? "✓" : "✗", cnt ? "✓" : "✗", all ? "✓" : "✗", repl ? "✓" : "✗", moved ? "✓" : "✗");
        if (!okH) printf("       rn %d tot %d “%s” “%s” filter “%s” h %.0f→%.0f w %.1f→%.1f find %d/%d “%s” ov “%s” r_ov %.0f,%.0f → %.0f,%.0f\n", rn, rtot, rnm, rdd, G.prob_filter, h12, h15, w12, w15, G.find_idx, G.find_tot, st, G.ov_text, ox, oy, G.r_ov.x, G.r_ov.y);
        fails += !okH;
    }
    {
        app_menu(M_REF_C);
        app_tool_set("");
        G.tool_sy = 0;
        G.show_panel = 0;
        draw_offscreen();
        int si = -1;
        for (int i = 0; i < G.nsb; i++) if (G.sb[i].v == &G.tool_sy) si = i;
        double vmax = si >= 0 ? G.sb[si].vmax : 0, mid = 0;
        if (si >= 0) {
            PRect tr = G.sb[si].tr;
            app_mouse(0, tr.x + 5, tr.y + 8, 1, 0);
            app_mouse(1, tr.x + 5, tr.y + tr.h / 2 + 8, 1, 0);
            app_mouse(2, tr.x + 5, tr.y + tr.h / 2 + 8, 1, 0);
            mid = G.tool_sy;
        }
        int page = si >= 0 && vmax > 1000 && mid > vmax * 0.4 && mid < vmax * 0.6 && G.drag == DRAG_NONE;
        draw_offscreen();
        app_mouse(0, G.r_edit.x + G.r_edit.w - 5, G.r_edit.y + G.r_edit.h - 4, 1, 0);
        app_mouse(2, G.r_edit.x + G.r_edit.w - 5, G.r_edit.y + G.r_edit.h - 4, 1, 0);
        int jump = G.tool_sy > vmax * 0.9;
        int arrow = app_cursor_at(G.r_edit.x + G.r_edit.w - 5, G.r_edit.y + 40) == 0;
        app_menu(M_SETTINGS);
        draw_offscreen();
        int ovs = 0;
        for (int i = 0; i < G.nsb; i++) ovs |= G.sb[i].v == &G.ov_sy;
        app_command("cancelOperation:");
        G.tool_sy = 0;
        snprintf(G.prob_filter, sizeof(G.prob_filter), "CERT STR31-C");
        G.show_panel = 1;
        G.panel_tab = PT_PROBLEMS;
        draw_offscreen();
        RuleRow rr;
        int nclr = 0;
        for (int i = 0; i < G.nhot; i++) nclr += G.hot[i].id == HOT_PROB_CLEAR;
        int expl = rules_find(G.prob_filter, &rr) && strstr(rr.what, "strcpy") && nclr == 2;
        click_hot(HOT_PROB_CLEAR, 0);
        int clr = !G.prob_filter[0];
        G.prob_hide[1] = G.prob_hide[2] = G.prob_hide[3] = 0;
        click_hot(HOT_PROB_SEV, 3);
        int only = G.prob_hide[1] && G.prob_hide[2] && !G.prob_hide[3];
        click_hot(HOT_PROB_SEV, 3);
        only &= !G.prob_hide[1] && !G.prob_hide[2] && !G.prob_hide[3];
        clr &= only;
        app_menu(M_REF_RULES);
        G.focus = FOCUS_EDITOR;
        app_insert_text("g");
        app_insert_text("o");
        app_insert_text("t");
        int typed = G.ov == OV_FIND, ty1 = typed;
        app_command("insertNewline:");
        const int *rrw;
        int rtw = 0, rnw = app_ref_rows(4, "got", &rrw, &rtw);
        char st2[64];
        ref_status(app_doc(), st2, sizeof(st2));
        typed &= G.ov == OV_NONE && rnw > 0 && rnw < rtw && strstr(st2, " of ") != NULL;
        int ty2 = typed;
        app_command("cancelOperation:");
        typed &= app_doc()->len == 0;
        int ty3 = typed;
        RuleHit rh[8];
        const char *src17 = "int f(void) {\n    malloc(4);\n    (void)malloc(4);\n    char *p = malloc(4);\n    return p != 0;\n}\n";
        int n17 = rules_scan(src17, strlen(src17), RU_MISRA, rh, 8), k17 = 0;
        for (int i = 0; i < n17; i++) k17 += !strcmp(rh[i].code, "MISRA 17.7") && rh[i].line == 2;
        int m17 = 0;
        for (int i = 0; i < n17; i++) m17 += !strcmp(rh[i].code, "MISRA 17.7");
        typed &= k17 == 1 && m17 == 1;
        G.show_panel = 0;
        int okS = page && jump && arrow && ovs && expl && clr && typed;
        printf("[%s] scroll bars: C Library thumb drags to the middle (%s), a click below it jumps (%s), arrow cursor over it (%s), Settings list has one (%s), empty rule filter explains the rule (%s) and ✕ clears it (%s), a severity button shows only that kind, again shows all; typing on a Help page finds, Esc shows all; malloc(4); breaks MISRA 17.7 (%s)\n",
               okS ? " ok " : "FAIL", page ? "✓" : "✗", jump ? "✓" : "✗", arrow ? "✓" : "✗", ovs ? "✓" : "✗", expl ? "✓" : "✗", clr ? "✓" : "✗", typed ? "✓" : "✗");
        if (!okS) {
            printf("       typed %d %d %d n17 %d k17 %d m17 %d rnw %d/%d st “%s” only %d\n", ty1, ty2, ty3, n17, k17, m17, rnw, rtw, st2, only);
            printf("       si %d vmax %.0f mid %.0f sy %.0f nsb %d nclr %d filter “%s” tool %d h %.0f edit %.0fx%.0f npane %d win %.0fx%.0f\n", si, vmax, mid, G.tool_sy, G.nsb, nclr, G.prob_filter, app_doc() ? app_doc()->tool : -1, G.tool_h, G.r_edit.w, G.r_edit.h, G.npane, G.w, G.h);
            for (int i = 0; i < G.nsb; i++) printf("       sb %d tr %.0f,%.0f %.0fx%.0f vmax %.0f owner %d\n", i, G.sb[i].tr.x, G.sb[i].tr.y, G.sb[i].tr.w, G.sb[i].tr.h, G.sb[i].vmax, G.sb[i].owner);
        }
        fails += !okS;
    }
    {
        snprintf(path, sizeof(path), "%s/lines.c", dir);
        f = xfopen(path, "w");
        fputs("int a;\nint b;\nint c;\n", f);
        fclose(f);
        app_open_path(path);
        Doc *ld = app_doc();
        ld->cur = ld->anchor = doc_line_start(ld, 2);
        app_menu(M_LINE_UP);
        char *t = doc_text(ld, 0, ld->len);
        int mv = !strcmp(t, "int a;\nint c;\nint b;\n") && doc_line_of(ld, ld->cur) == 1;
        free(t);
        app_menu(M_LINE_DOWN);
        t = doc_text(ld, 0, ld->len);
        mv &= !strcmp(t, "int a;\nint b;\nint c;\n");
        free(t);
        ld->cur = ld->anchor = 0;
        app_menu(M_DUP_LINE);
        t = doc_text(ld, 0, ld->len);
        int dup = !strcmp(t, "int a;\nint a;\nint b;\nint c;\n") && doc_line_of(ld, ld->cur) == 1;
        free(t);
        app_menu(M_DEL_LINE);
        t = doc_text(ld, 0, ld->len);
        dup &= !strcmp(t, "int a;\nint b;\nint c;\n");
        free(t);
        app_menu(M_UNDO);
        app_menu(M_UNDO);
        snprintf(path, sizeof(path), "%s/knr.c", dir);
        f = xfopen(path, "w");
        fputs("int f(int x){\nif(x){return 1;}\nreturn 0;\n}\n", f);
        fclose(f);
        app_open_path(path);
        Doc *kd = app_doc();
        char cfp[PATH_MAX];
        int fmt = 1, hascf = tool_resolve("clang-format", cfp, sizeof(cfp));
        if (hascf) {
            app_menu(M_FORMAT);
            t = doc_text(kd, 0, kd->len);
            fmt = strstr(t, "int f(int x)\n{\n    if (x)\n    {\n        return 1;\n    }") != NULL;
            free(t);
        }
        kd->cur = kd->anchor = kd->len;
        app_command("insertNewline:");
        type_chars("struct P");
        app_command("insertNewline:");
        type_chars("{");
        app_command("insertNewline:");
        t = doc_text(kd, 0, kd->len);
        int allman = strstr(t, "struct P\n{\n    \n};") != NULL;
        free(t);
        app_menu(M_CLOSE_TAB);
        int closed = app_doc() != kd;
        app_menu(M_REOPEN);
        int reo = closed && app_doc() && app_doc()->path && strstr(app_doc()->path, "knr.c");
        const char *ns = "#define SQ(x) ((x) * (x))\nint **pp;\nvoid (*fp)(int);\nint g(void) {\n    while (1) { }\n    for (;;) { }\n    int a = 1;\n    a++;\n    a++;\n    a++;\n    a++;\n    return a;\n}\n";
        RuleHit rh[32];
        int nn = rules_scan(ns, strlen(ns), RU_NASA, rh, 32), seen[11] = { 0 };
        for (int i = 0; i < nn; i++) { const char *q = strstr(rh[i].code, "NASA "); if (q) seen[PAP_CLAMP(atoi(q + 5), 0, 10)]++; }
        int nasa = seen[2] == 2 && seen[5] == 1 && seen[8] == 1 && seen[9] == 2 && rules_scan(ns, strlen(ns), RU_MISRA, rh, 32) == 0;
        snprintf(path, sizeof(path), "%s/refs.c", dir);
        f = xfopen(path, "w");
        fputs("static int rq_helper(int v) { return v + 1; }\nint rq_one(void) { return rq_helper(1); }\nint rq_two(void) { return rq_helper(2) + rq_one(); }\n", f);
        fclose(f);
        app_open_path(path);
        Doc *rf = app_doc();
        rf->cur = rf->anchor = 13;
        app_menu(M_FIND_REFS);
        int nrefs = G.ov == OV_REFS ? G.ov_nres : -1;
        app_command("cancelOperation:");
        app_menu(M_CALLERS);
        int ncall = G.ov == OV_REFS ? G.ov_nres : -1;
        app_command("insertNewline:");
        int went = app_doc() == rf && doc_line_of(rf, rf->cur) >= 1;
        int refs = nrefs == 3 && ncall == 2 && went;
        int okE = mv && dup && fmt && allman && reo && nasa && refs;
        printf("[%s] editing: move line up/down (%s), duplicate and delete line (%s), Format Code to Allman with clang-format (%s), struct + { + Enter adds }; (%s), Reopen Closed Tab (%s), NASA rules 2 5 8 9 (%s), references 3 and callers 2 by name (%s)\n",
               okE ? " ok " : "FAIL", mv ? "✓" : "✗", dup ? "✓" : "✗", hascf ? (fmt ? "✓" : "✗") : "no clang-format", allman ? "✓" : "✗", reo ? "✓" : "✗", nasa ? "✓" : "✗", refs ? "✓" : "✗");
        if (!okE) printf("       nasa 2:%d 4:%d 5:%d 8:%d 9:%d · refs %d callers %d went %d\n", seen[2], seen[4], seen[5], seen[8], seen[9], nrefs, ncall, went);
        fails += !okE;
        G.ov = OV_NONE;
    }
    if (system("git --version >/dev/null 2>&1") == 0) {
        char gr[PATH_MAX], gb[PATH_MAX], g2[PATH_MAX], cmd[PATH_MAX * 6], rgr[PATH_MAX], ap[PATH_MAX];
        snprintf(gr, sizeof(gr), "%s/gitrepo", dir);
        snprintf(gb, sizeof(gb), "%s/gitremote.git", dir);
        snprintf(g2, sizeof(g2), "%s/gitother", dir);
        snprintf(ap, sizeof(ap), "%s/a.c", gr);
        snprintf(cmd, sizeof(cmd),
                 "rm -rf '%s' '%s' '%s' && git init -q --bare -b main '%s' && git init -q -b main '%s' && cd '%s' && "
                 "git config user.name 'Rosetta Test' && git config user.email test@example.invalid && git config commit.gpgsign false && "
                 "printf 'int a(void) { return 1; }\\n' > a.c && git add a.c && git commit -qm First && git remote add origin '%s' && git push -q -u origin main 2>/dev/null",
                 gr, gb, g2, gb, gr, gr, gb);
        int setup = system(cmd) == 0 && realpath(gr, rgr) != NULL;
        app_open_path(gr);
        if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
        app_open_path(ap);
        G.show_panel = 0;
        app_menu(M_GIT_SHOW);
        double t0 = now_ms();
        while (strcmp(git_info()->root, rgr) && now_ms() - t0 < 15000) wait_until(c_never, 20);
        wait_until(c_git, 10000);
        const GitInfo *gi = git_info();
        int ok1 = setup && gi->repo && !strcmp(gi->branch, "main") && gi->nlog == 1 && !strcmp(gi->upstream, "origin/main") && G.show_panel && G.panel_tab == PT_GIT;
        f = xfopen(ap, "w");
        fputs("int a(void) { return 2; }\n", f);
        fclose(f);
        snprintf(path, sizeof(path), "%s/b.c", gr);
        f = xfopen(path, "w");
        fputs("int b(void) { return 3; }\n", f);
        fclose(f);
        git_sync();
        int nfa = gi->nfiles;
        const int *fi;
        const char *st;
        int nst, rb = -1, gn = app_git_rows(&fi, &st, &nst);
        for (int i = 0; i < gn; i++) if (!strcmp(gi->files[fi[i]].path, "b.c")) rb = i;
        GW_GEN = gi->gen;
        click_hot(HOT_GIT_CHECK, rb);
        wait_until(c_gitgen, 20000);
        int staged = 0;
        for (int i = 0; i < gi->nfiles; i++) staged += !strcmp(gi->files[i].path, "b.c") && gi->files[i].x == 'A';
        GW_GEN = gi->gen;
        app_menu(M_GIT_COMMIT);
        int ovc = G.ov == OV_GITCOMMIT;
        app_insert_text("Add b");
        git_commit_go(0);
        wait_until(c_gitgen, 20000);
        int com = gi->nlog == 2 && gi->ahead == 1 && gi->nfiles == 1 && gi->files[0].y == 'M' && !gi->err;
        GW_GEN = gi->gen;
        G.test_alert = 1;
        click_hot(HOT_GIT_BTN, 2);
        wait_until(c_gitgen, 20000);
        G.test_alert = 0;
        snprintf(cmd, sizeof(cmd), "git --git-dir='%s' rev-list --count main", gb);
        FILE *pp = popen(cmd, "r");
        int rc = 0;
        if (pp) { if (fscanf(pp, "%d", &rc) != 1) rc = 0; pclose(pp); }
        int pushed = gi->ahead == 0 && !gi->err && rc == 2;
        {
            Doc *ad = app_doc();
            int top = 0, root = 1;
            for (int i = 0; i < gi->nlog; i++) { if (!strcmp(gi->log[i].subject, "Add b")) top = i; if (!strcmp(gi->log[i].subject, "First")) root = i; }
            click_hot(HOT_GIT_COMMIT, root);
            const CommitView *cv = commit_view();
            int list = cv->on && cv->n == 1 && !strcmp(cv->f[0].path, "a.c") && cv->f[0].x == 'A';
            click_hot(HOT_GIT_CFILE, 0);
            const DiffView *dv = diff_view();
            int now = app_doc()->tool == 5 && dv->commit == 1 && dv->nh == 1 && !dv->t[0].nl && dv->t[1].nl == 1 && strstr(dv->t[1].t, "int a(void)") && dv->edit[1] && !dv->edit[0];
            click_hot(HOT_DIFF, -4);
            int then = dv->commit == 2 && dv->nh == 1 && strstr(dv->t[1].t, "return 1") && !dv->edit[1];
            click_hot(HOT_GIT_COMMIT, top);
            list &= cv->n == 1 && !strcmp(cv->f[0].path, "b.c");
            click_hot(HOT_GIT_CFILE, -1);
            list &= !cv->on;
            const GitMark *gm = NULL;
            snprintf(path, sizeof(path), "%s/never.c", rgr);
            f = xfopen(path, "w");
            fputs("int n;\nint m;\n", f);
            fclose(f);
            app_open_path(path);
            for (double t1 = now_ms(); now_ms() - t1 < 5000 && git_marks(path, &gm) != 2;) wait_until(c_never, 10);
            int fresh = git_marks(path, &gm) == 2;
            unlink(path);
            hot_close_tab_for_test(G.cur);
            for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->tool == 5) { hot_close_tab_for_test(i); break; }
            for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == ad) app_open_path(ad->path);
            git_sync();
            int okC = list && now && then && fresh;
            printf("[%s] git compare: a commit lists its files (%s), a file shows before ↔ now (%s) and before ↔ that commit (%s), a file never committed is marked whole (%s)\n",
                   okC ? " ok " : "FAIL", list ? "✓" : "✗", now ? "✓" : "✗", then ? "✓" : "✗", fresh ? "✓" : "✗");
            if (!okC) printf("       nh %d nl %d/%d commit %d msg “%s”\n", dv->nh, dv->t[0].nl, dv->t[1].nl, dv->commit, G.msg);
            fails += !okC;
        }
        int okA = ok1 && nfa == 2 && rb >= 0 && staged && ovc && com && pushed;
        printf("[%s] git: repo, branch and upstream read (%s), stage with the checkbox (%s), commit from the overlay (%s), push to a local bare remote (%s, remote has %d commits)\n",
               okA ? " ok " : "FAIL", ok1 ? "✓" : "✗", staged ? "✓" : "✗", com ? "✓" : "✗", pushed ? "✓" : "✗", rc);
        if (!okA) printf("       root %s branch “%s” up “%s” nlog %d nfiles %d ahead %d rb %d result “%s”\n", gi->root, gi->branch, gi->upstream, gi->nlog, gi->nfiles, gi->ahead, rb, gi->result);
        fails += !okA;
        snprintf(cmd, sizeof(cmd),
                 "git clone -q '%s' '%s' 2>/dev/null && cd '%s' && git config user.name 'Other Person' && git config user.email other@example.invalid && "
                 "git config commit.gpgsign false && printf 'int c(void) { return 4; }\\n' > c.c && git add c.c && git commit -qm 'Add c' && git push -q 2>/dev/null",
                 gb, g2, g2);
        int other = system(cmd) == 0;
        GW_GEN = gi->gen;
        app_menu(M_GIT_COMMIT);
        app_insert_text("Change a");
        git_commit_go(0);
        wait_until(c_gitgen, 20000);
        int comall = gi->nfiles == 0 && gi->ahead == 1;
        GW_GEN = gi->gen;
        G.test_alert = 1;
        click_hot(HOT_GIT_BTN, 2);
        wait_until(c_gitgen, 20000);
        G.test_alert = 0;
        int rejected = gi->err && gi->result[0];
        char rej[200];
        snprintf(rej, sizeof(rej), "%s", gi->result);
        GW_GEN = gi->gen;
        click_hot(HOT_GIT_BTN, 3);
        wait_until(c_gitgen, 20000);
        int behind = gi->behind == 1;
        GW_GEN = gi->gen;
        click_hot(HOT_GIT_BTN, 1);
        wait_until(c_gitgen, 20000);
        snprintf(path, sizeof(path), "%s/c.c", gr);
        int pulled = gi->behind == 0 && gi->ahead == 2 && access(path, F_OK) == 0 && !gi->err;
        int mline = 0;
        for (int i = 0; i < gi->nlog; i++)
            for (int s = 0; s < gi->log[i].nseg; s++) mline |= strchr(gi->log[i].par, ' ') && gi->log[i].seg[s].k == 2 && gi->log[i].seg[s].b != gi->log[i].col;
        GW_GEN = gi->gen;
        G.test_alert = 1;
        app_menu(M_GIT_PUSH);
        wait_until(c_gitgen, 20000);
        G.test_alert = 0;
        int pushed2 = gi->ahead == 0 && !gi->err;
        int okB = other && comall && rejected && behind && pulled && mline && pushed2;
        printf("[%s] git: commit with nothing staged takes every change (%s), rejected push is reported “%s” (%s), fetch sees 1 behind (%s), pull merges (%s), graph draws the merge line (%s), push again (%s)\n",
               okB ? " ok " : "FAIL", comall ? "✓" : "✗", rej, rejected ? "✓" : "✗", behind ? "✓" : "✗", pulled ? "✓" : "✗", mline ? "✓" : "✗", pushed2 ? "✓" : "✗");
        if (!okB) printf("       other %d nlog %d nfiles %d ahead %d behind %d err %d result “%s”\n", other, gi->nlog, gi->nfiles, gi->ahead, gi->behind, gi->err, gi->result);
        fails += !okB;
        f = xfopen(ap, "w");
        fputs("int a(void) { return 99; }\n", f);
        fclose(f);
        git_sync();
        gn = app_git_rows(&fi, &st, &nst);
        int ra = -1;
        for (int i = 0; i < gn; i++) if (!strcmp(gi->files[fi[i]].path, "a.c")) ra = i;
        draw_offscreen();
        double hx = -1, hy = -1;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_GIT_FILE && G.hot[i].arg == ra) { hx = G.hot[i].r.x + 20; hy = G.hot[i].r.y + 5; }
        G.test_pick = 4;
        G.test_alert = 1;
        GW_GEN = gi->gen;
        app_mouse(3, hx, hy, 1, 0);
        int menu_ok = strstr(G.test_menu, "|Rollback…|") != NULL;
        wait_until(c_gitgen, 20000);
        G.test_pick = -1;
        G.test_alert = 0;
        f = xfopen(ap, "r");
        char back[128] = "";
        if (!fgets(back, sizeof(back), f)) back[0] = 0;
        fclose(f);
        Doc *ad = app_doc();
        char *at = ad ? doc_text(ad, 0, ad->len) : xstrdup("");
        int disc = ra >= 0 && menu_ok && gi->nfiles == 0 && !strcmp(back, "int a(void) { return 2; }\n");
        int reloaded = ad && ad->path && !strcmp(ad->path, ap) && !strcmp(at, back);
        free(at);
        GW_GEN = gi->gen;
        app_menu(M_GIT_BRANCH);
        app_insert_text("feature x");
        app_command("insertNewline:");
        wait_until(c_gitgen, 20000);
        int nb = !strcmp(gi->branch, "feature-x");
        G.test_menu[0] = 0;
        G.test_pick = -1;
        click_hot(HOT_GIT_BTN, 0);
        G.test_pick = menu_at(">main", "Checkout");
        GW_GEN = gi->gen;
        click_hot(HOT_GIT_BTN, 0);
        wait_until(c_gitgen, 20000);
        G.test_pick = -1;
        int sw = !strcmp(gi->branch, "main") && strstr(G.test_menu, "✓ feature-x") != NULL;
        f = xfopen(ap, "w");
        fputs("int a(void) { return 7; }\n", f);
        fclose(f);
        git_sync();
        GW_GEN = gi->gen;
        app_menu(M_GIT_STASH);
        app_command("insertNewline:");
        wait_until(c_gitgen, 20000);
        int stashed = gi->nfiles == 0 && gi->nstash == 1;
        GW_GEN = gi->gen;
        app_menu(M_GIT_POP);
        wait_until(c_gitgen, 20000);
        int popped = gi->nfiles == 1 && gi->nstash == 0;
        G.show_panel = 1;
        G.panel_tab = PT_GIT;
        click_hot(HOT_GIT_TOGGLE, 0);
        int hid = !G.show_panel;
        G.panel_tab = PT_CONSOLE;
        G.show_panel = 1;
        click_hot(HOT_GIT_TOGGLE, 0);
        int shown = G.show_panel && G.panel_tab == PT_GIT;
        int okC = disc && reloaded && nb && sw && stashed && popped && hid && shown;
        printf("[%s] git: discard from the right-click menu (%s) reloads the open file (%s), new branch “feature x” → feature-x (%s), switch from the branch menu (%s), stash (%s) and pop (%s), status-bar icon hides (%s) and shows the Git tab (%s)\n",
               okC ? " ok " : "FAIL", disc ? "✓" : "✗", reloaded ? "✓" : "✗", nb ? "✓" : "✗", sw ? "✓" : "✗", stashed ? "✓" : "✗", popped ? "✓" : "✗", hid ? "✓" : "✗", shown ? "✓" : "✗");
        if (!okC) printf("       ra %d menu “%s” back “%s” branch “%s” nfiles %d nstash %d result “%s”\n", ra, G.test_menu, back, gi->branch, gi->nfiles, gi->nstash, gi->result);
        fails += !okC;
        int c0 = gi->commits, colored = git_path_col("a.c", 0) == 0x2565c7 && git_path_col("b.c", 0) == 0;
        app_open_path(ap);
        Doc *rd = app_doc();
        int rolled = git_rollback_lines(rd, 0);
        char *rt = doc_text(rd, 0, rd->len);
        rolled = rolled && !strcmp(rt, "int a(void) { return 2; }\n");
        free(rt);
        app_menu(M_UNDO);
        compare_head("a.c");
        int sdiff = app_doc() && app_doc()->tool == 5 && diff_view()->nh == 1;
        app_menu(M_CLOSE_TAB);
        G.git_nomsg = 1;
        GW_GEN = gi->gen;
        click_hot(HOT_GIT_BTN, 14);
        wait_until(c_gitgen, 20000);
        int hr = git_head_row(), nl0 = gi->nlog;
        int nomsg = gi->commits == c0 + 1 && hr >= 0 && !gi->log[hr].subject[0] && gi->nfiles == 0 && !gi->err;
        G.git_nomsg = 0;
        click_hot(HOT_GIT_BTN, 16);
        int amon = G.git_amend == 1 && !G.git_msg[0];
        click_hot(HOT_GIT_BTN, 5);
        app_insert_text("Seven");
        app_command("insertNewline:");
        app_command("insertNewline:");
        app_insert_text("Body");
        int typed = G.ov == OV_GITCOMMIT && !strcmp(G.git_msg, "Seven\n\nBody");
        GW_GEN = gi->gen;
        git_commit_go(0);
        wait_until(c_gitgen, 20000);
        hr = git_head_row();
        int amended = gi->nlog == nl0 && hr >= 0 && !strcmp(gi->log[hr].subject, "Seven") && !G.git_amend && !G.git_msg[0] && G.ov != OV_GITCOMMIT;
        click_hot(HOT_GIT_BTN, 16);
        int loaded = !strcmp(G.git_msg, "Seven\n\nBody");
        click_hot(HOT_GIT_BTN, 16);
        G.git_msg[0] = 0;
        G.test_pick = -1;
        click_hot_right(HOT_GIT_COMMIT, hr);
        G.test_pick = menu_at(NULL, "Undo Commit");
        GW_GEN = gi->gen;
        click_hot_right(HOT_GIT_COMMIT, hr);
        wait_until(c_gitgen, 20000);
        G.test_pick = -1;
        int undone = gi->nlog == nl0 - 1 && !strcmp(G.git_msg, "Seven\n\nBody") && gi->nfiles == 1 && gi->files[0].x == 'M';
        GW_GEN = gi->gen;
        click_hot(HOT_GIT_BTN, 14);
        wait_until(c_gitgen, 20000);
        int recommit = gi->nlog == nl0 && !G.git_msg[0] && gi->ahead == 1;
        G.git_ref[0] = 0;
        git_ask(GQ_TAG, NULL);
        app_insert_text("v 1");
        GW_GEN = gi->gen;
        app_command("insertNewline:");
        wait_until(c_gitgen, 20000);
        hr = git_head_row();
        int tagged = hr >= 0 && strstr(gi->log[hr].refs, "tag: v-1") != NULL;
        G.test_alert = 1;
        GW_GEN = gi->gen;
        app_menu(M_GIT_PUSH);
        wait_until(c_gitgen, 20000);
        G.test_alert = 0;
        int pushed3 = gi->ahead == 0 && !gi->err;
        f = xfopen(ap, "w");
        fputs("int a(void) { return 8; }\n", f);
        fclose(f);
        git_sync();
        GW_GEN = gi->gen;
        app_menu(M_GIT_STASH);
        app_insert_text("wip eight");
        app_command("insertNewline:");
        wait_until(c_gitgen, 20000);
        int st1 = gi->nstash == 1 && strstr(gi->stash[0], "wip eight") && gi->nfiles == 0;
        G.test_pick = -1;
        app_menu(M_GIT_UNSTASH);
        G.test_pick = menu_at(NULL, "Apply");
        GW_GEN = gi->gen;
        app_menu(M_GIT_UNSTASH);
        wait_until(c_gitgen, 20000);
        int applied = gi->nstash == 1 && gi->nfiles == 1;
        G.test_pick = -1;
        app_menu(M_GIT_UNSTASH);
        G.test_pick = menu_at(NULL, "Drop…");
        G.test_alert = 1;
        GW_GEN = gi->gen;
        app_menu(M_GIT_UNSTASH);
        wait_until(c_gitgen, 20000);
        G.test_alert = 0;
        G.test_pick = -1;
        int dropped = gi->nstash == 0;
        app_open_path(ap);
        Doc *bd = app_doc();
        app_menu(M_GIT_BLAME);
        draw_offscreen();
        const char *b0 = git_blame_line(bd, 0);
        int blamed = G.r_blame.w > 0 && b0 && !strncmp(b0, "Not committed", 13);
        app_menu(M_GIT_BLAME);
        draw_offscreen();
        blamed = blamed && G.r_blame.w == 0;
        snprintf(G.git_q, sizeof(G.git_q), "Seven");
        draw_offscreen();
        int nq = 0;
        for (int i = 0; i < G.nhot; i++) nq += G.hot[i].id == HOT_GIT_COMMIT;
        G.git_q[0] = 0;
        int filt = nq == 1;
        git_filter(NULL, "b.c");
        double t1 = now_ms();
        while ((strcmp(gi->fpath, "b.c") || gi->busy) && now_ms() - t1 < 15000) wait_until(c_never, 20);
        int hist = gi->nlog == 1 && !strcmp(gi->log[0].subject, "Add b");
        click_hot(HOT_GIT_BTN, 13);
        t1 = now_ms();
        while ((gi->fpath[0] || gi->busy) && now_ms() - t1 < 15000) wait_until(c_never, 20);
        int unf = gi->nlog > 3;
        G.test_pick = -1;
        click_hot(HOT_GIT_BTN, 0);
        G.test_pick = menu_at(">feature-x", "Rename…");
        click_hot(HOT_GIT_BTN, 0);
        G.test_pick = -1;
        int askr = G.ov == OV_GITASK && !strcmp(G.ov_text, "feature-x");
        app_insert_text("feature y");
        GW_GEN = gi->gen;
        app_command("insertNewline:");
        wait_until(c_gitgen, 20000);
        int renamed = 0;
        for (int i = 0; i < gi->nbr; i++) renamed |= !strcmp(gi->br[i].name, "feature-y");
        int okD = colored && rolled && sdiff && nomsg && amon && typed && amended && loaded && undone && recommit && tagged && pushed3 && st1 && applied && dropped && blamed && filt && hist && unf && askr && renamed;
        printf("[%s] git like CLion: explorer colours (%s), Rollback Lines (%s), Show Diff (%s), commit with No message (%s), Amend loads and rewrites the message (%s%s%s%s), "
               "Undo Commit puts the message back (%s), recommit (%s), New Tag (%s), Push… (%s), stash with a message, Apply, Drop (%s%s%s), Annotate (%s), filter (%s), file history (%s, cleared %s), Rename Branch (%s%s)\n",
               okD ? " ok " : "FAIL", colored ? "✓" : "✗", rolled ? "✓" : "✗", sdiff ? "✓" : "✗", nomsg ? "✓" : "✗", amon ? "✓" : "✗", typed ? "✓" : "✗", amended ? "✓" : "✗", loaded ? "✓" : "✗",
               undone ? "✓" : "✗", recommit ? "✓" : "✗", tagged ? "✓" : "✗", pushed3 ? "✓" : "✗", st1 ? "✓" : "✗", applied ? "✓" : "✗", dropped ? "✓" : "✗", blamed ? "✓" : "✗", filt ? "✓" : "✗",
               hist ? "✓" : "✗", unf ? "✓" : "✗", askr ? "✓" : "✗", renamed ? "✓" : "✗");
        if (!okD) printf("       commits %d/%d nlog %d/%d msg “%s” nfiles %d nstash %d ahead %d nq %d fpath “%s” result “%s”\n", gi->commits, c0, gi->nlog, nl0, G.git_msg, gi->nfiles, gi->nstash, gi->ahead, nq, gi->fpath, gi->result);
        fails += !okD;
        if (snap) {
            char sp[PATH_MAX];
            snprintf(sp, sizeof(sp), "%.*s-git.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sp);
        }
        snprintf(cmd, sizeof(cmd), "cd '%s' && git checkout -q -- . && git switch -q -c side && printf 'int s(void) { return 3; }\\n' > s.c && git add s.c && git commit -qm Side && git switch -q main", gr);
        int bset = system(cmd) == 0;
        git_sync();
        click_hot(HOT_GIT_BRANCH, br_idx("side"));
        double t2 = now_ms();
        while ((strcmp(gi->fbranch, "side") || gi->busy) && now_ms() - t2 < 15000) wait_until(c_never, 20);
        int bclick = G.r_git_br.w > 0 && gi->nlog > 0 && !strcmp(gi->log[0].subject, "Side");
        click_hot(HOT_GIT_BRANCH, br_idx("side"));
        t2 = now_ms();
        while ((gi->fbranch[0] || gi->busy) && now_ms() - t2 < 15000) wait_until(c_never, 20);
        bclick = bclick && !gi->fbranch[0];
        G.test_pick = -1;
        click_hot_right(HOT_GIT_BRANCH, br_idx("side"));
        int bmenu = menu_at(NULL, "Checkout") >= 0 && menu_at(NULL, "Checkout and Rebase onto ‘main’") >= 0 && menu_at(NULL, "Merge ‘side’ into ‘main’") >= 0 &&
                    menu_at(">Reset Current Branch to Here", "Hard — throw away every change…") >= 0 && menu_at(NULL, "Publish Branch") >= 0 && menu_at(NULL, "Delete…") >= 0;
        int bcmp = br_pick("side", NULL, "Compare with ‘main’", 0);
        t2 = now_ms();
        while ((strcmp(gi->fbranch, "main...side") || gi->busy) && now_ms() - t2 < 15000) wait_until(c_never, 20);
        const CommitView *cv = commit_view();
        bcmp = bcmp && cv->on && cv->n == 1 && cv->f[0].x == 'A' && !strcmp(cv->f[0].path, "s.c") && !strcmp(gi->fbranch, "main...side") && gi->nlog == 1;
        char sc[PATH_MAX];
        if (snap) {
            snprintf(sc, sizeof(sc), "%.*s-branches.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sc);
        }
        commit_file(0);
        bcmp = bcmp && app_doc() && app_doc()->tool == 5 && diff_view()->nh == 1;
        app_menu(M_CLOSE_TAB);
        int bwt = br_pick("side", NULL, "Show Diff with Working Tree", 0) && cv->on && cv->n == 1 && cv->f[0].x == 'D';
        commit_close();
        git_filter("", NULL);
        int bpub = br_pick("side", NULL, "Publish Branch", 0);
        wait_until(c_gitgen, 20000);
        bpub = bpub && br_idx("origin/side") >= 0 && !strcmp(gi->br[br_idx("side")].urem, "origin");
        int bmerge = br_pick("side", NULL, "Merge ‘side’ into ‘main’", 0);
        wait_until(c_gitgen, 20000);
        bmerge = bmerge && !strcmp(gi->log[git_head_row()].subject, "Side");
        int breset = br_pick("origin/main", ">Reset Current Branch to Here", "Hard — throw away every change…", 1);
        wait_until(c_gitgen, 20000);
        snprintf(sc, sizeof(sc), "%s/s.c", gr);
        breset = breset && strcmp(gi->log[git_head_row()].subject, "Side") && access(sc, F_OK) != 0 && gi->ahead == 0;
        int bdel = br_pick("side", NULL, "Delete…", 1);
        wait_until(c_gitgen, 20000);
        int brdel = bdel && br_idx("side") < 0 && br_pick("origin/side", NULL, "Delete…", 1);
        wait_until(c_gitgen, 20000);
        brdel = brdel && br_idx("origin/side") < 0;
        int okBr = bset && bclick && bmenu && bcmp && bwt && bpub && bmerge && breset && brdel;
        printf("[%s] git branches like CLion: Branches column click filters the log and clears (%s), right-click menu (%s), Compare with (%s), Diff with Working Tree (%s), Publish Branch (%s), Merge (%s), Hard Reset to a branch (%s), Delete local and remote (%s)\n",
               okBr ? " ok " : "FAIL", bclick ? "✓" : "✗", bmenu ? "✓" : "✗", bcmp ? "✓" : "✗", bwt ? "✓" : "✗", bpub ? "✓" : "✗", bmerge ? "✓" : "✗", breset ? "✓" : "✗", brdel ? "✓" : "✗");
        if (!okBr) printf("       setup %d menu “%s” fbranch “%s” nlog %d cv %d/%d result “%s”\n", bset, G.test_menu, gi->fbranch, gi->nlog, cv->on, cv->n, gi->result);
        fails += !okBr;
        G.show_panel = 1;
        G.panel_tab = PT_GIT;
        draw_offscreen();
        PRect lr = { 0 }, rr = { 0 };
        int xfound = xsel_find("Local", &lr) && xsel_find("Remote", &rr), xone = 0, xmulti = 0, xclick = 0;
        if (xfound) {
            double ly = lr.y + lr.h / 2, ry = rr.y + rr.h / 2;
            app_mouse(0, lr.x + 1, ly, 1, 0);
            app_mouse(1, lr.x + lr.w + 20, ly, 1, 0);
            app_mouse(2, lr.x + lr.w + 20, ly, 1, 0);
            app_menu(M_COPY);
            size_t cn = 0;
            char *cb = plat_clipboard_get(&cn);
            xone = cb && !strcmp(cb, "Local");
            free(cb);
            app_mouse(0, lr.x + 1, ly, 1, 0);
            app_mouse(1, rr.x + rr.w + 5, ry, 1, 0);
            app_mouse(2, rr.x + rr.w + 5, ry, 1, 0);
            if (snap) {
                snprintf(sc, sizeof(sc), "%.*s-select.png", (int)(strlen(snap) - 4), snap);
                snapshot_to(sc);
            }
            app_menu(M_COPY);
            cb = plat_clipboard_get(&cn);
            xmulti = cb && !strncmp(cb, "Local\n", 6) && strstr(cb, "\nmain\n") && strstr(cb, "\nRemote");
            if (!xmulti) printf("       copied “%s”\n", cb ? cb : "");
            free(cb);
            app_mouse(0, lr.x + 1, ly, 1, 0);
            app_mouse(2, lr.x + 1, ly, 1, 0);
            xclick = !xsel_active();
        }
        int okX = xfound && xone && xmulti && xclick;
        printf("[%s] select any text with the mouse: drag over a label copies it (%s), drag across lines copies them in order (%s), a plain click selects nothing (%s)\n",
               okX ? " ok " : "FAIL", xone ? "✓" : "✗", xmulti ? "✓" : "✗", xclick ? "✓" : "✗");
        fails += !okX;
        snprintf(cmd, sizeof(cmd), "cd '%s' && git switch -q -c incoming && mkdir -p u && printf 'same\\n' > u/s.txt && git add u && git commit -qm Incoming && "
                 "git switch -q -c incoming2 && printf 'theirs\\n' > d2.txt && git add d2.txt && git commit -qm Incoming2 && git switch -q main && "
                 "mkdir -p u && printf 'same\\n' > u/s.txt && git worktree add -q '%s/wtree' -b wtb", gr, dir);
        int mset = system(cmd) == 0;
        git_sync();
        int msame = br_pick("incoming", NULL, "Merge ‘incoming’ into ‘main’", 0);
        double t3 = now_ms();
        while ((gi->busy || git_head_row() < 0 || strcmp(gi->log[git_head_row()].subject, "Incoming")) && now_ms() - t3 < 20000) wait_until(c_never, 20);
        msame = msame && git_head_row() >= 0 && !strcmp(gi->log[git_head_row()].subject, "Incoming") && !gi->err;
        snprintf(sc, sizeof(sc), "%s/d2.txt", gr);
        f = xfopen(sc, "w");
        fputs("mine\n", f);
        fclose(f);
        git_sync();
        int mdiff = br_pick("incoming2", NULL, "Merge ‘incoming2’ into ‘main’", 0);
        G.test_alert = 1;
        t3 = now_ms();
        while ((gi->busy || git_head_row() < 0 || strcmp(gi->log[git_head_row()].subject, "Incoming2")) && now_ms() - t3 < 20000) wait_until(c_never, 20);
        G.test_alert = 0;
        char d2[32] = "";
        f = fopen(sc, "r");
        if (f) { size_t dn = fread(d2, 1, sizeof(d2) - 1, f); d2[dn] = 0; fclose(f); }
        mdiff = mdiff && git_head_row() >= 0 && !strcmp(gi->log[git_head_row()].subject, "Incoming2") && !strcmp(d2, "theirs\n");
        int mwt = br_pick("wtb", NULL, "Delete…", 1);
        G.test_alert = 1;
        snprintf(sc, sizeof(sc), "%s/wtree", dir);
        t3 = now_ms();
        while ((gi->busy || br_idx("wtb") >= 0) && now_ms() - t3 < 20000) wait_until(c_never, 20);
        G.test_alert = 0;
        mwt = mwt && br_idx("wtb") < 0 && access(sc, F_OK) != 0;
        int okM = mset && msame && mdiff && mwt;
        printf("[%s] git merge with untracked files in the way: identical files move to the Trash and the merge goes on (%s), different files ask first (%s), a branch held by a worktree can be deleted with its worktree (%s)\n",
               okM ? " ok " : "FAIL", msame ? "✓" : "✗", mdiff ? "✓" : "✗", mwt ? "✓" : "✗");
        if (!okM) printf("       setup %d result “%s” err %d\n", mset, gi->result, gi->err);
        fails += !okM;
        double cw1 = G.cw, lh1 = G.lh;
        ui_zoom_set(1.25);
        app_resize(1280 * 1.25, 820 * 1.25);
        int zsize = fabs(G.w - 1280) < 0.5 && fabs(G.h - 820) < 0.5 && fabs(G.cw * 1.25 - cw1) < 0.05 && fabs(G.lh * 1.25 - lh1) < 0.01;
        G.show_panel = 1;
        G.panel_tab = PT_GIT;
        draw_offscreen();
        Hot *zh = NULL;
        for (int i = 0; i < G.nhot && !zh; i++) if (G.hot[i].id == HOT_GIT_TOGGLE) zh = &G.hot[i];
        int zclick = 0;
        if (zh) {
            double zx = (zh->r.x + zh->r.w / 2) * 1.25, zy = (zh->r.y + zh->r.h / 2) * 1.25;
            app_mouse(0, zx, zy, 1, 0);
            app_mouse(2, zx, zy, 1, 0);
            zclick = !G.show_panel;
            app_mouse(0, zx, zy, 1, 0);
            app_mouse(2, zx, zy, 1, 0);
            zclick = zclick && G.show_panel;
        }
        if (snap) {
            snprintf(sc, sizeof(sc), "%.*s-zoom.png", (int)(strlen(snap) - 4), snap);
            snapshot_to(sc);
        }
        ui_zoom_set(1);
        app_resize(1280, 820);
        int zback = fabs(G.cw - cw1) < 0.01;
        int okZ = zsize && zclick && zback;
        printf("[%s] interface size: 125%% scales the interface while code keeps its ⌘+/− size (%s), clicks land on the right element (%s), back to 100%% (%s)\n",
               okZ ? " ok " : "FAIL", zsize ? "✓" : "✗", zclick ? "✓" : "✗", zback ? "✓" : "✗");
        if (!okZ) printf("       w %.1f h %.1f cw %.2f/%.2f lh %.1f/%.1f hot %d\n", G.w, G.h, G.cw, cw1, G.lh, lh1, zh != NULL);
        fails += !okZ;
        G.show_panel = 1;
        G.panel_tab = PT_GIT;
        draw_offscreen();
        const Dock *dk = dock_get(DOCK_GIT);
        int dk0 = dk->nr == 1 && dk->nc[0] == 3 && dk->id[0][1] == 1;
        Hot *hb = NULL;
        for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_SECT && G.hot[i].arg == DOCK_GIT * 16 + 1) hb = &G.hot[i];
        int dmove = 0, dsize = 0, dreset = 0;
        if (hb) {
            double bx = hb->r.x + 30, by = hb->r.y + 10, tx = G.r_git_log.x + G.r_git_log.w / 2, ty = G.r_git_log.y + G.r_git_log.h - 6;
            app_mouse(0, bx, by, 1, 0);
            app_mouse(1, tx, ty, 1, 0);
            draw_offscreen();
            app_mouse(2, tx, ty, 1, 0);
            draw_offscreen();
            dmove = dk->nr == 2 && dk->nc[0] == 2 && dk->id[0][0] == 0 && dk->id[0][1] == 2 && dk->nc[1] == 1 && dk->id[1][0] == 1 && G.r_git_br.w > 0;
            if (snap) {
                snprintf(sc, sizeof(sc), "%.*s-dock.png", (int)(strlen(snap) - 4), snap);
                snapshot_to(sc);
                draw_offscreen();
            }
            double w0 = dk->cw[0][0];
            Hot *hv = NULL;
            for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_DOCKV && G.hot[i].arg == DOCK_GIT * 100) hv = &G.hot[i];
            if (hv) {
                double vx = hv->r.x + 3, vy = hv->r.y + hv->r.h / 2;
                app_mouse(0, vx, vy, 1, 0);
                app_mouse(1, vx + 80, vy, 1, 0);
                app_mouse(2, vx + 80, vy, 1, 0);
                draw_offscreen();
                dsize = dk->cw[0][0] > w0 + 0.03 && fabs(dk->cw[0][0] + dk->cw[0][1] - 1) < 0.001;
            }
            for (int i = 0; i < G.nhot; i++) if (G.hot[i].id == HOT_SECT) hb = &G.hot[i];
            G.test_pick = 0;
            app_mouse(3, hb->r.x + 30, hb->r.y + 10, 1, 0);
            G.test_pick = -1;
            draw_offscreen();
            dreset = dk->nr == 1 && dk->nc[0] == 3 && dk->id[0][2] == 2;
        }
        int okD2 = dk0 && dmove && dsize && dreset;
        printf("[%s] panel sections: Git starts as Commit · Branches · Log (%s), drag a section title under another section (%s), drag the line between sections to resize (%s), right-click → Reset Layout (%s)\n",
               okD2 ? " ok " : "FAIL", dk0 ? "✓" : "✗", dmove ? "✓" : "✗", dsize ? "✓" : "✗", dreset ? "✓" : "✗");
        if (!okD2) printf("       nr %d nc %d/%d id %d %d %d hot %d\n", dk->nr, dk->nc[0], dk->nc[1], dk->id[0][0], dk->id[0][1], dk->id[0][2], hb != NULL);
        fails += !okD2;
        {
            char cm[PATH_MAX], cf[PATH_MAX], md[PATH_MAX];
            snprintf(cm, sizeof(cm), "%s/cmap", dir);
            mkdir(cm, 0755);
            static const char *const CF[][2] = {
                { "a.c", "typedef struct Pt { int x, y; } Pt;\ntypedef struct { Pt *pts; int n; char *name; } Shape;\nstatic int sq(int v) { return v * v; }\n"
                         "int dist2(const Pt *a, const Pt *b) { return sq(a->x - b->x) + sq(a->y - b->y); }\nvoid each(Shape *s, void (*fn)(Pt *p)) { for (int i = 0; i < s->n; i++) fn(&s->pts[i]); }\n" },
                { "b.c", "static void bump(Pt *p) { p->x++; }\nint total(Shape *s) {\n    each(s, bump);\n    return dist2(&s->pts[0], &s->pts[1]);\n}\n" } };
            for (size_t i = 0; i < PAP_COUNTOF(CF); i++) {
                snprintf(cf, sizeof(cf), "%s/%s", cm, CF[i][0]);
                f = xfopen(cf, "w");
                fputs(CF[i][1], f);
                fclose(f);
            }
            app_open_path(cm);
            if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
            app_open_path(cf);
            draw_offscreen();
            int mapbtn = 0;
            for (int i = 0; i < G.nhot; i++) mapbtn |= G.hot[i].id == HOT_MAP;
            app_doc()->cur = app_doc()->anchor = 42;
            app_menu(M_CODEMAP);
            double t4 = now_ms();
            while (!cmap_ready() && now_ms() - t4 < 15000) wait_until(c_never, 20);
            draw_offscreen();
            snprintf(md, sizeof(md), "%s/map.md", dir);
            cmap_export_to(md);
            char *mt = read_file(md, NULL);
            int mfn = mt && strstr(mt, "# Code map — total") && strstr(mt, "`int total(Shape *s)`") && strstr(mt, "| s | `Shape *` |") && strstr(mt, "**Output:** `int`");
            int mcalls = mt && strstr(mt, "**Calls:** `each`, `bump` (callback), `dist2`") && strstr(mt, "[(\"Shape\")]") && strstr(mt, "-.->|callback|");
            free(mt);
            double nx = 0, ny = 0;
            int mhov = cmap_node_at("total", &nx, &ny) && cmap_hover(nx, ny) && strstr(cmap_hover_text(), "Inputs:") && strstr(cmap_hover_text(), "s — Shape *") && strstr(cmap_hover_text(), "Output: int");
            int mclick = cmap_node_at("each", &nx, &ny);
            if (mclick) { app_mouse(0, nx, ny, 1, 0); app_mouse(2, nx, ny, 1, 0); draw_offscreen(); }
            cmap_export_to(md);
            mt = read_file(md, NULL);
            mclick = mclick && mt && strstr(mt, "# Code map — each") && strstr(mt, "| fn | `void (*)(Pt *p)` |");
            free(mt);
            draw_offscreen();
            int mbar = 0;
            for (int i = 0; i < G.nhot; i++) mbar |= G.hot[i].id == HOT_CMAP && G.hot[i].arg == 43 && in_rect(G.r_tool, G.hot[i].r.x + 1, G.hot[i].r.y + 1);
            int mback = cmap_can_back();
            cmap_cmd(44);
            draw_offscreen();
            cmap_export_to(md);
            mt = read_file(md, NULL);
            snprintf(cf, sizeof(cf), "%s/map.png", dir);
            struct stat pst;
            mback = mback && mt && strstr(mt, "# Code map — total") && strstr(mt, "![Code map](map.png)") && stat(cf, &pst) == 0 && pst.st_size > 1000;
            free(mt);
            double z0 = cmap_zoom_level(), fs0 = G.font_size;
            cmap_node_at("total", &nx, &ny);
            app_magnify(nx, ny, 0.5);
            double z1 = cmap_zoom_level();
            app_menu(M_FONT_SMALLER);
            int mzoom = z1 > z0 * 1.4 && cmap_zoom_level() < z1 && G.font_size == fs0;
            cmap_cmd(45);
            draw_offscreen();
            int mhide = cmap_hidden();
            for (int i = 0; i < G.nhot; i++) mhide &= !(G.hot[i].id == HOT_SECT && G.hot[i].arg / 16 == DOCK_CMAP);
            cmap_cmd(45);
            draw_offscreen();
            int mshow = 0;
            for (int i = 0; i < G.nhot; i++) mshow |= G.hot[i].id == HOT_SECT && G.hot[i].arg / 16 == DOCK_CMAP;
            mhide = mhide && mshow && !cmap_hidden();
            cmap_node_at("each", &nx, &ny);
            app_mouse(0, nx, ny, 1, 0);
            app_mouse(2, nx, ny, 1, 0);
            draw_offscreen();
            if (snap) {
                snprintf(sc, sizeof(sc), "%.*s-map.png", (int)(strlen(snap) - 4), snap);
                snapshot_to(sc);
                draw_offscreen();
            }
            click_hot(HOT_CMAP, 2);
            draw_offscreen();
            cmap_export_to(md);
            mt = read_file(md, NULL);
            int mfile = cmap_scope() == 1 && mt && strstr(mt, "Scope: file") && strstr(mt, "`int dist2(const Pt *a, const Pt *b)`");
            free(mt);
            click_hot(HOT_CMAP, 3);
            draw_offscreen();
            cmap_export_to(md);
            mt = read_file(md, NULL);
            int mproj = cmap_scope() == 2 && mt && strstr(mt, "-->|2|") && strstr(mt, "[/\"a.c\"/]");
            free(mt);
            int okMap = mapbtn && mfn && mcalls && mhov && mclick && mfile && mproj && mbar && mback && mzoom && mhide;
            printf("[%s] code map: Map button (%s), signature, inputs and output (%s), calls, callbacks and structs (%s), hover card (%s), click re-centres (%s), Back and the picture in the .md (%s), Export in the toolbar (%s), pinch and ⌘± zoom the map (%s), hide and show the panel (%s), whole file (%s), whole project with call counts (%s)\n",
                   okMap ? " ok " : "FAIL", mapbtn ? "✓" : "✗", mfn ? "✓" : "✗", mcalls ? "✓" : "✗", mhov ? "✓" : "✗", mclick ? "✓" : "✗", mback ? "✓" : "✗", mbar ? "✓" : "✗", mzoom ? "✓" : "✗", mhide ? "✓" : "✗", mfile ? "✓" : "✗", mproj ? "✓" : "✗");
            if (!okMap) { char st2[200]; cmap_status(st2, sizeof(st2)); printf("       %s · hover “%s”\n", st2, cmap_hover_text()); }
            fails += !okMap;
            snprintf(cm, sizeof(cm), "%s/langs", dir);
            mkdir(cm, 0755);
            static const char *const LF[][2] = {
                { "main.go", "package main\ntype Point struct {\n\tX, Y int\n}\nfunc add(a, b int) int { return a + b }\nfunc (p *Point) Move(dx int) { p.X = add(p.X, dx) }\nfunc main() {\n\tp := &Point{}\n\tp.Move(3)\n}\n" },
                { "calc.f90", "module calc\ncontains\n  integer function square(x)\n    integer, intent(in) :: x\n    square = x * x\n  end function square\n  subroutine report(n)\n    integer :: n\n    print *, square(n)\n  end subroutine report\nend module calc\n" },
                { "old.f", "C     OLD FIXED FORM\n      SUBROUTINE HELLO(N)\n      INTEGER N\n      CALL WORLD(N)\n      END\n      SUBROUTINE WORLD(M)\n      INTEGER M\n      END\n" },
                { "app.adb", "procedure App is\n   type Point is record\n      X, Y : Integer;\n   end record;\n   function Double (N : in Integer) return Integer is\n   begin\n      return N * 2;\n   end Double;\n   procedure Show (P : Point) is\n   begin\n      Put_Line (Integer'Image (Double (P.X)));\n   end Show;\nbegin\n   Show ((1, 2));\nend App;\n" },
                { "tools.sh", "#!/bin/sh\nlog() { echo \"$1\"; }\nbuild() {\n  log building\n  compile_all\n}\nfunction compile_all {\n  log compiling\n}\n" },
                { "boot.s", ".globl _start\n_start:\n    bl _setup\n    ret\n_setup:\n    mov x0, #1\n    ret\n" },
                { "CMakeLists.txt", "function(add_tool name)\n  make_flags(${name})\nendfunction()\nfunction(make_flags t)\n  set(F -O2)\nendfunction()\n" },
                { "Makefile", "all: app docs\napp: main.o\n\tcc -o app main.o\ndocs:\n\techo docs\n" },
                { "schema.sql", "CREATE TABLE users (id serial PRIMARY KEY, name text);\nCREATE TABLE posts (id serial, user_id int REFERENCES users(id));\nCREATE VIEW active AS SELECT * FROM users JOIN posts ON posts.user_id = users.id;\n" },
                { "macros.tex", "\\newcommand{\\vect}[1]{\\mathbf{#1}}\n\\newcommand{\\norm}[1]{\\left\\lVert\\vect{#1}\\right\\rVert}\n" } };
            for (size_t i = 0; i < PAP_COUNTOF(LF); i++) {
                snprintf(cf, sizeof(cf), "%s/%s", cm, LF[i][0]);
                f = xfopen(cf, "w");
                fputs(LF[i][1], f);
                fclose(f);
            }
            app_open_path(cm);
            if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
            snprintf(cf, sizeof(cf), "%s/main.go", cm);
            app_open_path(cf);
            app_menu(M_CODEMAP);
            t4 = now_ms();
            while (!cmap_ready() && now_ms() - t4 < 15000) wait_until(c_never, 20);
            draw_offscreen();
            click_hot(HOT_CMAP, 3);
            draw_offscreen();
            cmap_export_to(md);
            mt = read_file(md, NULL);
            static const char *const LW[][2] = {
                { "Go", "## `Point.Move`\n" }, { "Go", "**Calls:** `Point.Move`\n" }, { "Fortran", "## `report`\n" }, { "Fortran", "**Calls:** `square`" },
                { "old Fortran", "**Calls:** `WORLD`" }, { "Ada", "**Calls:** `Double`, `Show`" }, { "Ada", "**Uses:** `Point`" },
                { "shell", "**Calls:** `log`, `compile_all`" }, { "assembly", "**Calls:** `_setup`" }, { "CMake", "**Calls:** `make_flags`" },
                { "Make", "**Calls:** `app`, `docs`" }, { "SQL", "**Uses:** `users`, `posts`" }, { "SQL", "## `posts` — struct" }, { "LaTeX", "**Calls:** `\\vect`" } };
            char lbad[160] = "";
            for (size_t i = 0; i < PAP_COUNTOF(LW); i++)
                if (!mt || !strstr(mt, LW[i][1])) snprintf(lbad + strlen(lbad), sizeof(lbad) - strlen(lbad), " %s", LW[i][0]);
            free(mt);
            printf("[%s] code map in every language: Go, Fortran, old fixed-form Fortran, Ada, shell, assembly, CMake, Make, SQL and LaTeX%s%s\n", lbad[0] ? "FAIL" : " ok ", lbad[0] ? " · missing:" : "", lbad);
            fails += lbad[0] != 0;
            snprintf(cm, sizeof(cm), "%s/scripted", dir);
            mkdir(cm, 0755);
            snprintf(cf, sizeof(cf), "%s/build", cm);
            f = xfopen(cf, "w");
            fputs("#!/bin/sh\necho \"built by the $(basename \"$PWD\") script\"\n", f);
            fclose(f);
            chmod(cf, 0755);
            snprintf(cf, sizeof(cf), "%s/core.c", cm);
            f = xfopen(cf, "w");
            fputs("int core_value(void) { return 7; }\n", f);
            fclose(f);
            app_open_path(cm);
            if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
            app_open_path(cf);
            app_menu(M_RUN);
            int sran = wait_until(c_idle, 20000);
            size_t sn;
            char *scon = con_copy_from(0, &sn);
            sran = sran && scon && strstr(scon, "built by the scripted script");
            free(scon);
            printf("[%s] Run in a folder with its own ./build script runs that script, even with a file open\n", sran ? " ok " : "FAIL");
            fails += !sran;
            snprintf(cm, sizeof(cm), "%s/multi", dir);
            mkdir(cm, 0755);
            snprintf(cf, sizeof(cf), "%s/lib", cm);
            mkdir(cf, 0755);
            static const char *const MF[][2] = {
                { "main.c", "#include <stdio.h>\n#include \"lib/calc.h\"\nint main(void) { printf(\"calc=%d\\n\", calc(6)); return 0; }\n" },
                { "other.c", "#include <stdio.h>\nint main(void) { puts(\"other program\"); return 0; }\n" },
                { "lib/calc.h", "int calc(int x);\n" },
                { "lib/calc.c", "#include \"calc.h\"\n#include \"util.h\"\nint calc(int x) { return twice(x) * 3 + 6; }\n" },
                { "lib/util.h", "int twice(int x);\n" },
                { "lib/util.c", "#include \"util.h\"\nint twice(int x) { return x * 2; }\n" } };
            for (size_t i = 0; i < PAP_COUNTOF(MF); i++) {
                snprintf(cf, sizeof(cf), "%s/%s", cm, MF[i][0]);
                f = xfopen(cf, "w");
                fputs(MF[i][1], f);
                fclose(f);
            }
            app_open_path(cm);
            if (G.proj) { proj_wait(G.proj); app_on_wakeup(); }
            int mok[2] = { 0, 0 };
            for (int mi = 0; mi < 2; mi++) {
                snprintf(cf, sizeof(cf), "%s/%s", cm, mi ? "lib/util.c" : "main.c");
                app_open_path(cf);
                uint64_t cstart = con_end();
                app_menu(M_RUN);
                mok[mi] = wait_until(c_idle, 30000);
                scon = con_copy_from(cstart, &sn);
                mok[mi] = mok[mi] && scon && strstr(scon, "calc=42") && !strstr(scon, "other program");
                free(scon);
            }
            printf("[%s] Run finds the files a program needs from its #include \"…\" lines (%s) and runs the program that uses an open file without main() (%s)\n",
                   mok[0] && mok[1] ? " ok " : "FAIL", mok[0] ? "✓" : "✗", mok[1] ? "✓" : "✗");
            fails += !(mok[0] && mok[1]);
        }
    }
    {
        char ohome[PATH_MAX], home[PATH_MAX], sp[PATH_MAX];
        const char *oh = getenv("HOME");
        snprintf(ohome, sizeof(ohome), "%s", oh ? oh : "");
        snprintf(home, sizeof(home), "%s/home", dir);
        mkdir(home, 0755);
        snprintf(sp, sizeof(sp), "%s/Library", home);
        mkdir(sp, 0755);
        snprintf(sp, sizeof(sp), "%s/Library/Application Support", home);
        mkdir(sp, 0755);
        setenv("HOME", home, 1);
        dap_watch_add("sess_w");
        G.colw[TB_GITLOG][0] = 333;
        G.headless = 0;
        app_save_session();
        G.headless = 1;
        G.colw[TB_GITLOG][0] = 0;
        snprintf(sp, sizeof(sp), "%s/Library/Application Support/" APP_NAME "/session.json", home);
        static char js[1 << 16];
        f = xfopen(sp, "r");
        size_t jn = fread(js, 1, sizeof(js) - 1, f);
        fclose(f);
        js[jn] = 0;
        int keys = 0;
        for (const char *q = js; (q = strstr(q, "\"watches\"")) != NULL; q++) keys++;
        int r0 = app_restore_session(), cw = strstr(js, "\"colw\":[[12,0,333]]") != NULL && G.colw[TB_GITLOG][0] == 333;
        (void)r0;
        G.colw[TB_GITLOG][0] = 0;
        snprintf(path, sizeof(path), "%s/conv.c", dir);
        f = xfopen(sp, "w");
        fprintf(f, "{\"watches\":{\"\\u0001\":\"0\\tx\\n\"},\"docs\":[{\"path\":\"%s\",\"bp\":{\"a\":1},\"bpoff\":[\"x\"]}],\"watches\":[\"y\"]}", path);
        fclose(f);
        int r1 = app_restore_session();
        f = xfopen(sp, "w");
        fputs("{\"watches\":[\"legacy_w\", 5]}", f);
        fclose(f);
        app_restore_session();
        int nw, legacy = 0;
        DWatch *ww = dap_watches(&nw);
        for (int i = 0; i < nw; i++) legacy |= !strcmp(ww[i].expr, "legacy_w");
        setenv("HOME", ohome, 1);
        int okS = keys == 1 && r1 && legacy && cw;
        printf("[%s] session: saved once with one “watches” key (%d), a damaged session from the previous version restores without crashing (%s), old watch list still loads (%s), column widths saved and restored (%s)\n",
               okS ? " ok " : "FAIL", keys, r1 ? "✓" : "✗", legacy ? "✓" : "✗", cw ? "✓" : "✗");
        fails += !okS;
    }
    {
        const double SH = 26.0, SR = 20.0;
        char sp2[PATH_MAX], fa[PATH_MAX + 16], fb[PATH_MAX + 16], fc[PATH_MAX + 16];
        snprintf(sp2, sizeof(sp2), "%s/sideops", dir);
        snprintf(fa, sizeof(fa), "%s/a.c", sp2);
        snprintf(fb, sizeof(fb), "%s/b.c", sp2);
        snprintf(fc, sizeof(fc), "%s/c.c", sp2);
        mkdir(sp2, 0755);
        unlink(fb);
        unlink(fc);
        f = xfopen(fa, "w");
        fputs("int main(void) { return 0; }\n", f);
        fclose(f);
        static const char *const PK[][2] = { { "pkg", NULL }, { "pkg/main.c", "int util(void);\nint main(void) { return util() - 7; }\n" }, { "pkg/util.c", "int util(void) { return 7; }\n" },
                                             { "pkg/util.h", "int util(void);\n" }, { "void", NULL }, { "z.h", "int z;\n" }, { "mk", NULL }, { "mk/Makefile", "all:\n\t@echo made-it\n" },
                                             { "clash", NULL }, { "clash/main.c", "int main(void) { return 0; }\n" }, { "clash/clash", "keep me\n" }, { "two", NULL },
                                             { "two/x.c", "int h(void);\nint main(void) { return h() - 3; }\n" }, { "two/y.c", "int h(void);\nint main(void) { return 3 - h(); }\n" }, { "two/h.c", "int h(void) { return 3; }\n" },
                                             { "one", NULL }, { "one/src", NULL }, { "one/lib", NULL }, { "one/src/main.c", "int u(void);\nint main(void) { return u() - 9; }\n" }, { "one/lib/u.c", "int u(void) { return 9; }\n" },
                                             { "none", NULL }, { "none/n.c", "int n(void) { return 1; }\n" } };
        snprintf(path, sizeof(path), "%s/nf", sp2);
        rmdir(path);
        for (size_t i = 0; i < PAP_COUNTOF(PK); i++) {
            snprintf(path, sizeof(path), "%s/%s", sp2, PK[i][0]);
            if (!PK[i][1]) { mkdir(path, 0755); continue; }
            f = xfopen(path, "w");
            fputs(PK[i][1], f);
            fclose(f);
        }
        app_open_path(sp2);
        if (G.proj) proj_wait(G.proj);
        app_on_wakeup();
        G.show_side = 1;
        G.side_sy = 0;
        draw_offscreen();
        static const char *const BN[] = { "pkg", "a.c", "void", "z.h", "mk", "clash", "one", "none" };
        int bld[8] = { 0 }, rowa = 0;
        for (int k = 0; G.proj && k < 8; k++) {
            int rw = -1;
            for (uint32_t r = 0; r < G.proj->nrows; r++) if (!strcmp(proj_basename(G.proj, G.proj->rows[r]), BN[k])) rw = (int)r;
            if (rw < 0) continue;
            G.msg[0] = 0;
            draw_offscreen();
            G.test_pick = 8;
            app_mouse(3, G.r_side.x + 40, G.r_side.y + SH + rw * SR + SR / 2 - G.side_sy, 1, 0);
            G.test_pick = -1;
            if (k == 2) { bld[k] = run_state() == RS_IDLE && strstr(G.msg, "Nothing to build") != NULL; continue; }
            if (k == 5) {
                char kp[16] = "";
                snprintf(path, sizeof(path), "%s/clash/clash", sp2);
                f = xfopen(path, "r");
                if (!fgets(kp, sizeof(kp), f)) kp[0] = 0;
                fclose(f);
                bld[k] = run_state() == RS_IDLE && strstr(G.msg, "not a program") != NULL && !strcmp(kp, "keep me\n");
                continue;
            }
            if (k == 3) { bld[k] = run_state() == RS_IDLE && strstr(G.test_menu, "!Build") != NULL; continue; }
            wait_until(c_idle, 30000);
            size_t cn;
            char *ct = con_copy_from(G.run_con_start, &cn), *bt = ct ? strstr(ct, "\nBuilt /") : NULL;
            if (k == 7) {
                snprintf(path, sizeof(path), "%s/none/none", sp2);
                bld[k] = ct && strstr(ct, "\nChecked none: it compiles") != NULL && access(path, F_OK) != 0;
            } else if (k == 4) bld[k] = ct && strstr(ct, "\nmade-it") != NULL;
            else if (bt) {
                bt += 7;
                bt[strcspn(bt, "\r\n")] = 0;
                bld[k] = strstr(bt, k == 6 ? "/sideops/one/one" : k ? "/sideops/a" : "/sideops/pkg/pkg") != NULL && !strstr(bt, "rosetta-build") && system(bt) == 0;
                int seen = 0;
                for (uint32_t r = 0; r < G.proj->nrows; r++) { snprintf(path, sizeof(path), "%s/%s", sp2, proj_rel(G.proj, G.proj->rows[r])); seen |= !strcmp(path, bt); }
                bld[k] &= seen;
            }
            free(ct);
        }
        int whole = 0, nodir = 0, newd = 0;
        {
            static const char *const WANT[] = { "\nBuilt /", "/sideops/sideops\n", "/sideops/pkg/pkg", "/sideops/two/x", "/sideops/two/y", "/sideops/one/one\n", "Checked none", "/sideops/clash/clash is already there" };
            draw_offscreen();
            G.test_pick = 4;
            app_mouse(3, G.r_side.x + 20, G.r_side.y + 6, 1, 0);
            G.test_pick = -1;
            wait_until(c_idle, 60000);
            size_t cn;
            char *ct = con_copy_from(G.run_con_start, &cn), *from = ct ? strstr(ct, "\nmade-it") : NULL;
            whole = from != NULL;
            for (size_t i = 0; from && i < PAP_COUNTOF(WANT); i++) whole &= strstr(from, WANT[i]) != NULL;
            free(ct);
            snprintf(path, sizeof(path), "%s/two/x", sp2);
            whole &= system(path) == 0;
            snprintf(path, sizeof(path), "%s/two/y", sp2);
            whole &= system(path) == 0;
            int rw = -1;
            for (uint32_t r = 0; r < G.proj->nrows; r++) if (!strcmp(proj_basename(G.proj, G.proj->rows[r]), "void")) rw = (int)r;
            draw_offscreen();
            G.test_pick = 13;
            snprintf(path, sizeof(path), "%s/void", sp2);
            app_mouse(3, G.r_side.x + 40, G.r_side.y + SH + rw * SR + SR / 2 - G.side_sy, 1, 0);
            nodir = !access(path, F_OK);
            G.test_alert = 1;
            app_mouse(3, G.r_side.x + 40, G.r_side.y + SH + rw * SR + SR / 2 - G.side_sy, 1, 0);
            G.test_alert = 0;
            nodir &= rw >= 0 && access(path, F_OK) != 0;
            draw_offscreen();
            G.test_pick = 7;
            app_mouse(3, G.r_side.x + 20, G.r_side.y + 6, 1, 0);
            G.test_pick = -1;
            newd = G.ov == OV_NEWDIR;
            type_chars("nf");
            app_command("insertNewline:");
            snprintf(path, sizeof(path), "%s/nf", sp2);
            newd &= !access(path, F_OK);
        }
        printf("[%s] project folder menu: Build All builds every folder, two mains make two programs, and goes on past a clash (%s); Delete Folder… asks, Cancel keeps it (%s); New Folder… at the top (%s)\n",
               whole && nodir && newd ? " ok " : "FAIL", whole ? "✓" : "✗", nodir ? "✓" : "✗", newd ? "✓" : "✗");
        fails += !(whole && nodir && newd);
        for (uint32_t r = 0; G.proj && r < G.proj->nrows; r++) if (!strcmp(proj_basename(G.proj, G.proj->rows[r]), "a.c")) rowa = (int)r;
        int okB = bld[0] && bld[1] && bld[2] && bld[3] && bld[4] && bld[5] && bld[6] && bld[7];
        printf("[%s] sidebar build: the program of a folder lands in that folder, runs and shows in the explorer (%s), never over your own file (%s), src + lib subfolders with one main make one program (%s), no main is only checked (%s), a Makefile folder runs make (%s), one file (%s), an empty folder says so (%s), a header cannot be built (%s)\n", okB ? " ok " : "FAIL",
               bld[0] ? "✓" : "✗", bld[5] ? "✓" : "✗", bld[6] ? "✓" : "✗", bld[7] ? "✓" : "✗", bld[4] ? "✓" : "✗", bld[1] ? "✓" : "✗", bld[2] ? "✓" : "✗", bld[3] ? "✓" : "✗");
        if (!okB) printf("       msg “%s” menu “%.300s” cmd “%s”\n", G.msg, G.test_menu, G.run_cmd);
        fails += !okB;
        draw_offscreen();
        double ry = G.r_side.y + SH + rowa * SR + SR / 2;
        G.test_pick = 10;
        app_mouse(3, G.r_side.x + 40, ry, 1, 0);
        G.test_pick = -1;
        int ovn = G.ov == OV_NEWFILE;
        type_chars("b.c");
        app_command("insertNewline:");
        int made = !access(fb, F_OK) && app_doc() && app_doc()->path && !strcmp(app_doc()->path, fb);
        int rowb = -1;
        for (uint32_t r = 0; G.proj && r < G.proj->nrows; r++) if (!strcmp(proj_basename(G.proj, G.proj->rows[r]), "b.c")) rowb = (int)r;
        int ren = 0;
        if (rowb >= 0) {
            draw_offscreen();
            G.test_pick = 12;
            app_mouse(3, G.r_side.x + 40, G.r_side.y + SH + rowb * SR + SR / 2 - G.side_sy, 1, 0);
            G.test_pick = -1;
            int ovr = G.ov == OV_FRENAME && !strcmp(G.ov_text, "b.c");
            type_chars("c.c");
            app_command("insertNewline:");
            ren = ovr && !access(fc, F_OK) && access(fb, F_OK) && app_doc() && app_doc()->path && !strcmp(app_doc()->path, fc) && !strcmp(app_doc()->name, "c.c");
        }
        int okF = ovn && made && ren;
        printf("[%s] sidebar: New File… creates and opens it (%s), Rename… renames the file and its open tab (%s)\n", okF ? " ok " : "FAIL", ovn && made ? "✓" : "✗", ren ? "✓" : "✗");
        if (!okF) printf("       ovn %d made %d rowb %d msg “%s”\n", ovn, made, rowb, G.msg);
        fails += !okF;
    }
    {
        char p2[PATH_MAX];
        snprintf(path, sizeof(path), "%s/cmp1.c", dir);
        snprintf(p2, sizeof(p2), "%s/cmp2.c", dir);
        f = xfopen(path, "w");
        fputs("one\ntwo\nthree\nfour\nfive", f);
        fclose(f);
        f = xfopen(p2, "w");
        fputs("one\nTWO\nthree\nextra\nfour\n", f);
        fclose(f);
        app_open_path(p2);
        app_open_path(path);
        Doc *c1 = app_doc();
        plat_clipboard_set("one\nTWO\nthree\nextra\nfour\n", 25);
        app_menu(M_DIFF_CLIP);
        const DiffView *v = diff_view();
        draw_offscreen();
        int hunks = app_doc()->tool == 5 && v->nh == 3 && v->edit[0] && v->edit[1];
        click_hot(HOT_DIFF, 1);
        click_hot(HOT_DIFF, 1);
        click_hot(HOT_DIFF, 1);
        char *t1 = doc_text(c1, 0, c1->len);
        int into = v->nh == 0 && !strcmp(t1, "one\nTWO\nthree\nextra\nfour\n");
        free(t1);
        app_menu(M_SAVE);
        char rd[64] = "";
        f = xfopen(path, "r");
        rd[fread(rd, 1, sizeof(rd) - 1, f)] = 0;
        fclose(f);
        into &= !strcmp(rd, "one\nTWO\nthree\nextra\nfour\n") && !doc_modified(c1);
        plat_clipboard_set("one\nfour\nlast", 13);
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i] == c1) app_open_path(path);
        app_menu(M_DIFF_CLIP);
        click_hot(HOT_DIFF, 0);
        click_hot(HOT_DIFF, 0);
        size_t cn = 0;
        char *cb = plat_clipboard_get(&cn);
        int back = v->nh == 0 && cb && !strcmp(cb, "one\nTWO\nthree\nextra\nfour\n");
        free(cb);
        app_insert_text("x");
        int quiet = G.ov == OV_NONE && !app_doc()->len;
        for (int i = 0; i < G.ndocs; i++) if (G.docs[i]->tool == 5) { hot_close_tab_for_test(i); break; }
        DText da = { 0 }, db = { 0 };
        DHunk *dh = NULL;
        unsigned rs = 7;
        int fuzz = 1;
        for (int k = 0; k < 300 && fuzz; k++) {
            char *x = xmalloc(400), *y = xmalloc(400);
            size_t xn = 0, yn = 0;
            for (int q = 0; q < 60; q++) {
                rs = rs * 1103515245u + 12345u;
                char ch = (char)('a' + (rs >> 16) % 4);
                if ((rs >> 20) % 4) { x[xn++] = ch; x[xn++] = '\n'; }
                if ((rs >> 23) % 4) { y[yn++] = ch; y[yn++] = '\n'; }
            }
            dtext_set(&da, x, xn);
            dtext_set(&db, y, yn);
            int nh = diff_texts(&da, &db, &dh), i = 0, j = 0;
            for (int q = 0; q <= nh && fuzz; q++) {
                int ea = q < nh ? dh[q].a0 : da.nl, eb = q < nh ? dh[q].b0 : db.nl;
                fuzz = ea - i == eb - j;
                for (; fuzz && i < ea; i++, j++) fuzz = da.t[da.off[i]] == db.t[db.off[j]];
                if (q < nh) { i = dh[q].a1; j = dh[q].b1; }
            }
            free(dh);
        }
        dtext_set(&da, NULL, 0);
        dtext_set(&db, NULL, 0);
        free(da.off);
        free(db.off);
        int okD = hunks && into && back && quiet && fuzz;
        printf("[%s] compare: clipboard against the file, 3 differences (%s), » moves them into the file and ⌘S saves it (%s), « into the clipboard (%s), typing does nothing (%s), 300 random texts line up (%s)\n", okD ? " ok " : "FAIL",
               hunks ? "✓" : "✗", into ? "✓" : "✗", back ? "✓" : "✗", quiet ? "✓" : "✗", fuzz ? "✓" : "✗");
        if (!okD) printf("       nh %d edit %d%d rd “%s” msg “%s”\n", v->nh, v->edit[0], v->edit[1], rd, G.msg);
        fails += !okD;
    }
    {
        plat_watch(G.proj->root);
        wait_until(c_never, 500);
        G.side_sel = proj_find_rel(G.proj, "a.c");
        snprintf(path, sizeof(path), "%s/auto.c", G.proj->root);
        snprintf(AUTO_REL, sizeof(AUTO_REL), "auto.c");
        f = xfopen(path, "w");
        fclose(f);
        int add = wait_until(c_auto_row, 8000), keep = G.side_sel >= 0 && !strcmp(proj_rel(G.proj, (uint32_t)G.side_sel), "a.c");
        unlink(path);
        int del = wait_until(c_auto_gone, 8000);
        plat_watch(NULL);
        snprintf(path, sizeof(path), "%s/a.c", G.proj->root);
        app_open_path(path);
        int rc2 = -1;
        for (uint32_t r = 0; r < G.proj->nrows; r++) if (!strcmp(proj_rel(G.proj, G.proj->rows[r]), "c.c")) rc2 = (int)r;
        draw_offscreen();
        G.test_pick = 15;
        app_mouse(3, G.r_side.x + 40, G.r_side.y + 26.0 + rc2 * 20.0 + 10 - G.side_sy, 1, 0);
        G.test_pick = -1;
        int two = rc2 >= 0 && app_doc()->tool == 5 && !strcmp(app_doc()->name, "a.c ↔ c.c") && diff_view()->edit[0] && diff_view()->edit[1];
        printf("[%s] explorer: right-click → Compare with the open file (%s)\n", two ? " ok " : "FAIL", two ? "✓" : "✗");
        fails += !two;
        int okA = add && keep && del;
        printf("[%s] explorer refreshes by itself: a file made outside appears (%s), the selection stays (%s), a deleted one goes (%s)\n", okA ? " ok " : "FAIL", add ? "✓" : "✗", keep ? "✓" : "✗", del ? "✓" : "✗");
        fails += !okA;
    }
    G.no_lsp = 0;
    print_console_tail(14);
    printf("%s\n", fails ? "SELFTEST FAILED" : "selftest passed");
    return fails ? 1 : 0;
}
static int c_ready(void) { return lsp_status(app_doc()) == NULL || !strstr(lsp_status(app_doc()), "starting"); }
static int c_items(void) { for (int i = 0; i < G.ncomp; i++) if (G.comp[i].lsp) return 1; return 0; }
static int complete_cli(const char *path, const char *typed, const char *snap) {
    G.headless = 1;
    G.no_lsp = getenv("ROSETTA_NO_LSP") != NULL;
    app_init();
    app_resize(1280, 820);
    app_open_path(path);
    Doc *d = app_doc();
    if (!d) return 1;
    d->cur = d->anchor = d->len;
    wait_until(c_ready, 15000);
    type_chars(typed);
    double t0 = now_ms();
    int got = wait_until(c_items, 3000);
    printf("lsp: %s · items %d (lsp %s) after %.0f ms · popup %s · incomplete %d\n", lsp_status(d) ? lsp_status(d) : "ready", G.ncomp, got ? "yes" : "no",
           now_ms() - t0, G.comp_open ? "open" : "closed", lsp_incomplete());
    for (int i = 0; i < G.ncomp && i < 8; i++)
        printf("  %-28s | %-24s | insert=%s | kind %d%s%s\n", G.comp[i].label, G.comp[i].detail ? G.comp[i].detail : "", G.comp[i].insert,
               G.comp[i].kind, G.comp[i].lsp ? " lsp" : "", G.comp[i].snippet ? " snippet" : "");
    if (G.comp_open) app_command("insertTab:");
    wait_until(c_sig, 3000);
    uint64_t L = doc_line_of(d, d->cur), ls = doc_line_start(d, L);
    char *t = doc_text(d, ls, doc_line_end(d, L));
    printf("line: %s\nselection: [%llu, %llu)\nsignature: %s\n", t, (unsigned long long)(PAP_MIN(d->cur, d->anchor) - ls),
           (unsigned long long)(PAP_MAX(d->cur, d->anchor) - ls), G.sig_open ? G.sig_label : "(none)");
    if (G.sig_open) printf("active parameter: %.*s\n", G.sig_b - G.sig_a, G.sig_label + G.sig_a);
    free(t);
    if (snap) snapshot_to(snap);
    return 0;
}

int headless_main(int argc, char **argv) {
    if (argc >= 4 && !strcmp(argv[1], "--complete")) return complete_cli(argv[2], argv[3], argc >= 5 ? argv[4] : NULL);
    if (argc >= 2 && !strcmp(argv[1], "--selftest")) return selftest(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "--bench")) return bench(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "--snapshot")) return snapshot(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "--version")) { printf(APP_NAME " %s\n", PAP_VERSION); return 0; }
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf(APP_NAME " %s — a very fast editor\n\n"
               "  rosetta [file-or-folder...]       open the editor\n"
               "  rosetta --bench <file|folder>...  engine benchmarks\n"
               "  rosetta --snapshot out.png ...    render a frame offscreen\n", PAP_VERSION);
        return 0;
    }
    return -1;
}
