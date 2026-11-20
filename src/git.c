#include "git.h"
#include "rpc.h"
#include <dispatch/dispatch.h>
#include <spawn.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
extern char **environ;
extern void app_post_wakeup(void);
typedef struct { char *s; size_t n, cap; } Buf;
typedef struct { int kind; char *dir, *a, *b; } Job;
typedef struct { GitInfo s; int act, err, commit; char result[1024]; } Pub;
static GitInfo GI;
static char DIR_[PATH_MAX];
static dispatch_queue_t Q;
static atomic_int CUR, PEND, CANCEL;
static char GITBIN[PATH_MAX];
static int HAVE = -1;
static struct timespec MT[5];
static char FBR[256], FPATH[PATH_MAX];
static int COMMITTED;
static const char *const NAMES[GA_COUNT] = { "Fetching", "Pulling", "Pushing", "Committing", "Committing and pushing", "Staging", "Unstaging",
                                              "Staging everything", "Unstaging everything", "Discarding changes", "Switching branch", "Creating branch",
                                              "Checking out", "Deleting branch", "Stashing", "Applying the stash", "Reverting", "Cherry-picking", "Merging",
                                              "Aborting", "Creating repository", "" };
static const char *const DONE[GA_COUNT] = { "Fetched", "Pulled", "Pushed", "Committed", "Committed and pushed", "Staged", "Unstaged",
                                             "Staged everything", "Unstaged everything", "Discarded the changes", "Switched branch", "Created branch",
                                             "Checked out", "Deleted branch", "Stashed the changes", "Applied the stash", "Reverted", "Cherry-picked", "Merged",
                                             "Aborted", "Repository created", "" };
const GitInfo *git_info(void) { return &GI; }
static void bput(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + n + 1) c *= 2;
        b->s = xrealloc(b->s, c);
        b->cap = c;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
