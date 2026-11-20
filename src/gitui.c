#include "appint.h"
#include <stdarg.h>
static struct timespec GIT_TS;
int git_conflict(const GitFile *f) { return f->x == 'U' || f->y == 'U' || (f->x == 'A' && f->y == 'A') || (f->x == 'D' && f->y == 'D'); }
void git_dir_sync(void) {
    Doc *d = app_doc();
    char dir[PATH_MAX] = "";
    if (G.proj) snprintf(dir, sizeof(dir), "%s", G.proj->root);
    else if (d && d->path) {
        snprintf(dir, sizeof(dir), "%s", d->path);
        char *sl = strrchr(dir, '/');
        if (sl && sl != dir) *sl = 0;
    }
    if (dir[0]) git_set_dir(dir);
}
void git_show(int toggle) {
    if (toggle && G.show_panel && G.panel_tab == PT_GIT) { G.show_panel = 0; G.focus = FOCUS_EDITOR; return; }
    G.show_panel = 1;
    G.panel_tab = PT_GIT;
    git_dir_sync();
    git_reload();
}
static struct { int kind, retry; char *a, *b; } LA = { -1, 0, NULL, NULL };
void git_do(int kind, const char *a, const char *b) {
    char *na = a ? xstrdup(a) : NULL, *nb = b ? xstrdup(b) : NULL;
    free(LA.a);
    free(LA.b);
    LA.kind = kind;
    LA.a = na;
    LA.b = nb;
    clock_gettime(CLOCK_REALTIME, &GIT_TS);
    if (git_act(kind, na, nb)) msg("%s", git_info()->op);
    else msg("Open a folder or a file inside a Git repository first");
}
static void git_run(const char *op, const char *done, ...);
static void git_unblock(void) {
    const GitInfo *g = git_info();
    char m[400], info[PATH_MAX + 1600] = "", path[PATH_MAX * 2];
    if (!g->err) { LA.retry = 0; return; }
    if (g->nblk && !LA.retry && LA.kind >= 0) {
        size_t k = 0;
        for (int i = 0; i < g->nblk && i < 12 && k < sizeof(info) - 300; i++) k += (size_t)snprintf(info + k, sizeof(info) - k, "%s\n", g->blk[i]);
        if (g->nblk > 12) k += (size_t)snprintf(info + k, sizeof(info) - k, "…and %d more\n", g->nblk - 12);
        if (!g->blk_same) {
            snprintf(m, sizeof(m), "%d untracked file%s would be overwritten", g->nblk, g->nblk == 1 ? "" : "s");
            snprintf(info + k, sizeof(info) - k, "\nThey are not in Git and are different from the incoming version. Move them to the Trash to go on — you can put them back from there.");
            if (plat_alert(m, info, "Move to Trash and Retry", "Cancel", NULL) != 0) return;
        }
        for (int i = 0; i < g->nblk; i++) {
            snprintf(path, sizeof(path), "%s/%s", g->root, g->blk[i]);
            if (plat_trash(path) != 0) { msg("Could not move %s to the Trash", g->blk[i]); return; }
        }
        LA.retry = 1;
        git_do(LA.kind, LA.a, LA.b);
        return;
    }
    const char *wt = LA.kind == GA_DEL_BRANCH && LA.a ? strstr(g->result, "checked out at '") : NULL, *e = wt ? strrchr(wt + 16, '\'') : NULL;
    LA.retry = 0;
    if (!e) return;
    snprintf(path, sizeof(path), "%.*s", (int)(e - wt - 16), wt + 16);
    snprintf(m, sizeof(m), "‘%s’ is open in another working folder", LA.a);
    snprintf(info, sizeof(info), "%s\n\nThat folder is a Git worktree with this branch checked out, so Git will not delete the branch. Remove the worktree to delete it. Git refuses if the folder has changes that were never committed.", path);
    char br[256], fl[4];
    snprintf(br, sizeof(br), "%s", LA.a);
    snprintf(fl, sizeof(fl), "%s", LA.b && *LA.b == 'D' ? "-D" : "-d");
    if (plat_alert(m, info, "Remove Worktree and Delete Branch", "Cancel", NULL) == 0) git_run("Removing the worktree", "Worktree removed and branch deleted", "worktree", "remove", path, "\x1e", "branch", fl, br, NULL);
}
void git_after(void) {
    git_unblock();
    static int seen;
    if (git_info()->commits != seen) {
        seen = git_info()->commits;
        G.git_msg[0] = 0;
        G.git_amend = 0;
        if (G.ov == OV_GITCOMMIT) { G.ov_len = 0; G.ov_text[0] = 0; }
    }
    for (int i = 0; i < G.ndocs; i++) {
        Doc *d = G.docs[i];
        struct stat st;
        if (!d->path || stat(d->path, &st) != 0) continue;
        if (st.st_mtimespec.tv_sec < GIT_TS.tv_sec || (st.st_mtimespec.tv_sec == GIT_TS.tv_sec && st.st_mtimespec.tv_nsec < GIT_TS.tv_nsec)) continue;
        if (doc_modified(d)) msg("%s changed on disk — your unsaved version is kept", d->name);
        else reload_doc(d);
    }
}
static void git_root_path(const char *rel, char *out, size_t cap) { snprintf(out, cap, "%s/%s", git_info()->root, rel); }
int git_rel(const Doc *d, char *rel, size_t cap) {
    const GitInfo *g = git_info();
    size_t rl = strlen(g->root);
    if (!d || !d->path || !g->repo || strncmp(d->path, g->root, rl) || d->path[rl] != '/') return 0;
    snprintf(rel, cap, "%s", d->path + rl + 1);
    return 1;
}
static void git_run(const char *op, const char *done, ...) {
    Str a = { 0 };
    char lab[300];
    va_list ap;
    va_start(ap, done);
    int sep = 0;
    for (const char *s = va_arg(ap, const char *); s; s = va_arg(ap, const char *)) {
        int cmd = !strcmp(s, "\x1e");
        if (sep && !cmd) str_cat(&a, "\x1f");
        str_cat(&a, s);
        sep = !cmd;
    }
    va_end(ap);
    snprintf(lab, sizeof(lab), "%s\x1f%s", op, done);
    git_do(GA_RAW, a.s ? a.s : "", lab);
    free(a.s);
}
static void git_discard(int fi) {
    const GitInfo *g = git_info();
    if (fi < 0 || fi >= g->nfiles) return;
    char rel[PATH_MAX], path[PATH_MAX], m[PATH_MAX + 64];
    snprintf(rel, sizeof(rel), "%s", g->files[fi].path);
    char x = g->files[fi].x, y = g->files[fi].y;
    git_root_path(rel, path, sizeof(path));
    int fresh = x == '?' || x == 'A';
    snprintf(m, sizeof(m), "Rollback the changes to “%s”?", rel);
    if (plat_alert(m, fresh ? "The file will be moved to the Trash." : "The current version is moved to the Trash first, so you can still get it back.", "Rollback", "Cancel", NULL) != 0) return;
    if (fresh) {
        if (access(path, F_OK) == 0 && plat_trash(path) != 0) { msg("Could not move %s to the Trash", rel); return; }
        git_do(GA_DISCARD, rel, x == '?' ? "?" : "A");
        return;
    }
    if (y != 'D' && access(path, F_OK) == 0) {
        char tmp[PATH_MAX];
        const char *td = getenv("TMPDIR");
        snprintf(tmp, sizeof(tmp), "%s/rosetta-discard-%d", td ? td : "/tmp", (int)getpid());
        mkdir(tmp, 0700);
        const char *bn = strrchr(rel, '/');
        size_t k = strlen(tmp);
        snprintf(tmp + k, sizeof(tmp) - k, "/%s (discarded)", bn ? bn + 1 : rel);
        if (copyfile(path, tmp, NULL, COPYFILE_ALL) != 0 || plat_trash(tmp) != 0) { msg("Could not keep a copy of %s in the Trash — nothing discarded", rel); return; }
    }
    git_do(GA_DISCARD, rel, "M");
}
void git_toggle_stage(int row) {
    const int *fi;
    const char *st;
    int nst, n = app_git_rows(&fi, &st, &nst);
    if (row < 0 || row >= n) return;
    char rel[PATH_MAX];
    snprintf(rel, sizeof(rel), "%s", git_info()->files[fi[row]].path);
    git_do(st[row] ? GA_UNSTAGE : GA_STAGE, rel, NULL);
}
void git_open_row(int row) {
    const int *fi;
    const char *st;
    int nst, n = app_git_rows(&fi, &st, &nst);
    if (row < 0 || row >= n) return;
    char path[PATH_MAX];
    git_root_path(git_info()->files[fi[row]].path, path, sizeof(path));
    struct stat sb;
    if (stat(path, &sb) != 0) { msg("%s was deleted", git_info()->files[fi[row]].path); return; }
    if (S_ISDIR(sb.st_mode)) { plat_reveal(path); return; }
    open_doc(path, 1);
}
void git_diff_row(int row) {
    const int *fi;
    const char *st;
    int nst, n = app_git_rows(&fi, &st, &nst);
    if (row < 0 || row >= n) return;
    const char *rel = git_info()->files[fi[row]].path;
    if (rel[0] && rel[strlen(rel) - 1] == '/') { git_open_row(row); return; }
    char r[PATH_MAX];
    snprintf(r, sizeof(r), "%s", rel);
    compare_head(r);
}
int git_btn_xy(int arg, double *x, double *y) {
    for (int i = 0; i < G.nhot; i++)
        if (G.hot[i].id == HOT_GIT_BTN && G.hot[i].arg == arg) { *x = G.hot[i].r.x; *y = G.hot[i].r.y + G.hot[i].r.h + 2; return 1; }
    return 0;
}
enum { GB_NEW = 30000, GB_STASH, GB_POP, GB_REFRESH, GB_ABORT, GB_REVEAL, GB_OPEN, GB_STAGE, GB_DISCARD, GB_COPYPATH, GB_CHECKOUT, GB_BRANCH_AT, GB_CHERRY,
       GB_REVERT, GB_HASH, GB_SUBJECT, GB_FETCH, GB_PULL, GB_PUSH, GB_COMMIT, GB_STAGE_ALL, GB_UNSTAGE_ALL, GB_DIFF, GB_IGNORE, GB_HISTORY, GB_OURS, GB_THEIRS,
       GB_SOFT, GB_MIXED, GB_HARD, GB_UNDO, GB_REWORD, GB_DROP, GB_TAG, GB_REV, GB_UPDATE, GB_REMOTE, GB_UNSTASH = 32000, GB_BR = 40000, GB_AT = 60000 };
