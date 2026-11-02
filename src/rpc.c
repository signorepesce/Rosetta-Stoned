#include "rpc.h"
#include <pthread.h>
#include <spawn.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <limits.h>
#include <stdatomic.h>
#include <strings.h>
extern char **environ;
extern void app_post_wakeup(void);
typedef struct QNode { struct QNode *next; RpcMsg m; } QNode;
struct Rpc {
    pid_t pid;
    int in_fd, out_fd;
    pthread_t th;
    pthread_mutex_t mu;
    QNode *qh, *qt;
    atomic_int alive;
    atomic_int refs;
};
static void rpc_unref(Rpc *r) {
    if (atomic_fetch_sub(&r->refs, 1) != 1) return;
    close(r->out_fd);
    QNode *q = r->qh;
    while (q) { QNode *n = q->next; json_arena_free(&q->m.arena); free(q); q = n; }
    pthread_mutex_destroy(&r->mu);
    free(r);
}
static int read_full(int fd, char *buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t k = read(fd, buf + got, n - got);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        got += (size_t)k;
    }
    return 0;
}
static int read_header(int fd, size_t *len) {
    char hdr[1024];
    size_t hl = 0;
    int ok = 0;
    while (hl < sizeof(hdr) - 1) {
        if (read_full(fd, hdr + hl, 1)) return -1;
        hl++;
        if (hl >= 4 && !memcmp(hdr + hl - 4, "\r\n\r\n", 4)) { ok = 1; break; }
    }
    if (!ok) return -1;
    hdr[hl] = 0;
    *len = 0;
    for (char *l = hdr; *l;) {
        if (!strncasecmp(l, "Content-Length:", 15)) *len = (size_t)strtoull(l + 15, NULL, 10);
        char *nl = strstr(l, "\r\n");
        if (!nl) break;
        l = nl + 2;
    }
    return *len && *len <= (512u << 20) ? 0 : -1;
}
static void *reader(void *arg) {
    Rpc *r = arg;
    size_t len;
    while (read_header(r->out_fd, &len) == 0) {
        char *body = xmalloc(len);
        double tr0 = now_ms();
        if (read_full(r->out_fd, body, len)) { free(body); break; }
        double tr1 = now_ms();
        QNode *q = xcalloc(1, sizeof(QNode));
        q->m.msg = json_parse(&q->m.arena, body, len);
        if (len > 100000 && getenv("PAP_TRACE_DAP")) fprintf(stderr, "[rpc] %zu bytes: read %.1f ms, parse %.1f ms\n", len, tr1 - tr0, now_ms() - tr1);
        free(body);
        if (!q->m.msg) { json_arena_free(&q->m.arena); free(q); continue; }
        pthread_mutex_lock(&r->mu);
        if (r->qt) r->qt->next = q; else r->qh = q;
        r->qt = q;
        pthread_mutex_unlock(&r->mu);
        app_post_wakeup();
    }
    atomic_store(&r->alive, 0);
    int st;
    waitpid(r->pid, &st, 0);
    app_post_wakeup();
    rpc_unref(r);
    return NULL;
}
int devtools_ok(void) {
    static int ok = -1;
    if (ok >= 0) return ok;
    char p[PATH_MAX];
    const char *env = getenv("DEVELOPER_DIR");
    ssize_t n = readlink("/var/db/xcode_select_link", p, sizeof(p) - 16);
    if (env && *env) snprintf(p, sizeof(p), "%s/usr/bin", env);
    else if (n > 0) { p[n] = 0; strlcat(p, "/usr/bin", sizeof(p)); }
    else snprintf(p, sizeof(p), "%s", access("/Applications/Xcode.app/Contents/Developer/usr/bin", X_OK) ? "/Library/Developer/CommandLineTools/usr/bin" : "/Applications/Xcode.app/Contents/Developer/usr/bin");
    ok = access(p, X_OK) == 0;
    return ok;
}
static int xcode_stub(const char *path) {
    struct stat a, b;
    return !devtools_ok() && !strncmp(path, "/usr/bin/", 9) && !stat(path, &a) && !stat("/usr/bin/clang", &b) && a.st_ino == b.st_ino && a.st_dev == b.st_dev;
}
int tool_resolve(const char *name, char *out, size_t cap) {
    if (strchr(name, '/')) { snprintf(out, cap, "%s", name); return access(out, X_OK) == 0 && !xcode_stub(out); }
    const char *path = getenv("PATH");
    const char *home = getenv("HOME");
    char extra[2048];
    snprintf(extra, sizeof(extra), "%s:/opt/homebrew/bin:/usr/local/bin:%s/.local/bin:%s/go/bin:%s/.cargo/bin",
             path ? path : "/usr/bin:/bin", home ? home : "", home ? home : "", home ? home : "");
    for (char *save = NULL, *d = strtok_r(extra, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
        snprintf(out, cap, "%s/%s", d, name);
        if (access(out, X_OK) == 0 && !xcode_stub(out)) return 1;
    }
    if (!devtools_ok()) return 0;
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "/usr/bin/xcrun -f %s 2>/dev/null", name);
    FILE *f = popen(cmd, "r");
    if (f) {
        int ok = fgets(out, (int)cap, f) != NULL;
        pclose(f);
        if (ok) {
            size_t l = strlen(out);
            while (l && (out[l - 1] == '\n' || out[l - 1] == '\r')) out[--l] = 0;
            if (l && access(out, X_OK) == 0) return 1;
        }
    }
    return 0;
}
Rpc *rpc_spawn(char *const argv[], const char *cwd, char *err, size_t errlen) {
    char exe[1024];
    if (!tool_resolve(argv[0], exe, sizeof(exe))) { snprintf(err, errlen, "%s not found", argv[0]); return NULL; }
    int in_p[2], out_p[2];
    if (pipe(in_p) || pipe(out_p)) { snprintf(err, errlen, "pipe: %s", strerror(errno)); return NULL; }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in_p[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out_p[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, in_p[1]);
    posix_spawn_file_actions_addclose(&fa, out_p[0]);
    if (cwd) posix_spawn_file_actions_addchdir_np(&fa, cwd);
    pid_t pid;
    int rc = posix_spawn(&pid, exe, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(in_p[0]);
    close(out_p[1]);
    if (rc) {
        close(in_p[1]); close(out_p[0]);
        snprintf(err, errlen, "%s: %s", exe, strerror(rc));
        return NULL;
    }
    fcntl(in_p[1], F_SETFD, FD_CLOEXEC);
    fcntl(out_p[0], F_SETFD, FD_CLOEXEC);
    signal(SIGPIPE, SIG_IGN);
    Rpc *r = xcalloc(1, sizeof(Rpc));
    r->pid = pid;
    r->in_fd = in_p[1];
    r->out_fd = out_p[0];
    pthread_mutex_init(&r->mu, NULL);
    atomic_init(&r->alive, 1);
    atomic_init(&r->refs, 2);
    pthread_create(&r->th, NULL, reader, r);
    pthread_detach(r->th);
    return r;
}
int rpc_send(Rpc *r, const char *json, size_t n) {
    if (!r || !atomic_load(&r->alive)) return -1;
    char hdr[64];
    int hl = snprintf(hdr, sizeof(hdr), "Content-Length: %zu\r\n\r\n", n);
    const char *parts[2] = { hdr, json };
    size_t lens[2] = { (size_t)hl, n };
    for (int k = 0; k < 2; k++) {
        size_t off = 0;
        while (off < lens[k]) {
            ssize_t w = write(r->in_fd, parts[k] + off, lens[k] - off);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return -1;
            off += (size_t)w;
        }
    }
    return 0;
}
int rpc_poll(Rpc *r, RpcMsg *out) {
    if (!r) return 0;
    pthread_mutex_lock(&r->mu);
    QNode *q = r->qh;
    if (q) { r->qh = q->next; if (!r->qh) r->qt = NULL; }
    pthread_mutex_unlock(&r->mu);
    if (!q) return 0;
    *out = q->m;
    free(q);
    return 1;
}
void rpc_msg_free(RpcMsg *m) { json_arena_free(&m->arena); m->msg = NULL; }
int rpc_alive(Rpc *r) { return r && atomic_load(&r->alive); }
int rpc_pid(Rpc *r) { return r ? r->pid : 0; }
void rpc_close(Rpc *r) {
    if (!r) return;
    close(r->in_fd);
    if (atomic_load(&r->alive)) kill(r->pid, SIGTERM);
    rpc_unref(r);
}