static char **genv(void) {
    static char o0[] = "GIT_TERMINAL_PROMPT=0", o1[] = "GIT_OPTIONAL_LOCKS=0", o2[] = "GIT_EDITOR=:", o3[] = "GIT_SEQUENCE_EDITOR=:",
                o4[] = "GIT_PAGER=cat", o5[] = "PAGER=cat", o6[] = "SSH_ASKPASS_REQUIRE=never", o7[] = "LC_ALL=C";
    static char *const over[] = { o0, o1, o2, o3, o4, o5, o6, o7 };
    size_t n = 0;
    while (environ[n]) n++;
    char **e = xcalloc(n + PAP_COUNTOF(over) + 1, sizeof(char *));
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        int skip = 0;
        for (size_t j = 0; j < PAP_COUNTOF(over) && !skip; j++) skip = !strncmp(environ[i], over[j], (size_t)(strchr(over[j], '=') - over[j]) + 1);
        if (!skip) e[k++] = environ[i];
    }
    for (size_t j = 0; j < PAP_COUNTOF(over); j++) e[k++] = over[j];
    e[k] = NULL;
    return e;
}
static int gx(const char *cwd, const char *const *args, Buf *out, int merge_err) {
    int p[2];
    if (HAVE <= 0 || pipe(p) != 0) return -1;
    char *argv[48];
    int n = 0;
    argv[n++] = xstrdup(GITBIN);
    argv[n++] = xstrdup("-c");
    argv[n++] = xstrdup("color.ui=never");
    for (int i = 0; args[i] && n < 46; i++) argv[n++] = xstrdup(args[i]);
    argv[n] = NULL;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    if (merge_err) posix_spawn_file_actions_adddup2(&fa, p[1], 2);
    else posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    if (cwd && *cwd) posix_spawn_file_actions_addchdir_np(&fa, cwd);
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID | POSIX_SPAWN_CLOEXEC_DEFAULT);
    char **env = genv();
    pid_t pid = 0;
    int rc = posix_spawn(&pid, GITBIN, &fa, &at, argv, env);
    free(env);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    for (int i = 0; i < n; i++) free(argv[i]);
    close(p[1]);
    if (rc != 0) { close(p[0]); return -1; }
    atomic_store(&CUR, pid);
    char buf[16384];
    for (;;) {
        ssize_t r = read(p[0], buf, sizeof(buf));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        if (out && out->n < (64u << 20)) bput(out, buf, (size_t)r);
    }
    close(p[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    atomic_store(&CUR, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
}
static int gq(const char *cwd, const char *const *args) { return gx(cwd, args, NULL, 0); }
static void snap_free(GitInfo *s) {
    for (int i = 0; i < s->nfiles; i++) free(s->files[i].path);
    for (int i = 0; i < s->nlog; i++) { free(s->log[i].par); free(s->log[i].refs); free(s->log[i].subject); free(s->log[i].author); }
    for (int i = 0; i < s->nbr; i++) { free(s->br[i].name); free(s->br[i].urem); free(s->br[i].uref); }
    for (int i = 0; i < s->nstash; i++) free(s->stash[i]);
    for (int i = 0; i < s->nblk; i++) free(s->blk[i]);
    free(s->stash);
    free(s->blk);
    s->blk = NULL;
    s->nblk = 0;
    free(s->files);
    free(s->log);
    free(s->br);
    s->files = NULL;
    s->log = NULL;
    s->br = NULL;
    s->stash = NULL;
    s->nfiles = s->nlog = s->nbr = s->nstash = 0;
}
static void parse_head(GitInfo *s, const char *h) {
    if (!strncmp(h, "No commits yet on ", 18)) { snprintf(s->branch, sizeof(s->branch), "%s", h + 18); return; }
    if (!strncmp(h, "HEAD (no branch)", 16)) { s->detached = 1; snprintf(s->branch, sizeof(s->branch), "detached HEAD"); return; }
    const char *dots = strstr(h, "..."), *sp = strchr(h, ' ');
    size_t bl = dots ? (size_t)(dots - h) : sp ? (size_t)(sp - h) : strlen(h);
    snprintf(s->branch, sizeof(s->branch), "%.*s", (int)PAP_MIN(bl, 255u), h);
    if (dots) {
        const char *u = dots + 3, *e = strchr(u, ' ');
        snprintf(s->upstream, sizeof(s->upstream), "%.*s", (int)PAP_MIN(e ? (size_t)(e - u) : strlen(u), 255u), u);
    }
    const char *a = strstr(h, "ahead "), *b = strstr(h, "behind ");
    if (a) s->ahead = atoi(a + 6);
    if (b) s->behind = atoi(b + 7);
}
static void parse_status(GitInfo *s, Buf *b) {
    int cap = 0;
    for (size_t i = 0; i < b->n;) {
        const char *e = b->s + i;
        size_t l = strlen(e);
        i += l + 1;
        if (!strncmp(e, "## ", 3)) { parse_head(s, e + 3); continue; }
        if (l < 4) continue;
        PAP_GROW(s->files, cap, s->nfiles + 1);
        s->files[s->nfiles++] = (GitFile){ e[0], e[1], xstrdup(e + 3) };
        if ((e[0] == 'R' || e[0] == 'C') && i < b->n) i += strlen(b->s + i) + 1;
    }
}
static int lane_find(char L[][41], int nl, const char *h) {
    for (int j = 0; j < nl; j++)
        if (L[j][0] && !strcmp(L[j], h)) return j;
    return -1;
}
static int lane_free(char L[][41], int nl, int not) {
    for (int j = 0; j < nl; j++)
        if (!L[j][0] && j != not) return j;
    return PAP_MIN(nl, GIT_LANES - 1);
}
static void seg(GitCommit *g, int a, int b, int k) {
    if (g->nseg < GIT_SEGS) g->seg[g->nseg++] = (GitSeg){ (signed char)a, (signed char)b, (signed char)k };
}
static void layout(GitInfo *s) {
    static char L[GIT_LANES][41], T[GIT_LANES][41];
    memset(L, 0, sizeof(L));
    int nl = 0, mx = 0;
    for (int i = 0; i < s->nlog; i++) {
        GitCommit *g = &s->log[i];
        memcpy(T, L, sizeof(L));
        int nt = nl, col = lane_find(L, nl, g->hash);
        if (col < 0) col = lane_free(L, nl, -1);
        g->col = col;
        for (int j = 0; j < nt; j++)
            if (T[j][0] && !strcmp(T[j], g->hash)) { seg(g, j, col, 1); L[j][0] = 0; }
        char ps[8][41];
        int np = 0;
        for (const char *p = g->par; p && *p && np < 8;) {
            while (*p == ' ') p++;
            size_t k = strcspn(p, " ");
            if (!k) break;
            snprintf(ps[np++], 41, "%.*s", (int)PAP_MIN(k, 40u), p);
            p += k;
        }
        nl = PAP_MAX(nl, col + 1);
        if (np) { snprintf(L[col], 41, "%s", ps[0]); seg(g, col, col, 2); }
        for (int q = 1; q < np; q++) {
            int k = lane_find(L, nl, ps[q]);
            if (k < 0) { k = lane_free(L, nl, col); snprintf(L[k], 41, "%s", ps[q]); nl = PAP_MAX(nl, k + 1); }
            seg(g, col, k, 2);
        }
        for (int j = 0; j < nt; j++)
            if (T[j][0] && strcmp(T[j], g->hash)) seg(g, j, j, 0);
        mx = PAP_MAX(mx, nl);
        while (nl > 0 && !L[nl - 1][0]) nl--;
    }
    s->lanes = PAP_MAX(mx, 1);
}
static void parse_log(GitInfo *s, Buf *b) {
    int cap = 0;
    for (size_t i = 0; i < b->n;) {
        char *e = b->s + i;
        size_t l = strlen(e);
        i += l + 1;
        char *f[6] = { 0 };
        int nf = 0;
        for (char *p = e; nf < 6;) {
            f[nf++] = p;
            char *x = strchr(p, '\x01');
            if (!x) break;
            *x = 0;
            p = x + 1;
        }
        if (nf < 6 || strlen(f[0]) < 7) continue;
        PAP_GROW(s->log, cap, s->nlog + 1);
        GitCommit *g = &s->log[s->nlog++];
        memset(g, 0, sizeof(*g));
        snprintf(g->hash, sizeof(g->hash), "%s", f[0]);
        g->par = xstrdup(f[1]);
        g->refs = xstrdup(f[2]);
        g->subject = xstrdup(f[3]);
        g->author = xstrdup(f[4]);
        g->t = atoll(f[5]);
        g->head = !strncmp(f[2], "HEAD", 4);
    }
    layout(s);
}
static void parse_refs(GitInfo *s, Buf *b) {
    int cap = 0;
    for (char *p = b->s; p && *p;) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        char *a = strchr(p, '\x01'), *c = a ? strchr(a + 1, '\x01') : NULL, *u = c ? strchr(c + 1, '\x01') : NULL, *v = u ? strchr(u + 1, '\x01') : NULL;
        if (a && c && u && v) {
            *a = 0;
            *c = 0;
            *u = 0;
            *v = 0;
            size_t rl = strlen(c + 1);
            if (!(rl > 5 && !strcmp(c + 1 + rl - 5, "/HEAD"))) {
                PAP_GROW(s->br, cap, s->nbr + 1);
                s->br[s->nbr++] = (GitBranch){ xstrdup(a + 1), xstrdup(u + 1), xstrdup(v + 1), !strncmp(c + 1, "refs/remotes/", 13), p[0] == '*' };
            }
        }
        p = nl ? nl + 1 : NULL;
    }
}
static int exists(const char *dir, const char *name) {
    char p[PATH_MAX];
    struct stat st;
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    return stat(p, &st) == 0;
}
static void load(GitInfo *s, const char *dir) {
    memset(s, 0, sizeof(*s));
    if (HAVE < 0) HAVE = tool_resolve("git", GITBIN, sizeof(GITBIN));
    s->have_git = HAVE > 0;
    if (!s->have_git || !dir || !*dir) return;
    Buf b = { 0 };
    static const char *const a1[] = { "rev-parse", "--show-toplevel", "--absolute-git-dir", NULL };
    if (gx(dir, a1, &b, 0) != 0 || !b.s) { free(b.s); return; }
    char *nl = strchr(b.s, '\n');
    if (!nl) { free(b.s); return; }
    *nl = 0;
    snprintf(s->root, sizeof(s->root), "%s", b.s);
    snprintf(s->gitdir, sizeof(s->gitdir), "%.*s", (int)strcspn(nl + 1, "\n"), nl + 1);
    s->repo = 1;
    b.n = 0;
    static const char *const a2[] = { "status", "--porcelain=v1", "-b", "-z", NULL };
    if (gx(s->root, a2, &b, 0) == 0 && b.s) parse_status(s, &b);
    b.n = 0;
    snprintf(s->fbranch, sizeof(s->fbranch), "%s", FBR);
    snprintf(s->fpath, sizeof(s->fpath), "%s", FPATH);
    const char *a3[] = { "log", FBR[0] ? FBR : "--all", "--date-order", "-n", "400", "-z", "--pretty=format:%H%x01%P%x01%D%x01%s%x01%an%x01%at", FPATH[0] ? "--" : NULL, FPATH, NULL };
    if (gx(s->root, a3, &b, 0) == 0 && b.s) parse_log(s, &b);
    b.n = 0;
    static const char *const a4[] = { "for-each-ref", "--format=%(HEAD)%01%(refname:short)%01%(refname)%01%(upstream:remotename)%01%(upstream:remoteref)", "refs/heads", "refs/remotes", NULL };
    if (gx(s->root, a4, &b, 0) == 0 && b.s) parse_refs(s, &b);
    b.n = 0;
    if (b.s) b.s[0] = 0;
    static const char *const a5[] = { "stash", "list", "--format=%gd: %s", NULL };
    int sc = 0;
    if (gx(s->root, a5, &b, 0) == 0 && b.s)
        for (char *p = b.s; *p && s->nstash < 200;) {
            size_t l = strcspn(p, "\n");
            PAP_GROW(s->stash, sc, s->nstash + 1);
            s->stash[s->nstash] = xcalloc(l + 1, 1);
            memcpy(s->stash[s->nstash++], p, l);
            p += l + (p[l] == '\n');
        }
    s->merging = exists(s->gitdir, "MERGE_HEAD") || exists(s->gitdir, "rebase-merge") || exists(s->gitdir, "rebase-apply") ||
                 exists(s->gitdir, "CHERRY_PICK_HEAD") || exists(s->gitdir, "REVERT_HEAD");
    free(b.s);
}
static void publish(void *arg) {
    Pub *p = arg;
    int busy = GI.busy, err = GI.err;
    uint64_t gen = GI.gen, done = GI.done;
    int commits = GI.commits;
    char op[96], res[1024], **blk = GI.blk;
    int nblk = GI.nblk, bsame = GI.blk_same;
    memcpy(op, GI.op, sizeof(op));
    memcpy(res, GI.result, sizeof(res));
    if (p->act < 0) GI.nblk = 0;
    snap_free(&GI);
    GI = p->s;
    if (p->act < 0) { GI.blk = blk; GI.nblk = nblk; GI.blk_same = bsame; }
    GI.busy = busy;
    GI.err = err;
    GI.gen = gen + 1;
    GI.done = done + (p->act >= 0);
    GI.commits = commits + p->commit;
    GI.loaded = 1;
    memcpy(GI.op, op, sizeof(op));
    memcpy(GI.result, res, sizeof(res));
    if (p->act >= 0) {
        GI.busy = PAP_MAX(0, GI.busy - 1);
        GI.err = p->err;
        memcpy(GI.result, p->result, sizeof(GI.result));
    }
    free(p);
    app_post_wakeup();
}
static void job_reload(void *arg) {
    atomic_store(&PEND, 0);
    Pub *p = xcalloc(1, sizeof(Pub));
    load(&p->s, arg);
    p->act = -1;
    free(arg);
    dispatch_async_f(dispatch_get_main_queue(), p, publish);
}
static dispatch_queue_t queue(void) {
    if (!Q) Q = dispatch_queue_create("rosetta.git.ops", DISPATCH_QUEUE_SERIAL);
    return Q;
}
void git_reload(void) {
    if (atomic_exchange(&PEND, 1)) return;
    dispatch_async_f(queue(), xstrdup(DIR_), job_reload);
}
void git_set_dir(const char *dir) {
    if (!dir || !strcmp(dir, DIR_)) return;
    snprintf(DIR_, sizeof(DIR_), "%s", dir);
    memset(MT, 0, sizeof(MT));
    git_reload();
}
void git_poll(void) {
    static const char *const names[5] = { "HEAD", "index", "logs/HEAD", "FETCH_HEAD", "refs/stash" };
    static double last;
    if (!DIR_[0]) return;
    if (!GI.repo) {
        if (now_ms() - last < 2000) return;
        last = now_ms();
        if (exists(DIR_, ".git")) git_reload();
        return;
    }
    int ch = 0;
    for (int i = 0; i < 5; i++) {
        char p[PATH_MAX];
        struct stat st;
        snprintf(p, sizeof(p), "%s/%s", GI.gitdir, names[i]);
        struct timespec t = stat(p, &st) == 0 ? st.st_mtimespec : (struct timespec){ 0, 0 };
        if (t.tv_sec != MT[i].tv_sec || t.tv_nsec != MT[i].tv_nsec) { ch = 1; MT[i] = t; }
    }
    if (ch) git_reload();
}
static int push(const char *root, Buf *out, int force, const char *only) {
    static const char *const q[] = { "rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{u}", NULL };
    if (!only && gq(root, q) == 0) {
        const char *v[] = { "push", force ? "--force-with-lease" : NULL, NULL };
        return gx(root, v, out, 1);
    }
    Buf r = { 0 }, h = { 0 };
    static const char *const q2[] = { "remote", NULL }, *const q3[] = { "symbolic-ref", "--short", "HEAD", NULL };
    gx(root, q2, &r, 0);
    if (!only) gx(root, q3, &h, 0);
    char rem[256] = "", br[256] = "";
    const char *pick = r.s;
    for (const char *p = r.s; p && *p;) {
        size_t l = strcspn(p, "\n");
        if (l == 6 && !strncmp(p, "origin", 6)) { pick = p; break; }
        p += l + (p[l] == '\n');
    }
    if (pick) snprintf(rem, sizeof(rem), "%.*s", (int)strcspn(pick, "\n"), pick);
    if (only) snprintf(br, sizeof(br), "%s", only);
    else if (h.s) snprintf(br, sizeof(br), "%.*s", (int)strcspn(h.s, "\n"), h.s);
    free(r.s);
    free(h.s);
    if (!rem[0]) { static const char m[] = "fatal: this repository has no remote — add one with: git remote add origin <url>\n"; bput(out, m, sizeof(m) - 1); return 1; }
    if (!br[0]) { static const char m[] = "fatal: not on a branch — create one first\n"; bput(out, m, sizeof(m) - 1); return 1; }
    const char *v[] = { "push", "-u", rem, br, NULL };
    return gx(root, v, out, 1);
}
static int raw(const char *root, const char *a, Buf *out) {
    char *s = xstrdup(a ? a : ""), *v[40];
    int rc = 0;
    for (char *cmd = s, *nx; cmd && rc == 0; cmd = nx) {
        nx = strchr(cmd, '\x1e');
        if (nx) *nx++ = 0;
        int n = 0;
        for (char *p = cmd; p && n < 39; ) {
            v[n++] = p;
            p = strchr(p, '\x1f');
            if (p) *p++ = 0;
        }
        v[n] = NULL;
        rc = gx(root, (const char *const *)v, out, 1);
    }
    free(s);
    return rc;
}
static int run_act(const char *root, int kind, const char *a, const char *b, Buf *out) {
    switch (kind) {
    case GA_FETCH: { static const char *const v[] = { "fetch", "--all", "--prune", NULL }; return gx(root, v, out, 1); }
    case GA_PULL: {
        static const char *const q1[] = { "config", "--get", "pull.rebase", NULL }, *const q2[] = { "config", "--get", "pull.ff", NULL };
        static const char *const v[] = { "pull", "--no-edit", NULL }, *const w[] = { "pull", "--no-edit", "--no-rebase", NULL }, *const r[] = { "pull", "--no-edit", "--rebase", NULL };
        return gx(root, b && *b == 'r' ? r : b && *b == 'm' ? w : gq(root, q1) == 0 || gq(root, q2) == 0 ? v : w, out, 1);
    }
    case GA_PUSH: return push(root, out, b && *b == 'f', a && *a ? a : NULL);
    case GA_COMMIT:
    case GA_COMMIT_PUSH: {
        static const char *const q[] = { "diff", "--cached", "--quiet", NULL };
        int amend = b && strchr(b, 'a'), empty = !a || !*a, all = !amend && gq(root, q) != 1;
        const char *v[8] = { "commit" };
        int n = 1;
        if (all) v[n++] = "-a";
        if (amend) v[n++] = "--amend";
        if (empty) v[n++] = "--allow-empty-message";
        v[n++] = "-m";
        v[n++] = a ? a : "";
        int rc = gx(root, v, out, 1);
        COMMITTED = rc == 0;
        return rc == 0 && kind == GA_COMMIT_PUSH ? push(root, out, 0, NULL) : rc;
    }
    case GA_STAGE: { const char *v[] = { "add", "-A", "--", a, NULL }; return gx(root, v, out, 1); }
    case GA_UNSTAGE: {
        const char *v[] = { "restore", "--staged", "--", a, NULL }, *w[] = { "rm", "--cached", "-r", "-q", "--", a, NULL };
        return gx(root, v, NULL, 0) == 0 ? 0 : gx(root, w, out, 1);
    }
    case GA_STAGE_ALL: { static const char *const v[] = { "add", "-A", NULL }; return gx(root, v, out, 1); }
    case GA_UNSTAGE_ALL: {
        static const char *const v[] = { "reset", "-q", NULL }, *const w[] = { "rm", "--cached", "-r", "-q", ".", NULL };
        return gx(root, v, NULL, 0) == 0 ? 0 : gx(root, w, out, 1);
    }
    case GA_DISCARD: {
        if (b && *b == 'A') { const char *v[] = { "rm", "--cached", "-q", "--ignore-unmatch", "--", a, NULL }; return gx(root, v, out, 1); }
        if (b && *b == '?') return 0;
        const char *v[] = { "restore", "--staged", "--worktree", "--source=HEAD", "--", a, NULL };
        return gx(root, v, out, 1);
    }
    case GA_SWITCH: {
        const char *v[] = { "switch", a, NULL }, *w[] = { "switch", "--track", a, NULL };
        return gx(root, b && *b == 'r' ? w : v, out, 1);
    }
    case GA_NEW_BRANCH: { const char *v[] = { "switch", "-c", a, b, NULL }; return gx(root, v, out, 1); }
    case GA_CHECKOUT: { const char *v[] = { "switch", "--detach", a, NULL }; return gx(root, v, out, 1); }
    case GA_DEL_BRANCH: { const char *v[] = { "branch", b && *b == 'D' ? "-D" : "-d", a, NULL }; return gx(root, v, out, 1); }
    case GA_STASH: { const char *v[] = { "stash", "push", "--include-untracked", a && *a ? "-m" : NULL, a, NULL }; return gx(root, v, out, 1); }
    case GA_POP: { const char *v[] = { "stash", b ? b : "pop", a, NULL }; return gx(root, v, out, 1); }
    case GA_REVERT: { const char *v[] = { "revert", "--no-edit", a, NULL }; return gx(root, v, out, 1); }
    case GA_CHERRY: { const char *v[] = { "cherry-pick", "--allow-empty-message", a, NULL }; return gx(root, v, out, 1); }
    case GA_MERGE: { const char *v[] = { "merge", "--no-edit", a, NULL }; return gx(root, v, out, 1); }
    case GA_ABORT: {
        Buf g = { 0 };
        static const char *const q[] = { "rev-parse", "--absolute-git-dir", NULL };
        gx(root, q, &g, 0);
        char gd[PATH_MAX] = "";
        if (g.s) snprintf(gd, sizeof(gd), "%.*s", (int)strcspn(g.s, "\n"), g.s);
        free(g.s);
        const char *what = exists(gd, "rebase-merge") || exists(gd, "rebase-apply") ? "rebase" : exists(gd, "CHERRY_PICK_HEAD") ? "cherry-pick" : exists(gd, "REVERT_HEAD") ? "revert" : "merge";
        const char *v[] = { what, "--abort", NULL };
        return gx(root, v, out, 1);
    }
    case GA_INIT: { static const char *const v[] = { "init", NULL }; return gx(root, v, out, 1); }
    case GA_RAW: return raw(root, a, out);
    default: return -1;
    }
}
static void summarize(int kind, int rc, const Buf *out, char *res, size_t cap, const char *b) {
    const char *s = out->s ? out->s : "", *dn = kind == GA_RAW && b && strchr(b, '\x1f') ? strchr(b, '\x1f') + 1 : DONE[kind];
    if (rc == -1) { snprintf(res, cap, "git could not be started"); return; }
    if (rc == 0) {
        const char *c = kind == GA_COMMIT || kind == GA_COMMIT_PUSH ? strchr(s, ']') : NULL, *o = strchr(s, '[');
        if (kind == GA_PULL && strstr(s, "Already up to date")) snprintf(res, cap, "Already up to date");
        else if (c && o && c > o && c - o < 80) snprintf(res, cap, "%s · %.*s", dn, (int)(c - o - 1), o + 1);
        else snprintf(res, cap, "%s", dn);
        return;
    }
    if (kind == GA_PUSH || kind == GA_COMMIT_PUSH) {
        if (strstr(s, "[rejected]") || strstr(s, "fetch first") || strstr(s, "non-fast-forward")) { snprintf(res, cap, "Push rejected — the remote has new commits: Pull first, then Push"); return; }
    }
    if (strstr(s, "CONFLICT")) { snprintf(res, cap, "Conflicts — fix the files marked U, stage them and commit, or Abort"); return; }
    const char *best = NULL, *last = NULL;
    for (const char *p = s; *p;) {
        size_t l = strcspn(p, "\n");
        if (l && !best && (!strncmp(p, "fatal: ", 7) || !strncmp(p, "error: ", 7))) best = p;
        if (l && strncmp(p, "hint:", 5)) last = p;
        p += l + (p[l] == '\n');
    }
    const char *m = best ? best : last ? last : "failed";
    if (!strncmp(m, "fatal: ", 7) || !strncmp(m, "error: ", 7)) m += 7;
    snprintf(res, cap, "%.*s", (int)strcspn(m, "\n"), m);
    if (atomic_exchange(&CANCEL, 0)) snprintf(res, cap, "Cancelled");
}
static char **blocked(const char *root, const Job *j, const Buf *out, int *n, int *same) {
    const char *s = out->s ? strstr(out->s, "untracked working tree files would be overwritten by") : NULL;
    char **f = NULL;
    int cap = 0;
    *n = 0;
    *same = 1;
    for (const char *p = s ? strchr(s, '\n') : NULL; p && p[1] == '\t' && *n < 400; p = strchr(p + 1, '\n')) {
        size_t l = strcspn(p + 2, "\n");
        PAP_GROW(f, cap, *n + 1);
        f[*n] = xcalloc(l + 1, 1);
        memcpy(f[*n], p + 2, l);
        (*n)++;
    }
    const char *rev = (j->kind == GA_MERGE || j->kind == GA_SWITCH || j->kind == GA_CHERRY) && j->a ? j->a : "FETCH_HEAD";
    for (int k = 0; k < *n && *same; k += 40) {
        const char *ha[44] = { "hash-object", "--" }, *ra[44] = { "rev-parse" };
        char spec[40][PATH_MAX + 64];
        int m = PAP_MIN(40, *n - k);
        for (int i = 0; i < m; i++) {
            snprintf(spec[i], sizeof(spec[i]), "%s:%s", rev, f[k + i]);
            ha[2 + i] = f[k + i];
            ra[1 + i] = spec[i];
        }
        Buf a = { 0 }, b = { 0 };
        *same = gx(root, ha, &a, 0) == 0 && gx(root, ra, &b, 0) == 0 && a.s && b.s && !strcmp(a.s, b.s);
        free(a.s);
        free(b.s);
    }
    return f;
}
static void job_act(void *arg) {
    Job *j = arg;
    Buf out = { 0 };
    Pub *p = xcalloc(1, sizeof(Pub));
    if (HAVE < 0) HAVE = tool_resolve("git", GITBIN, sizeof(GITBIN));
    char root[PATH_MAX];
    snprintf(root, sizeof(root), "%s", j->dir);
    if (j->kind != GA_INIT) {
        Buf r = { 0 };
        static const char *const q[] = { "rev-parse", "--show-toplevel", NULL };
        if (gx(j->dir, q, &r, 0) == 0 && r.s) snprintf(root, sizeof(root), "%.*s", (int)strcspn(r.s, "\n"), r.s);
        free(r.s);
    }
    atomic_store(&CANCEL, 0);
    COMMITTED = 0;
    int rc = run_act(root, j->kind, j->a, j->b, &out);
    p->commit = COMMITTED;
    summarize(j->kind, rc, &out, p->result, sizeof(p->result), j->b);
    p->err = rc != 0;
    p->act = j->kind;
    int nb = 0, same = 0;
    char **bl = rc ? blocked(root, j, &out, &nb, &same) : NULL;
    if (nb) snprintf(p->result, sizeof(p->result), "%d untracked file%s in the way", nb, nb == 1 ? " is" : "s are");
    free(out.s);
    atomic_store(&PEND, 0);
    load(&p->s, j->dir);
    p->s.blk = bl;
    p->s.nblk = nb;
    p->s.blk_same = same;
    free(j->dir);
    free(j->a);
    free(j->b);
    free(j);
    dispatch_async_f(dispatch_get_main_queue(), p, publish);
}
int git_act(int kind, const char *a, const char *b) {
    if (kind < 0 || kind >= GA_COUNT || !DIR_[0]) return 0;
    Job *j = xcalloc(1, sizeof(Job));
    j->kind = kind;
    j->dir = xstrdup(kind == GA_INIT || !GI.root[0] ? DIR_ : GI.root);
    j->a = a ? xstrdup(a) : NULL;
    j->b = b ? xstrdup(b) : NULL;
    GI.busy++;
    if (kind == GA_RAW && b) snprintf(GI.op, sizeof(GI.op), "%.*s…", (int)strcspn(b, "\x1f"), b);
    else snprintf(GI.op, sizeof(GI.op), "%s…", NAMES[kind]);
    GI.result[0] = 0;
    GI.err = 0;
    dispatch_async_f(queue(), j, job_act);
    return 1;
}
static void set_filter(void *arg) {
    char *s = arg, *p = strchr(s, '\x1f');
    if (p) *p++ = 0;
    snprintf(FBR, sizeof(FBR), "%s", s);
    snprintf(FPATH, sizeof(FPATH), "%s", p ? p : "");
    free(s);
}
void git_filter(const char *branch, const char *path) {
    char *s = xcalloc(1, 300 + PATH_MAX);
    snprintf(s, 300 + PATH_MAX, "%.255s\x1f%s", branch ? branch : GI.fbranch, path ? path : GI.fpath);
    dispatch_async_f(queue(), s, set_filter);
    atomic_store(&PEND, 1);
    dispatch_async_f(queue(), xstrdup(DIR_), job_reload);
}
void git_cancel(void) {
    int pid = atomic_load(&CUR);
    if (pid > 1 && GI.busy) { atomic_store(&CANCEL, 1); kill(-pid, SIGKILL); kill(pid, SIGKILL); }
}