static void git_reset(const char *hash, int a);
enum { BO_CHECKOUT, BO_NEW, BO_REBASE, BO_MERGE, BO_RENAME, BO_DELETE, BO_PUSH, BO_COREBASE, BO_COMPARE, BO_WT, BO_UPDATE, BO_PULLR, BO_PULLM, BO_SOFT, BO_MIXED, BO_HARD, BO_N };
__attribute__((format(printf, 6, 7))) static int mi(MItem *m, char lab[][160], int n, int tag, int on, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    vsnprintf(lab[n], 160, f, ap);
    va_end(ap);
    m[n] = (MItem){ lab[n], tag, on };
    return n + 1;
}
static int br_menu(MItem *m, char lab[][160], int n, int cap, int bi, int t, int sub) {
    const GitInfo *g = git_info();
    const char *nm = g->br[bi].name, *cur = g->detached ? "HEAD" : g->branch;
    int c = g->br[bi].current, rem = g->br[bi].remote, att = !g->detached, up = g->br[bi].urem[0] != 0;
    if (n + 30 > cap) return n;
    if (sub) n = mi(m, lab, n, 0, 0, ">%s%s", c ? "✓ " : "", nm);
    if (!c) n = mi(m, lab, n, t + BO_CHECKOUT, 1, "Checkout");
    n = mi(m, lab, n, t + BO_NEW, 1, "New Branch from ‘%s’…", nm);
    if (!c) n = mi(m, lab, n, t + BO_COREBASE, att, "Checkout and Rebase onto ‘%s’", cur);
    n = mi(m, lab, n, 0, 0, "-");
    if (!c) n = mi(m, lab, n, t + BO_COMPARE, 1, "Compare with ‘%s’", cur);
    n = mi(m, lab, n, t + BO_WT, 1, "Show Diff with Working Tree");
    if (!c) {
        n = mi(m, lab, n, 0, 0, "-");
        n = mi(m, lab, n, t + BO_REBASE, att, "Rebase ‘%s’ onto ‘%s’", cur, nm);
        n = mi(m, lab, n, t + BO_MERGE, att, "Merge ‘%s’ into ‘%s’", nm, cur);
        if (rem) n = mi(m, lab, n, t + BO_PULLR, att, "Pull into ‘%s’ Using Rebase", cur);
        if (rem) n = mi(m, lab, n, t + BO_PULLM, att, "Pull into ‘%s’ Using Merge", cur);
        n = mi(m, lab, n, 0, 0, ">Reset Current Branch to Here");
        n = mi(m, lab, n, t + BO_SOFT, 1, "Soft — keep the changes staged");
        n = mi(m, lab, n, t + BO_MIXED, 1, "Mixed — keep the changes, not staged");
        n = mi(m, lab, n, t + BO_HARD, 1, "Hard — throw away every change…");
        n = mi(m, lab, n, 0, 0, "<");
    }
    n = mi(m, lab, n, 0, 0, "-");
    if (!rem) n = mi(m, lab, n, t + BO_UPDATE, up, "Update");
    if (!rem) n = mi(m, lab, n, t + BO_PUSH, 1, "%s%s", up ? "Push" : "Publish Branch", c ? "…" : "");
    if (!rem) n = mi(m, lab, n, t + BO_RENAME, 1, "Rename…");
    if (!c) n = mi(m, lab, n, t + BO_DELETE, 1, "Delete…");
    if (sub) n = mi(m, lab, n, 0, 0, "<");
    return n;
}
static void br_act(int bi, int op) {
    const GitInfo *g = git_info();
    if (bi < 0 || bi >= g->nbr) return;
    char nm[256], cur[256], urem[256], spec[600], m[400], r[256];
    snprintf(nm, sizeof(nm), "%s", g->br[bi].name);
    snprintf(cur, sizeof(cur), "%s", g->detached ? "HEAD" : g->branch);
    snprintf(urem, sizeof(urem), "%s", g->br[bi].urem);
    int rem = g->br[bi].remote, c = g->br[bi].current;
    const char *sl = strchr(nm, '/');
    snprintf(r, sizeof(r), "%.*s", sl ? (int)(sl - nm) : 0, nm);
    if (rem && !sl) return;
    if (op == BO_CHECKOUT) git_do(GA_SWITCH, nm, rem ? "r" : NULL);
    else if (op == BO_NEW) { snprintf(G.git_at, sizeof(G.git_at), "%.47s", nm); ov_open(OV_GITBRANCH); }
    else if (op == BO_COREBASE && rem) git_run("Rebasing", "Checked out and rebased", "switch", "--track", nm, "\x1e", "rebase", cur, NULL);
    else if (op == BO_COREBASE) git_run("Rebasing", "Checked out and rebased", "switch", nm, "\x1e", "rebase", cur, NULL);
    else if (op == BO_COMPARE) {
        snprintf(spec, sizeof(spec), "%.120s...%.120s", cur, nm);
        git_show(0);
        compare_refs(cur, nm);
        git_filter(spec, "");
    } else if (op == BO_WT) { git_show(0); compare_refs(nm, NULL); }
    else if (op == BO_REBASE) git_run("Rebasing", "Rebased", "rebase", nm, NULL);
    else if (op == BO_MERGE) git_do(GA_MERGE, nm, NULL);
    else if (op == BO_PULLR || op == BO_PULLM) git_run("Pulling", "Pulled", "pull", op == BO_PULLR ? "--rebase" : "--no-rebase", r, sl + 1, NULL);
    else if (op == BO_SOFT || op == BO_MIXED || op == BO_HARD) git_reset(nm, op == BO_SOFT ? GB_SOFT : op == BO_MIXED ? GB_MIXED : GB_HARD);
    else if (op == BO_UPDATE && c) git_update();
    else if (op == BO_UPDATE) {
        snprintf(spec, sizeof(spec), "%.250s:refs/heads/%.250s", g->br[bi].uref, nm);
        git_run("Updating", "Branch updated", "fetch", urem, spec, NULL);
    } else if (op == BO_RENAME) { snprintf(G.git_ref, sizeof(G.git_ref), "%s", nm); git_ask(GQ_RENAME, nm); }
    else if (op == BO_PUSH && c) git_push_dialog();
    else if (op == BO_PUSH && urem[0]) {
        snprintf(spec, sizeof(spec), "%.250s:%.250s", nm, g->br[bi].uref);
        git_run("Pushing", "Pushed", "push", urem, spec, NULL);
    } else if (op == BO_PUSH) git_do(GA_PUSH, nm, NULL);
    else if (op == BO_DELETE && rem) {
        snprintf(m, sizeof(m), "Delete the remote branch ‘%s’?", nm);
        if (plat_alert(m, "It is removed from the server for everyone.", "Delete", "Cancel", NULL) != 0) return;
        git_run("Deleting the remote branch", "Remote branch deleted", "push", r, "--delete", sl + 1, NULL);
    } else if (op == BO_DELETE) {
        snprintf(m, sizeof(m), "Delete the branch ‘%s’?", nm);
        int a = plat_alert(m, "Delete works when the branch is merged. Force Delete also removes commits that are only on this branch.", "Delete", "Force Delete", "Cancel");
        if (a == 0 || a == 1) git_do(GA_DEL_BRANCH, nm, a ? "D" : NULL);
    }
}
static void git_branch_ctx(int bi, double x, double y) {
    const GitInfo *g = git_info();
    for (int i = 0; i < g->nbr && bi < 0; i++) if (g->br[i].current) bi = i;
    if (bi < 0 || bi >= g->nbr || bi >= (GB_AT - GB_BR) / BO_N) return;
    MItem m[40];
    char lab[40][160];
    int a = pop_menu(m, br_menu(m, lab, 0, 40, bi, GB_BR + bi * BO_N, 0), x, y);
    if (a >= GB_BR && a < GB_AT) br_act((a - GB_BR) / BO_N, (a - GB_BR) % BO_N);
}
void git_branch_pick(int bi) {
    const GitInfo *g = git_info();
    const char *nm = bi < 0 ? "HEAD" : bi < g->nbr ? g->br[bi].name : NULL;
    if (!nm) return;
    G.git_sy = 0;
    git_filter(strcmp(g->fbranch, nm) ? nm : "", NULL);
}
void git_branch_menu(double x, double y) {
    const GitInfo *g = git_info();
    if (!g->repo) { msg("This folder is not a Git repository"); return; }
    enum { CAP = 4000 };
    MItem *m = xcalloc(CAP, sizeof(MItem));
    char (*lab)[160] = xcalloc(CAP, 160);
    int n = 0;
    m[n++] = (MItem){ "Update Project…", GB_UPDATE, 1 };
    m[n++] = (MItem){ "Commit…", GB_COMMIT, 1 };
    m[n++] = (MItem){ "Push…", GB_PUSH, 1 };
    m[n++] = (MItem){ "-", 0, 0 };
    m[n++] = (MItem){ "New Branch…", GB_NEW, 1 };
    m[n++] = (MItem){ "Checkout Tag or Revision…", GB_REV, 1 };
    for (int r = 0; r < 2; r++)
        for (int i = 0, first = 1; i < g->nbr && i < (GB_AT - GB_BR) / BO_N; i++) {
            if (g->br[i].remote != r) continue;
            if (first) m[n++] = (MItem){ "-", 0, 0 };
            first = 0;
            n = br_menu(m, lab, n, CAP, i, GB_BR + i * BO_N, 1);
        }
    int a = pop_menu(m, n, x, y);
    free(m);
    free(lab);
    if (a == GB_UPDATE) git_update();
    else if (a == GB_COMMIT) { git_show(0); ov_open(OV_GITCOMMIT); }
    else if (a == GB_PUSH) git_push_dialog();
    else if (a == GB_NEW) { G.git_at[0] = 0; ov_open(OV_GITBRANCH); }
    else if (a == GB_REV) git_ask(GQ_REV, NULL);
    else if (a >= GB_BR && a < GB_AT) br_act((a - GB_BR) / BO_N, (a - GB_BR) % BO_N);
}
void git_unstash_menu(double x, double y) {
    const GitInfo *g = git_info();
    if (!g->nstash) { msg("There are no stashes"); return; }
    MItem m[200];
    char lab[50][160];
    int n = 0;
    for (int i = 0; i < g->nstash && i < 39; i++) {
        snprintf(lab[i], 160, ">%s", g->stash[i]);
        m[n++] = (MItem){ lab[i], 0, 0 };
        m[n++] = (MItem){ "Pop", GB_UNSTASH + i * 4, 1 };
        m[n++] = (MItem){ "Apply", GB_UNSTASH + i * 4 + 1, 1 };
        m[n++] = (MItem){ "Drop…", GB_UNSTASH + i * 4 + 2, 1 };
        m[n++] = (MItem){ "<", 0, 0 };
    }
    int a = pop_menu(m, n, x, y) - GB_UNSTASH;
    if (a < 0 || a / 4 >= g->nstash) return;
    char ref[32];
    snprintf(ref, sizeof(ref), "stash@{%d}", a / 4);
    static const char *const op[3] = { "pop", "apply", "drop" };
    if (a % 4 == 2 && plat_alert("Drop this stash?", g->stash[a / 4], "Drop", "Cancel", NULL) != 0) return;
    git_do(GA_POP, ref, op[a % 4]);
}
static void git_more_menu(double x, double y) {
    const GitInfo *g = git_info();
    char un[64];
    snprintf(un, sizeof(un), g->nstash ? "Unstash Changes (%d)…" : "Unstash Changes…", g->nstash);
    MItem m[] = { { "Stash Changes…", GB_STASH, g->repo && g->nfiles > 0 }, { un, GB_POP, g->nstash > 0 }, { "-", 0, 0 },
                  { "Update Project…", GB_UPDATE, g->repo }, { "New Branch…", GB_NEW, g->repo }, { "New Tag…", GB_TAG, g->nlog > 0 },
                  { "Checkout Tag or Revision…", GB_REV, g->repo }, { "Abort Merge / Rebase", GB_ABORT, g->merging }, { "-", 0, 0 },
                  { "Add Remote…", GB_REMOTE, g->repo }, { "Refresh", GB_REFRESH, 1 }, { "Reveal Repository in Finder", GB_REVEAL, g->repo } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    if (a == GB_STASH) git_ask(GQ_STASH, NULL);
    else if (a == GB_POP) git_unstash_menu(x, y);
    else if (a == GB_UPDATE) git_update();
    else if (a == GB_NEW) { G.git_at[0] = 0; ov_open(OV_GITBRANCH); }
    else if (a == GB_TAG) { G.git_ref[0] = 0; git_ask(GQ_TAG, NULL); }
    else if (a == GB_REV) git_ask(GQ_REV, NULL);
    else if (a == GB_ABORT) git_do(GA_ABORT, NULL, NULL);
    else if (a == GB_REMOTE) git_ask(GQ_REMOTE, NULL);
    else if (a == GB_REFRESH) git_reload();
    else if (a == GB_REVEAL) plat_reveal(g->root);
}
static void git_ignore(const char *rel) {
    char p[PATH_MAX], line[PATH_MAX + 4];
    snprintf(p, sizeof(p), "%s/.gitignore", git_info()->root);
    FILE *f = fopen(p, "a+");
    if (!f) { msg("Could not write %s", p); return; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    int nl = 1;
    if (sz > 0 && fseek(f, -1, SEEK_END) == 0) nl = fgetc(f) == '\n';
    snprintf(line, sizeof(line), "%s/%s\n", nl ? "" : "\n", rel);
    fseek(f, 0, SEEK_END);
    fputs(line, f);
    fclose(f);
    msg("Added %s to .gitignore", rel);
    git_reload();
}
static void git_file_menu(int row, double x, double y) {
    const int *fi;
    const char *st;
    int nst, n = app_git_rows(&fi, &st, &nst);
    if (row < 0 || row >= n) return;
    G.gitf_sel = row;
    int f = fi[row];
    const GitFile *gf = &git_info()->files[f];
    int conf = git_conflict(gf), fresh = gf->x == '?';
    MItem m[] = { { "Show Diff", GB_DIFF, 1 }, { "Jump to Source", GB_OPEN, 1 }, { "-", 0, 0 },
                  { st[row] ? "Unstage" : "Stage", GB_STAGE, 1 }, { "Rollback…", GB_DISCARD, !conf },
                  { "Accept Yours", GB_OURS, conf }, { "Accept Theirs", GB_THEIRS, conf }, { "Add to .gitignore", GB_IGNORE, fresh }, { "-", 0, 0 },
                  { "Show History", GB_HISTORY, !fresh }, { "-", 0, 0 }, { "Reveal in Finder", GB_REVEAL, 1 }, { "Copy Path", GB_COPYPATH, 1 } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    char path[PATH_MAX], rel[PATH_MAX];
    if (f >= git_info()->nfiles) return;
    snprintf(rel, sizeof(rel), "%s", git_info()->files[f].path);
    git_root_path(rel, path, sizeof(path));
    if (a == GB_DIFF) git_diff_row(row);
    else if (a == GB_OPEN) git_open_row(row);
    else if (a == GB_STAGE) git_toggle_stage(row);
    else if (a == GB_DISCARD) git_discard(f);
    else if (a == GB_OURS || a == GB_THEIRS) git_run("Resolving", a == GB_OURS ? "Kept your version" : "Took their version", "checkout", a == GB_OURS ? "--ours" : "--theirs", "--", rel, "\x1e", "add", "--", rel, NULL);
    else if (a == GB_IGNORE) git_ignore(rel);
    else if (a == GB_HISTORY) git_filter(NULL, rel);
    else if (a == GB_REVEAL) plat_reveal(path);
    else if (a == GB_COPYPATH) { plat_clipboard_set(path, strlen(path)); msg("Path copied"); }
}
static void git_reset(const char *hash, int a) {
    const GitInfo *g = git_info();
    char m[400];
    snprintf(m, sizeof(m), "Reset ‘%s’ to ‘%.*s’ and throw away every uncommitted change?", g->branch, strspn(hash, "0123456789abcdef") == 40 ? 7 : 200, hash);
    if (a == GB_HARD && plat_alert(m, "Changes that were never committed can not be brought back.", "Reset", "Cancel", NULL) != 0) return;
    git_run("Resetting", "Branch reset", "reset", a == GB_SOFT ? "--soft" : a == GB_MIXED ? "--mixed" : "--hard", hash, NULL);
}
static void msg_load(const char *rev) {
    size_t n;
    char *t = git_out(" log -1 --format=%B ", rev, NULL, &n);
    while (n && (t[n - 1] == '\n' || t[n - 1] == ' ')) n--;
    snprintf(G.git_msg, sizeof(G.git_msg), "%.*s", (int)PAP_MIN(n, sizeof(G.git_msg) - 1), t ? t : "");
    free(t);
    if (G.ov == OV_GITCOMMIT) { snprintf(G.ov_text, sizeof(G.ov_text), "%s", G.git_msg); G.ov_len = (int)strlen(G.ov_text); }
}
static void git_commit_menu(int i, double x, double y) {
    const GitInfo *g = git_info();
    if (i < 0 || i >= g->nlog) return;
    G.git_sel = i;
    const GitCommit *k = &g->log[i];
    char hash[41], sub[600], refs[512], dm[300];
    snprintf(hash, sizeof(hash), "%s", k->hash);
    snprintf(sub, sizeof(sub), "%s", k->subject);
    snprintf(refs, sizeof(refs), "%s", k->refs);
    int merge = strchr(k->par, ' ') != NULL, root = !k->par[0], mine = k->head && (g->ahead > 0 || !g->upstream[0]);
    enum { CAP = 200 };
    MItem m[CAP] = { { "Copy Revision Number", GB_HASH, 1 }, { "Copy Message", GB_SUBJECT, 1 }, { "-", 0, 0 },
                     { "Cherry-Pick", GB_CHERRY, !k->head }, { "Checkout Revision", GB_CHECKOUT, 1 },
                     { ">Reset Current Branch to Here", 0, 0 }, { "Soft — keep the changes staged", GB_SOFT, 1 }, { "Mixed — keep the changes, not staged", GB_MIXED, 1 },
                     { "Hard — throw away every change…", GB_HARD, 1 }, { "<", 0, 0 },
                     { "Revert Commit", GB_REVERT, !merge }, { "Undo Commit", GB_UNDO, mine && !root }, { "Edit Commit Message…", GB_REWORD, mine },
                     { "Drop Commit…", GB_DROP, !merge && !root && !g->detached }, { "-", 0, 0 },
                     { "New Branch…", GB_BRANCH_AT, 1 }, { "New Tag…", GB_TAG, 1 } };
    char lab[CAP][160];
    int n = 17, sep = 0;
    for (char *p = refs; *p;) {
        size_t l = strcspn(p, ",");
        char r[256];
        snprintf(r, sizeof(r), "%.*s", (int)PAP_MIN(l, 255u), p);
        p += l;
        while (*p == ',' || *p == ' ') p++;
        const char *nm = !strncmp(r, "HEAD -> ", 8) ? r + 8 : r;
        for (int b = 0; b < g->nbr; b++) {
            if (strcmp(g->br[b].name, nm)) continue;
            if (!sep++) m[n++] = (MItem){ "-", 0, 0 };
            if (b < (GB_AT - GB_BR) / BO_N) n = br_menu(m, lab, n, CAP, b, GB_BR + b * BO_N, 1);
        }
    }
    int a = pop_menu(m, n, x, y);
    if (a == GB_CHECKOUT) {
        if (plat_alert("Check out this commit?", "You will be on a detached HEAD. Create a branch there to keep new commits.", "Checkout", "Cancel", NULL) == 0) git_do(GA_CHECKOUT, hash, NULL);
    } else if (a == GB_BRANCH_AT) { snprintf(G.git_at, sizeof(G.git_at), "%.12s", hash); ov_open(OV_GITBRANCH); }
    else if (a == GB_TAG) { snprintf(G.git_ref, sizeof(G.git_ref), "%s", hash); git_ask(GQ_TAG, NULL); }
    else if (a == GB_CHERRY) git_do(GA_CHERRY, hash, NULL);
    else if (a == GB_REVERT) git_do(GA_REVERT, hash, NULL);
    else if (a == GB_SOFT || a == GB_MIXED || a == GB_HARD) git_reset(hash, a);
    else if (a == GB_UNDO) { msg_load(hash); git_run("Undoing the commit", "Commit undone — its changes are staged and its message is in the box", "reset", "--soft", "HEAD~1", NULL); }
    else if (a == GB_REWORD) { G.git_amend = 1; msg_load(hash); git_show(0); ov_open(OV_GITCOMMIT); }
    else if (a == GB_DROP) {
        char par[48];
        snprintf(dm, sizeof(dm), "Drop the commit %.7s “%.200s”?", hash, sub);
        snprintf(par, sizeof(par), "%s^", hash);
        if (plat_alert(dm, "Its changes are removed from the branch. The commits after it stay.", "Drop", "Cancel", NULL) == 0) git_run("Dropping the commit", "Commit dropped", "rebase", "--onto", par, hash, NULL);
    } else if (a == GB_HASH) { plat_clipboard_set(hash, strlen(hash)); msg("Hash copied"); }
    else if (a == GB_SUBJECT) { plat_clipboard_set(sub, strlen(sub)); msg("Message copied"); }
    else if (a >= GB_BR && a < GB_AT) br_act((a - GB_BR) / BO_N, (a - GB_BR) % BO_N);
}
void git_panel_menu(double x, double y) {
    Hot *h = hot_at(x, y);
    if (h && (h->id == HOT_GIT_FILE || h->id == HOT_GIT_CHECK)) { git_file_menu(h->arg, x, y); return; }
    if (h && h->id == HOT_GIT_COMMIT) { git_commit_menu(h->arg, x, y); return; }
    if (h && h->id == HOT_GIT_BRANCH) { git_branch_ctx(h->arg, x, y); return; }
    const GitInfo *g = git_info();
    int nst = 0;
    for (int i = 0; i < g->nfiles; i++) nst += g->files[i].x != ' ' && g->files[i].x != '?';
    MItem m[] = { { "Commit…", GB_COMMIT, g->repo }, { "Stage All", GB_STAGE_ALL, g->nfiles > nst }, { "Unstage All", GB_UNSTAGE_ALL, nst > 0 }, { "-", 0, 0 },
                  { "Update Project…", GB_UPDATE, g->repo }, { "Fetch", GB_FETCH, g->repo }, { "Pull", GB_PULL, g->repo }, { "Push…", GB_PUSH, g->repo },
                  { "-", 0, 0 }, { "Refresh", GB_REFRESH, 1 } };
    int a = pop_menu(m, (int)PAP_COUNTOF(m), x, y);
    if (a == GB_COMMIT) ov_open(OV_GITCOMMIT);
    else if (a == GB_STAGE_ALL) git_do(GA_STAGE_ALL, NULL, NULL);
    else if (a == GB_UNSTAGE_ALL) git_do(GA_UNSTAGE_ALL, NULL, NULL);
    else if (a == GB_UPDATE) git_update();
    else if (a == GB_FETCH) git_do(GA_FETCH, NULL, NULL);
    else if (a == GB_PULL) git_do(GA_PULL, NULL, NULL);
    else if (a == GB_PUSH) git_push_dialog();
    else if (a == GB_REFRESH) git_reload();
}
void git_commit_go(int push) {
    char m[4096];
    snprintf(m, sizeof(m), "%s", G.git_nomsg ? "" : G.git_msg);
    size_t n = strlen(m);
    while (n && isspace((unsigned char)m[n - 1])) m[--n] = 0;
    if (!n && !G.git_nomsg) { msg("Type a commit message — or tick “No message”"); return; }
    if (G.ov == OV_GITCOMMIT) G.ov = OV_NONE;
    git_show(0);
    git_do(push ? GA_COMMIT_PUSH : GA_COMMIT, m, G.git_amend ? "a" : "");
}
void git_amend_toggle(void) {
    G.git_amend = !G.git_amend;
    if (G.git_amend && !G.git_msg[0] && git_info()->nlog) msg_load("HEAD");
}
void git_push_dialog(void) {
    const GitInfo *g = git_info();
    if (!g->repo) { msg("This folder is not a Git repository"); return; }
    size_t n;
    char *t = git_out(" log -n 30 --format=%h%x20%s ", g->upstream[0] ? "@{u}..HEAD" : "HEAD", NULL, &n);
    int lines = 0;
    for (size_t i = 0; i < n; i++) lines += t[i] == '\n';
    char title[400], info[1400];
    if (!lines && g->upstream[0]) { free(t); msg("Nothing to push — %s is up to date with %s", g->branch, g->upstream); return; }
    snprintf(title, sizeof(title), "Push %s%d commit%s from ‘%s’ to %s%s?", lines >= 30 ? "at least " : "", lines, lines == 1 ? "" : "s", g->branch,
             g->upstream[0] ? g->upstream : "origin/", g->upstream[0] ? "" : g->branch);
    snprintf(info, sizeof(info), "%.1300s", t ? t : "");
    char *cut = info;
    for (int k = 0; k < 12 && cut; k++) cut = strchr(cut + (k > 0), '\n');
    if (cut && cut[1]) snprintf(cut, sizeof(info) - (size_t)(cut - info), "\n…");
    free(t);
    int a = plat_alert(title, info, "Push", "Force Push", "Cancel");
    if (a == 0 || a == 1) git_do(GA_PUSH, NULL, a ? "f" : NULL);
}
void git_update(void) {
    int a = plat_alert("Update Project", "Fetches the remote, then brings its new commits into the current branch — with a merge commit, or by rebasing your commits on top.", "Merge", "Rebase", "Cancel");
    if (a == 0 || a == 1) git_do(GA_PULL, NULL, a ? "r" : "m");
}
static const char *const ASK[][2] = {
    { "New Tag — name", "" }, { "Rename Branch — new name", "" }, { "Checkout Tag or Revision — a tag, a branch or a hash", "You end up on a detached HEAD" },
    { "Stash Changes — message (optional)", "Every change, new files too, is put aside" }, { "Add Remote — a URL, or a name and a URL", "Without a name it is called origin" },
    { "Filter History — text, author or hash", "Shows only the matching commits · Return or Esc closes, the filter stays" },
};
const char *git_ask_text(int hint) {
    static char b[400];
    int k = PAP_CLAMP(G.git_ask, 0, (int)PAP_COUNTOF(ASK) - 1);
    if (!hint) return ASK[k][0];
    if (k == GQ_TAG) snprintf(b, sizeof(b), "The tag marks commit %.12s", G.git_ref[0] ? G.git_ref : "HEAD");
    else if (k == GQ_RENAME) snprintf(b, sizeof(b), "Renames ‘%s’", G.git_ref);
    else return ASK[k][1];
    return b;
}
void git_ask(int kind, const char *init) {
    ov_open(OV_GITASK);
    G.git_ask = kind;
    if (kind == GQ_FILTER) init = G.git_q;
    if (!init) return;
    snprintf(G.ov_text, sizeof(G.ov_text), "%s", init);
    G.ov_len = (int)strlen(G.ov_text);
    G.ov_all = G.ov_len > 0;
}
void git_ask_done(void) {
    char t[sizeof(G.ov_text)];
    snprintf(t, sizeof(t), "%s", G.ov_text);
    G.ov = OV_NONE;
    if (G.git_ask == GQ_STASH) { git_do(GA_STASH, t, NULL); return; }
    if (!t[0] || G.git_ask == GQ_FILTER) return;
    if (G.git_ask == GQ_TAG || G.git_ask == GQ_RENAME)
        for (char *p = t; *p; p++) if (*p == ' ') *p = '-';
    if (G.git_ask == GQ_TAG) git_run("Tagging", "Tag created", "tag", t, G.git_ref[0] ? G.git_ref : "HEAD", NULL);
    else if (G.git_ask == GQ_RENAME) git_run("Renaming the branch", "Branch renamed", "branch", "-m", G.git_ref, t, NULL);
    else if (G.git_ask == GQ_REV) git_do(GA_CHECKOUT, t, NULL);
    else if (G.git_ask == GQ_REMOTE) {
        char *sp = strchr(t, ' ');
        if (sp) *sp++ = 0;
        git_run("Adding the remote", "Remote added", "remote", "add", sp ? t : "origin", sp ? sp : t, NULL);
    }
}
uint32_t git_path_col(const char *prel, int dir) {
    const GitInfo *g = git_info();
    size_t rl = strlen(g->root);
    if (!g->repo || !G.proj || !g->nfiles || strncmp(G.proj->root, g->root, rl) || (G.proj->root[rl] && G.proj->root[rl] != '/')) return 0;
    char rel[PATH_MAX];
    const char *sub = G.proj->root[rl] ? G.proj->root + rl + 1 : "";
    snprintf(rel, sizeof(rel), "%s%s%s", sub, *sub ? "/" : "", prel);
    size_t n = strlen(rel);
    uint32_t in = 0;
    for (int i = 0; i < g->nfiles; i++) {
        const GitFile *f = &g->files[i];
        size_t fl = strlen(f->path);
        int slash = fl && f->path[fl - 1] == '/';
        int hit = !strcmp(f->path, rel) || (slash && (!strncmp(rel, f->path, fl) || (fl == n + 1 && !strncmp(f->path, rel, n))));
        if (!hit && dir && fl > n && !strncmp(f->path, rel, n) && f->path[n] == '/') in = 0x2565c7;
        if (hit) return git_conflict(f) ? 0xd0352b : f->x == '?' ? 0xa8461c : f->x == 'A' ? 0x2a8a1f : f->x == 'D' || f->y == 'D' ? 0x8a8a8a : 0x2565c7;
    }
    return in;
}
typedef struct { char path[PATH_MAX]; int n; char (*s)[56]; char (*h)[12]; } Blame;
static Blame BL[8];
static Blame *blame_of(const Doc *d) {
    for (int i = 0; d && d->path && i < 8; i++)
        if (BL[i].s && !strcmp(BL[i].path, d->path)) return &BL[i];
    return NULL;
}
double git_blame_w(const Doc *d) { return blame_of(d) ? 196 : 0; }
static void blame_load(Blame *b, const char *rel) {
    size_t n;
    char *t = git_out(" blame --line-porcelain -- ", rel, NULL, &n), au[40] = "", hs[12] = "";
    long long tm = 0;
    int cap = 0;
    b->n = 0;
    for (size_t i = 0; t && i < n;) {
        char *l = t + i;
        size_t k = strcspn(l, "\n");
        i += k + 1;
        if (l[0] == '\t') {
            if (b->n + 1 > cap) { cap = cap ? cap * 2 : 256; b->s = xrealloc(b->s, (size_t)cap * sizeof(*b->s)); b->h = xrealloc(b->h, (size_t)cap * sizeof(*b->h)); }
            char ds[16] = "";
            time_t tt = (time_t)tm;
            struct tm lt;
            if (localtime_r(&tt, &lt)) strftime(ds, sizeof(ds), "%Y-%m-%d", &lt);
            int none = !strncmp(hs, "00000000", 8);
            snprintf(b->s[b->n], sizeof(b->s[0]), none ? "Not committed yet" : "%s  %s", ds, au);
            snprintf(b->h[b->n], sizeof(b->h[0]), "%s", none ? "" : hs);
            b->n++;
        } else if (!strncmp(l, "author ", 7)) snprintf(au, sizeof(au), "%.*s", (int)PAP_MIN(k - 7, 39u), l + 7);
        else if (!strncmp(l, "author-time ", 12)) tm = atoll(l + 12);
        else if (k > 41 && l[40] == ' ' && strspn(l, "0123456789abcdef") == 40) snprintf(hs, sizeof(hs), "%.8s", l);
    }
    free(t);
}
void git_blame_toggle(Doc *d) {
    Blame *b = blame_of(d);
    char rel[PATH_MAX];
    if (b) { free(b->s); free(b->h); memset(b, 0, sizeof(*b)); return; }
    if (!git_rel(d, rel, sizeof(rel))) { msg("Annotate needs a saved file inside a Git repository"); return; }
    for (int i = 0; i < 8 && !b; i++) if (!BL[i].s) b = &BL[i];
    if (!b) { b = &BL[0]; free(b->s); free(b->h); memset(b, 0, sizeof(*b)); }
    snprintf(b->path, sizeof(b->path), "%s", d->path);
    blame_load(b, rel);
    if (!b->n) { free(b->s); free(b->h); memset(b, 0, sizeof(*b)); msg("Git has no history for %s yet — commit it first", d->name); }
}
void git_blame_sync(void) {
    const GitInfo *g = git_info();
    size_t rl = strlen(g->root);
    for (int i = 0; i < 8; i++)
        if (BL[i].s && g->repo && !strncmp(BL[i].path, g->root, rl) && BL[i].path[rl] == '/') blame_load(&BL[i], BL[i].path + rl + 1);
}
const char *git_blame_line(const Doc *d, int64_t L) {
    Blame *b = blame_of(d);
    return b && L >= 0 && L < b->n ? b->s[L] : NULL;
}
void git_blame_click(const Doc *d, int64_t L) {
    Blame *b = blame_of(d);
    if (!b || L < 0 || L >= b->n || !b->h[L][0]) return;
    const GitInfo *g = git_info();
    for (int i = 0; i < g->nlog; i++)
        if (!strncmp(g->log[i].hash, b->h[L], strlen(b->h[L]))) {
            git_show(0);
            G.git_sel = i;
            G.git_sy = PAP_MAX(0.0, i * 22.0 - 44);
            commit_open(i);
            return;
        }
    msg("Commit %s is not in the history shown — clear the filters", b->h[L]);
}
int git_change_at(const Doc *d, int64_t L) {
    const GitMark *m = NULL;
    int n = d ? git_marks(d->path, &m) : 0;
    for (int i = 0; i < n; i++) if (m[i].line == L) return 1;
    return 0;
}
void git_button(int arg) {
    double x = 0, y = 0;
    git_btn_xy(arg, &x, &y);
    const GitInfo *g = git_info();
    switch (arg) {
    case 0: git_branch_menu(x, y); break;
    case 1: git_do(GA_PULL, NULL, NULL); break;
    case 2: git_push_dialog(); break;
    case 3: git_do(GA_FETCH, NULL, NULL); break;
    case 4: git_more_menu(x, y); break;
    case 5: ov_open(OV_GITCOMMIT); break;
    case 6: git_cancel(); break;
    case 7: git_do(GA_INIT, NULL, NULL); break;
    case 8: git_do(GA_STAGE_ALL, NULL, NULL); break;
    case 9: git_do(GA_UNSTAGE_ALL, NULL, NULL); break;
    case 10: git_do(GA_ABORT, NULL, NULL); break;
    case 11: git_ask(GQ_FILTER, NULL); break;
    case 12: {
        MItem m[200];
        char lab[200][160];
        int n = 0;
        m[n++] = (MItem){ "All Branches", GB_AT, 1 };
        for (int i = 0; i < g->nbr && n < 199; i++) {
            snprintf(lab[n], 160, "%s%s", strcmp(g->fbranch, g->br[i].name) ? "" : "✓ ", g->br[i].name);
            m[n] = (MItem){ lab[n], GB_AT + 1 + i, 1 };
            n++;
        }
        int a = pop_menu(m, n, x, y) - GB_AT;
        if (a == 0) git_filter("", NULL);
        else if (a > 0 && a <= g->nbr) git_filter(g->br[a - 1].name, NULL);
        break;
    }
    case 13: git_filter(NULL, ""); break;
    case 14: git_commit_go(0); break;
    case 15: git_commit_go(1); break;
    case 16: git_amend_toggle(); break;
    case 17: G.git_nomsg = !G.git_nomsg; break;
    default: break;
    }
}
static char GW_DIR[PATH_MAX];
static void gw_poll(void *ctx) {
    (void)ctx;
    GW_PENDING = 0;
    git_poll();
}
static void gw_event(void *ctx) {
    (void)ctx;
    if (GW_PENDING) return;
    GW_PENDING = 1;
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 120 * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, gw_poll);
}
static void gw_cancel(void *ctx) { close((int)(intptr_t)ctx); }
void git_watch_sync(void) {
    const GitInfo *g = git_info();
    const char *gd = g->repo ? g->gitdir : "";
    if (!strcmp(gd, GW_DIR)) return;
    snprintf(GW_DIR, sizeof(GW_DIR), "%s", gd);
    for (int i = 0; i < 3; i++)
        if (GW[i]) { dispatch_source_cancel(GW[i]); dispatch_release(GW[i]); GW[i] = NULL; }
    static const char *const sub[3] = { "", "/refs/heads", "/logs" };
    for (int i = 0; i < 3 && *gd; i++) {
        char p[PATH_MAX];
        snprintf(p, sizeof(p), "%s%s", gd, sub[i]);
        int fd = open(p, O_EVTONLY);
        if (fd < 0) continue;
        dispatch_source_t s = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, (uintptr_t)fd, DISPATCH_VNODE_WRITE | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_EXTEND, dispatch_get_main_queue());
        if (!s) { close(fd); continue; }
        dispatch_set_context(s, (void *)(intptr_t)fd);
        dispatch_source_set_event_handler_f(s, gw_event);
        dispatch_source_set_cancel_handler_f(s, gw_cancel);
        dispatch_resume(s);
        GW[i] = s;
    }
}
