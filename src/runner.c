#include "runner.h"
#include "dap.h"
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <util.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <dispatch/dispatch.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include "reap.h"
extern char **environ;
extern void app_post_wakeup(void);
#define CON_MAX (16u << 20)
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static Term *RT, *LT, *ST;
static int TROWS = 24, TCOLS = 100;
static struct { int fd; pid_t pid; int slave; } I = { -1, 0, -1 };
static struct { int fd; pid_t pid; int alive; char cwd[1024]; } SH = { -1, 0, 0, "" };
static void rt_reply(void *ctx, const char *s, size_t n);
static rlim_t proc_cap(int base);
static void child_limit(rlim_t cap);
static void sh_reply(void *ctx, const char *s, size_t n);
Term *run_term(void) {
    if (!RT) { RT = term_new(TROWS, TCOLS); term_set_reply(RT, rt_reply, NULL); }
    return RT;
}
Term *lldb_term(void) {
    if (!LT) LT = term_new(TROWS, TCOLS);
    return LT;
}
Term *shell_term(void) {
    if (!ST) { ST = term_new(TROWS, TCOLS); term_set_reply(ST, sh_reply, NULL); }
    return ST;
}
static void term_note(Term *t, const char *sgr, const char *s, size_t n) {
    term_lock(t);
    int r, c, v;
    term_cursor(t, &r, &c, &v);
    if (c > 0) term_feed(t, "\r\n", 2);
    if (sgr) term_feed(t, sgr, strlen(sgr));
    term_feed_text(t, s, n);
    if (sgr) term_feed(t, "\x1b[0m", 4);
    term_unlock(t);
}
static char *cbuf;
static uint64_t clen, ccap, cbase, cgen;
static int esc_state;
static struct {
    pid_t pid;
    int fd;
    int state;
    int dbg;
    pid_t inferior;
    double t0;
    char title[256];
    char line[4096];
    int linelen;
    char loc_file[1024];
    int loc_line, loc_col;
    int loc_new;
    int quit_sent;
    int exit_new, exit_code;
    double abort_ms;
} R = { .fd = -1 };
static void con_raw_locked(const char *s, size_t n) {
    if (clen + n > ccap) {
        uint64_t nc = ccap ? ccap : 65536;
        while (nc < clen + n) nc *= 2;
        cbuf = xrealloc(cbuf, nc);
        ccap = nc;
    }
    memcpy(cbuf + clen, s, n);
    clen += n;
    if (clen > CON_MAX) {
        uint64_t cut = clen / 2;
        while (cut < clen && cbuf[cut - 1] != '\n') cut++;
        memmove(cbuf, cbuf + cut, clen - cut);
        clen -= cut;
        cbase += cut;
    }
    cgen++;
}
static size_t filter(const char *s, size_t n, char *out) {
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (esc_state) {
        case 0:
            if (c == 0x1b) esc_state = 1;
            else if (c == '\r' || c == 0x07) {}
            else if (c == '\b') { if (o && out[o - 1] != '\n') o--; }
            else if (c < 0x20 && c != '\n' && c != '\t') {}
            else out[o++] = (char)c;
            break;
        case 1: esc_state = c == '[' ? 2 : c == ']' ? 3 : 0; break;
        case 2: if (c >= 0x40 && c <= 0x7e) esc_state = 0; break;
        case 3: if (c == 0x07) esc_state = 0; else if (c == 0x1b) esc_state = 4; break;
        default: esc_state = 0; break;
        }
    }
    return o;
}
void con_append(const char *s, size_t n) {
    pthread_mutex_lock(&mu);
    con_raw_locked(s, n);
    Term *t = run_term();
    term_lock(t);
    term_feed_text(t, s, n);
    term_unlock(t);
    pthread_mutex_unlock(&mu);
}
void con_note(const char *sgr, const char *fmt, ...) {
    char tmp[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    n = PAP_MIN(n, (int)sizeof(tmp) - 1);
    pthread_mutex_lock(&mu);
    con_raw_locked(tmp, (size_t)n);
    const char *s = tmp;
    while (*s == '\n') s++;
    term_note(run_term(), sgr, s, strlen(s));
    pthread_mutex_unlock(&mu);
}
void lldb_printf(const char *fmt, ...) {
    char tmp[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    Term *t = lldb_term();
    term_lock(t);
    term_feed_text(t, tmp, (size_t)PAP_MIN(n, (int)sizeof(tmp) - 1));
    term_unlock(t);
    app_post_wakeup();
}
void con_printf(const char *fmt, ...) {
    char tmp[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) con_append(tmp, (size_t)PAP_MIN(n, (int)sizeof(tmp) - 1));
}
void con_clear(void) {
    pthread_mutex_lock(&mu);
    cbase += clen;
    clen = 0;
    cgen++;
    Term *t = run_term();
    term_lock(t);
    term_reset(t);
    term_unlock(t);
    pthread_mutex_unlock(&mu);
}
uint64_t con_end(void) {
    pthread_mutex_lock(&mu);
    uint64_t e = cbase + clen;
    pthread_mutex_unlock(&mu);
    return e;
}
char *con_copy_from(uint64_t from, size_t *n) {
    pthread_mutex_lock(&mu);
    if (from < cbase) from = cbase;
    uint64_t rel = from - cbase;
    if (rel > clen) rel = clen;
    size_t k = (size_t)(clen - rel);
    char *s = xmalloc(k + 1);
    memcpy(s, cbuf + rel, k);
    s[k] = 0;
    pthread_mutex_unlock(&mu);
    *n = k;
    return s;
}
static void send_locked(const char *s) {
    if (R.fd >= 0) { ssize_t w = write(R.fd, s, strlen(s)); (void)w; }
}
static void set_loc(const char *f, size_t fl, int line, int col) {
    if (fl >= sizeof(R.loc_file)) fl = sizeof(R.loc_file) - 1;
    memcpy(R.loc_file, f, fl);
    R.loc_file[fl] = 0;
    R.loc_line = line;
    R.loc_col = col;
    R.loc_new = 1;
}
static void parse_line(const char *l, int n) {
    (void)n;
    for (;;) {
        while (*l == ' ' || *l == '*') l++;
        if (!strncmp(l, "(lldb) ", 7)) l += 7;
        else break;
    }
    if (R.dbg == DBG_LLDB) {
        if (!strncmp(l, "Process ", 8)) {
            char *e;
            long pid = strtol(l + 8, &e, 10);
            if (e != l + 8) {
                if (!strncmp(e, " stopped", 8)) { R.state = RS_PAUSED; R.inferior = (pid_t)pid; }
                else if (!strncmp(e, " resuming", 9) || !strncmp(e, " launched", 9)) { R.state = RS_RUNNING; R.inferior = (pid_t)pid; }
                else if (!strncmp(e, " exited", 7) && !R.quit_sent) { R.inferior = 0; R.quit_sent = 1; send_locked("quit\n"); }
            }
        }
        const char *f = strstr(l, "frame #0:");
        if (f) {
            const char *at = strstr(f, " at ");
            if (at) {
                at += 4;
                const char *colon = strchr(at, ':');
                if (colon && colon[1] >= '0' && colon[1] <= '9') {
                    char *e2;
                    long ln = strtol(colon + 1, &e2, 10);
                    int cl = (*e2 == ':' && e2[1] >= '0' && e2[1] <= '9') ? atoi(e2 + 1) - 1 : -1;
                    set_loc(at, (size_t)(colon - at), (int)ln, cl);
                }
            }
        }
    }
}
static void parse_chunk(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') {
            R.line[R.linelen] = 0;
            parse_line(R.line, R.linelen);
            R.linelen = 0;
        } else if (R.linelen < (int)sizeof(R.line) - 1) {
            R.line[R.linelen++] = s[i];
        }
    }
    R.line[R.linelen] = 0;
}
static const char *sig_name(int s) {
    switch (s) {
    case SIGSEGV: return "SIGSEGV (invalid memory access)";
    case SIGBUS: return "SIGBUS (invalid memory access)";
    case SIGABRT: return "SIGABRT (abort, failed assert or sanitizer)";
    case SIGFPE: return "SIGFPE (arithmetic error, e.g. division by zero)";
    case SIGILL: return "SIGILL (illegal instruction)";
    case SIGTRAP: return "SIGTRAP (trap)";
    case SIGTERM: return "SIGTERM";
    case SIGKILL: return "SIGKILL";
    case SIGINT: return "SIGINT (Ctrl-C)";
    default: return NULL;
    }
}
static char FIXBUF[32768], CARRY[4096];
static size_t FIXN, CARRYN;
static int fix_prefix(const char *b, size_t n) {
    size_t j = 0;
    while (j < n && b[j] == 0x1b) {
        j++;
        if (j < n && b[j] == '[') {
            j++;
            while (j < n && !(b[j] >= 0x40 && b[j] <= 0x7e)) j++;
            if (j < n) j++;
        }
    }
    return j >= n || !memcmp(b + j, "fix-it:\"", PAP_MIN(n - j, (size_t)8));
}
static size_t take_fixits(char *b, size_t n, int eof) {
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && b[e] != '\n') e++;
        if (e == n && !eof && n - i < sizeof(CARRY) && fix_prefix(b + i, n - i)) {
            memcpy(CARRY, b + i, n - i);
            CARRYN = n - i;
            break;
        }
        if (e < n) e++;
        size_t j = i;
        while (j + 1 < e && b[j] == 0x1b && b[j + 1] == '[') {
            j += 2;
            while (j < e && !(b[j] >= 0x40 && b[j] <= 0x7e)) j++;
            if (j < e) j++;
        }
        if (e - j > 8 && !memcmp(b + j, "fix-it:\"", 8)) {
            if (FIXN + (e - j) < sizeof(FIXBUF)) { memcpy(FIXBUF + FIXN, b + j, e - j); FIXN += e - j; }
        } else {
            memmove(b + k, b + i, e - i);
            k += e - i;
        }
        i = e;
    }
    return k;
}
size_t run_fixits(char *out, size_t cap) {
    pthread_mutex_lock(&mu);
    size_t n = PAP_MIN(FIXN, cap - 1);
    memcpy(out, FIXBUF, n);
    out[n] = 0;
    pthread_mutex_unlock(&mu);
    return n;
}
static size_t drop_msl(char *b, size_t n) {
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && b[e] != '\n') e++;
        if (e < n) e++;
        int drop = 0;
        for (size_t j = i; j + 21 <= e && !drop; j++) drop = !memcmp(b + j, ") MallocStackLogging:", 21);
        if (!drop) { memmove(b + k, b + i, e - i); k += e - i; }
        i = e;
    }
    return k;
}
static void *reader_main(void *arg) {
    (void)arg;
    char buf[65536], out[65536];
    int fd = R.fd;
    pid_t pid = R.pid;
    int status = 0, reaped = 0;
    for (;;) {
        pthread_mutex_lock(&mu);
        double ab = R.abort_ms;
        pthread_mutex_unlock(&mu);
        if (ab > 0 && !reaped && waitpid(pid, &status, WNOHANG) == pid) reaped = 1;
        if (ab > 0 && reaped && now_ms() - ab > 150) break;
        struct pollfd pf = { .fd = fd, .events = POLLIN };
        int pr = poll(&pf, 1, 100);
        if (pr == 0 || (pr < 0 && errno == EINTR)) continue;
        if (pr < 0) break;
        size_t cn = CARRYN;
        CARRYN = 0;
        if (cn) memcpy(buf, CARRY, cn);
        ssize_t r = read(fd, buf + cn, sizeof(buf) - cn);
        if (r < 0 && errno == EINTR) { memcpy(CARRY, buf, cn); CARRYN = cn; continue; }
        int eof = r <= 0;
        size_t tot = cn + (r > 0 ? (size_t)r : 0);
        if (!tot) break;
        tot = drop_msl(buf, tot);
        if (!tot) { if (eof) break; continue; }
        pthread_mutex_lock(&mu);
        r = (ssize_t)take_fixits(buf, tot, eof);
        size_t k = filter(buf, (size_t)r, out);
        con_raw_locked(out, k);
        parse_chunk(out, k);
        Term *t = run_term();
        term_lock(t);
        term_feed(t, buf, (size_t)r);
        term_unlock(t);
        pthread_mutex_unlock(&mu);
        app_post_wakeup();
        if (eof) break;
    }
    while (!reaped && waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    pthread_mutex_lock(&mu);
    double secs = (now_ms() - R.t0) / 1000.0;
    char msg[256];
    int m;
    int stopped = R.abort_ms > 0;
    int sig = WIFSIGNALED(status) ? WTERMSIG(status) : WIFEXITED(status) && WEXITSTATUS(status) > 128 && WEXITSTATUS(status) < 160 ? WEXITSTATUS(status) - 128 : 0;
    const char *sn = sig_name(sig);
    if (stopped)
        m = snprintf(msg, sizeof(msg), "\n[Stopped · %.2f s]\n", secs);
    else if (sn && !(sig == SIGTERM || sig == SIGKILL || sig == SIGINT) )
        m = snprintf(msg, sizeof(msg), "\n[Crashed: %s · exit code %d · %.2f s — Debug (⌘Y) stops at the crashing line]\n", sn, 128 + sig, secs);
    else if (WIFEXITED(status))
        m = snprintf(msg, sizeof(msg), "\n[Process exited with code %d · %.2f s]\n", WEXITSTATUS(status), secs);
    else if (WIFSIGNALED(status))
        m = snprintf(msg, sizeof(msg), "\n[Process stopped by %s · %.2f s]\n", sn ? sn : "a signal", secs);
    else
        m = snprintf(msg, sizeof(msg), "\n[Process finished · %.2f s]\n", secs);
    con_raw_locked(msg, (size_t)m);
    term_note(run_term(), WIFEXITED(status) && WEXITSTATUS(status) == 0 ? "\x1b[90m" : "\x1b[31m", msg + 1, (size_t)m - 1);
    close(fd);
    R.fd = -1;
    R.pid = 0;
    R.inferior = 0;
    R.state = RS_IDLE;
    R.dbg = DBG_NONE;
    R.exit_new = 1;
    R.abort_ms = 0;
    R.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    pthread_mutex_unlock(&mu);
    app_post_wakeup();
    return NULL;
}
static char **build_env(int mark) {
    size_t n = 0;
    while (environ[n]) n++;
    char **env = xcalloc(n + 10, sizeof(char *));
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (!strncmp(environ[i], "TERM=", 5) || !strncmp(environ[i], "PYTHONUNBUFFERED=", 17) ||
            !strncmp(environ[i], "NO_COLOR=", 9) || !strncmp(environ[i], "COLORTERM=", 10) || !strncmp(environ[i], "TERM_PROGRAM=", 13))
            continue;
        env[k++] = environ[i];
    }
    static char e1[] = "TERM=xterm-256color", e2[] = "COLORTERM=truecolor", e3[] = "PYTHONUNBUFFERED=1", e4[] = "TERM_PROGRAM=RosettaStoned";
    env[k++] = e1;
    env[k++] = e2;
    env[k++] = e3;
    env[k++] = e4;
    static char e5[48];
    if (!e5[0]) snprintf(e5, sizeof(e5), "%s", reap_mark());
    if (mark) env[k++] = e5;
    env[k] = NULL;
    return env;
}
int run_start(const char *cmd, const char *cwd, int dbg, const char *title) {
    if (dap_active()) return -1;
    pthread_mutex_lock(&mu);
    int busy = R.state != RS_IDLE;
    if (!busy) FIXN = CARRYN = 0;
    pthread_mutex_unlock(&mu);
    if (busy) return -1;
    const char *shell = getenv("SHELL");
    if (!shell || access(shell, X_OK) != 0) shell = "/bin/zsh";
    static char a_l[] = "-l", a_c[] = "-c";
    char *sh = xstrdup(shell), *cm = xstrdup(cmd);
    char *argv[] = { sh, a_l, a_c, cm, NULL };
    char **env = build_env(1);
    struct winsize ws = { .ws_row = (unsigned short)TROWS, .ws_col = (unsigned short)TCOLS };
    int fd = -1;
    rlim_t cap = proc_cap(reap_user_procs());
    pid_t pid = forkpty(&fd, NULL, NULL, &ws);
    if (pid < 0) {
        free(env);
        free(sh);
        free(cm);
        con_printf(APP_NAME ": forkpty failed: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        child_limit(cap);
        if (cwd && chdir(cwd) != 0) _exit(126);
        execve(shell, argv, env);
        _exit(127);
    }
    free(env);
    free(sh);
    free(cm);
    pthread_mutex_lock(&mu);
    R.pid = pid;
    R.fd = fd;
    R.state = RS_RUNNING;
    R.dbg = dbg;
    R.inferior = 0;
    R.t0 = now_ms();
    R.linelen = 0;
    R.loc_new = 0;
    R.quit_sent = 0;
    R.exit_new = 0;
    R.abort_ms = 0;
    snprintf(R.title, sizeof(R.title), "%s", title ? title : "process");
    pthread_mutex_unlock(&mu);
    con_note("\x1b[1;34m", "%s$ %s\n", con_end() ? "\n" : "", strncmp(cmd, "/bin/sh -c ", 11) ? cmd : title);
    pthread_t th;
    pthread_create(&th, NULL, reader_main, NULL);
    pthread_detach(th);
    return 0;
}
void run_send(const char *s, size_t n) {
    if (dap_active()) {
        char line[2048];
        size_t k = PAP_MIN(n, sizeof(line) - 1);
        memcpy(line, s, k);
        while (k && (line[k - 1] == '\n' || line[k - 1] == '\r')) k--;
        line[k] = 0;
        if (k) dap_repl(line);
        return;
    }
    pthread_mutex_lock(&mu);
    if (R.fd >= 0) { ssize_t w = write(R.fd, s, n); (void)w; }
    pthread_mutex_unlock(&mu);
}
void run_pause(void) {
    if (dap_active()) { dap_pause(); return; }
    pthread_mutex_lock(&mu);
    if (R.state == RS_RUNNING) {
        if (R.dbg == DBG_LLDB) send_locked("process interrupt\n");
        else if (R.pid > 0) { kill(-R.pid, SIGSTOP); R.state = RS_PAUSED; con_raw_locked("\n[paused]\n", 10); term_note(run_term(), "\x1b[90m", "[paused]\n", 9); }
    }
    pthread_mutex_unlock(&mu);
}
void run_resume(void) {
    if (dap_active()) { dap_continue(); return; }
    pthread_mutex_lock(&mu);
    if (R.state == RS_PAUSED) {
        if (R.dbg == DBG_LLDB) send_locked("continue\n");
        else if (R.pid > 0) { kill(-R.pid, SIGCONT); con_raw_locked("[resumed]\n", 10); term_note(run_term(), "\x1b[90m", "[resumed]\n", 10); }
        R.state = RS_RUNNING;
    }
    pthread_mutex_unlock(&mu);
}
void run_debug_step(int kind) {
    static const char *lldb_cmds[] = { "thread step-over\n", "thread step-in\n", "thread step-out\n" };
    if (kind < 0 || kind > 2) return;
    if (dap_active()) { dap_step(kind); return; }
    pthread_mutex_lock(&mu);
    if (R.state == RS_PAUSED && R.dbg == DBG_LLDB) send_locked(lldb_cmds[kind]);
    pthread_mutex_unlock(&mu);
}
static unsigned tty_of(int fd) {
    char nm[128];
    struct stat st;
    if (fd < 0 || ioctl(fd, TIOCPTYGNAME, nm) != 0 || stat(nm, &st) != 0) return 0;
    return (unsigned)st.st_rdev;
}
static int roots(int *r, unsigned *tt, int *ntt) {
    int n = 0, ap = dap_adapter_pid();
    pthread_mutex_lock(&mu);
    if (R.pid > 0) r[n++] = R.pid;
    if (R.inferior > 0) r[n++] = R.inferior;
    if (I.pid > 0) r[n++] = I.pid;
    if (tt) {
        tt[0] = tty_of(R.pid > 0 ? R.fd : -1);
        tt[1] = tty_of(I.fd);
        *ntt = 2;
    }
    pthread_mutex_unlock(&mu);
    if (ap > 0) r[n++] = ap;
    return n;
}
int run_track(void) {
    int r[4], n = roots(r, NULL, NULL);
    reap_track(r, n);
    return n ? reap_tree_count(r, n) : 0;
}
static int PROC_EXTRA = 256, PROC_CAP;
void run_set_proc_limit(int extra) { PROC_EXTRA = extra; }
int run_proc_cap(void) { return PROC_CAP; }
static rlim_t proc_cap(int base) {
    struct rlimit rl;
    PROC_CAP = 0;
    if (PROC_EXTRA <= 0 || base <= 0 || getrlimit(RLIMIT_NPROC, &rl) != 0) return 0;
    rlim_t want = (rlim_t)(base + PROC_EXTRA);
    if (rl.rlim_max != RLIM_INFINITY && want > rl.rlim_max) want = rl.rlim_max;
    PROC_CAP = (int)want;
    return want;
}
static void child_limit(rlim_t cap) {
    struct rlimit rl;
    if (!cap || getrlimit(RLIMIT_NPROC, &rl) != 0) return;
    rl.rlim_cur = cap;
    setrlimit(RLIMIT_NPROC, &rl);
}
int run_stop(void) {
    int r[4], ntt = 0;
    unsigned tt[2];
    int n = roots(r, tt, &ntt);
    int dap = dap_active();
    if (dap) dap_stop();
    pthread_mutex_lock(&mu);
    if (R.pid > 0 && R.abort_ms <= 0) R.abort_ms = now_ms();
    pthread_mutex_unlock(&mu);
    int k = reap_kill(r, n, tt, ntt);
    if (dap) con_note("\x1b[31m", "\n[Stopped]\n");
    run_pty_close();
    return k;
}
int run_state(void) {
    if (dap_active()) return dap_state();
    pthread_mutex_lock(&mu);
    int s = R.state;
    pthread_mutex_unlock(&mu);
    return s;
}
int run_dbg(void) {
    if (dap_active()) return DBG_DAP;
    pthread_mutex_lock(&mu);
    int d = R.state == RS_IDLE ? DBG_NONE : R.dbg;
    pthread_mutex_unlock(&mu);
    return d;
}
const char *run_title(void) { return R.title; }
int run_take_exit(int *code) {
    pthread_mutex_lock(&mu);
    int r = R.exit_new;
    if (r) { *code = R.exit_code; R.exit_new = 0; }
    pthread_mutex_unlock(&mu);
    return r;
}
int run_pid(void) {
    pthread_mutex_lock(&mu);
    int p = R.state != RS_IDLE && R.pid > 0 ? (int)R.pid : 0;
    pthread_mutex_unlock(&mu);
    return p;
}
int run_take_location(char *file, size_t cap, int *line, int *col) {
    if (dap_take_location(file, cap, line, col)) return 1;
    pthread_mutex_lock(&mu);
    int r = R.loc_new;
    if (r) {
        snprintf(file, cap, "%s", R.loc_file);
        *line = R.loc_line;
        *col = R.loc_col;
        R.loc_new = 0;
    }
    pthread_mutex_unlock(&mu);
    return r;
}
static void rt_reply(void *ctx, const char *s, size_t n) {
    (void)ctx;
    int fd = R.fd >= 0 ? R.fd : I.fd;
    if (fd >= 0) { ssize_t w = write(fd, s, n); (void)w; }
}
static void sh_reply(void *ctx, const char *s, size_t n) {
    (void)ctx;
    if (SH.fd >= 0) { ssize_t w = write(SH.fd, s, n); (void)w; }
}
void run_resize(int rows, int cols) {
    rows = PAP_CLAMP(rows, 2, 500);
    cols = PAP_CLAMP(cols, 10, 1000);
    if (rows == TROWS && cols == TCOLS && RT) return;
    TROWS = rows;
    TCOLS = cols;
    struct winsize ws = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };
    pthread_mutex_lock(&mu);
    Term *ts[3] = { run_term(), lldb_term(), shell_term() };
    for (int i = 0; i < 3; i++) { term_lock(ts[i]); term_resize(ts[i], rows, cols); term_unlock(ts[i]); }
    if (R.fd >= 0) ioctl(R.fd, TIOCSWINSZ, &ws);
    if (I.fd >= 0) ioctl(I.fd, TIOCSWINSZ, &ws);
    if (SH.fd >= 0) ioctl(SH.fd, TIOCSWINSZ, &ws);
    pthread_mutex_unlock(&mu);
}
typedef struct { char buf[4096]; int n; int esc; } LineEd;
static void lineed(LineEd *le, Term *t, const char *s, size_t n, void (*deliver)(const char *line, int n), void (*interrupt)(void)) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (le->esc) {
            if (le->esc == 1) le->esc = (c == '[' || c == 'O') ? 2 : 0;
            else if (c >= 0x40 && c <= 0x7e) le->esc = 0;
            continue;
        }
        if (c == 0x1b) { le->esc = 1; continue; }
        term_lock(t);
        if (c == '\r' || c == '\n') {
            term_feed(t, "\r\n", 2);
            term_unlock(t);
            le->buf[le->n] = 0;
            int k = le->n;
            le->n = 0;
            deliver(le->buf, k);
            continue;
        }
        if (c == 0x7f || c == 0x08) {
            if (le->n) {
                le->n--;
                while (le->n && ((unsigned char)le->buf[le->n] & 0xC0) == 0x80) le->n--;
                term_feed(t, "\b \b", 3);
            }
        } else if (c == 0x15) {
            while (le->n) { le->n--; if (((unsigned char)le->buf[le->n] & 0xC0) != 0x80) term_feed(t, "\b \b", 3); }
        } else if (c == 0x03) {
            term_feed(t, "^C\r\n", 4);
            le->n = 0;
            term_unlock(t);
            if (interrupt) interrupt();
            continue;
        } else if (c >= 0x20 || c == '\t') {
            if (le->n < (int)sizeof(le->buf) - 1) { le->buf[le->n++] = (char)c; term_feed(t, s + i, 1); }
        }
        term_unlock(t);
    }
}
static LineEd LE_LLDB;
int run_input(const char *s, size_t n) {
    pthread_mutex_lock(&mu);
    int fd = R.fd >= 0 ? R.fd : I.fd;
    if (fd >= 0) {
        ssize_t w = write(fd, s, n);
        (void)w;
    }
    pthread_mutex_unlock(&mu);
    return fd >= 0;
}
static void (*LLDB_HANDLER)(const char *line);
void lldb_set_handler(void (*fn)(const char *line)) { LLDB_HANDLER = fn; }
void lldb_prompt(void) {
    Term *t = lldb_term();
    term_lock(t);
    int r, c, v;
    term_cursor(t, &r, &c, &v);
    if (c > 0) term_feed(t, "\r\n", 2);
    term_feed(t, "\x1b[1;34m(lldb)\x1b[0m ", 18);
    term_unlock(t);
}
static void deliver_lldb(const char *line, int n) {
    (void)n;
    if (LLDB_HANDLER) LLDB_HANDLER(line);
    else lldb_prompt();
}
static void interrupt_lldb(void) { if (dap_active()) dap_pause(); lldb_prompt(); }
int lldb_input(const char *s, size_t n) {
    lineed(&LE_LLDB, lldb_term(), s, n, deliver_lldb, interrupt_lldb);
    return 1;
}
static void *pty_reader(void *arg) {
    int fd = (int)(intptr_t)arg;
    char buf[65536], out[65536];
    for (;;) {
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        r = (ssize_t)drop_msl(buf, (size_t)r);
        if (!r) continue;
        pthread_mutex_lock(&mu);
        int saved = esc_state;
        size_t k = filter(buf, (size_t)r, out);
        esc_state = saved;
        con_raw_locked(out, k);
        Term *t = run_term();
        term_lock(t);
        term_feed(t, buf, (size_t)r);
        term_unlock(t);
        pthread_mutex_unlock(&mu);
        app_post_wakeup();
    }
    pthread_mutex_lock(&mu);
    if (I.fd == fd) I.fd = -1;
    pthread_mutex_unlock(&mu);
    close(fd);
    return NULL;
}
void run_pty_close(void) {
    pthread_mutex_lock(&mu);
    if (I.pid == 0 && I.slave >= 0) {
        close(I.slave);
        I.slave = -1;
        I.fd = -1;
    }
    pthread_mutex_unlock(&mu);
}
int run_pty_open(char *name, size_t cap) {
    run_pty_close();
    struct winsize ws = { .ws_row = (unsigned short)TROWS, .ws_col = (unsigned short)TCOLS };
    int m = -1, s = -1;
    char nm[128];
    if (openpty(&m, &s, nm, NULL, &ws) != 0) return -1;
    pthread_mutex_lock(&mu);
    int busy = I.fd >= 0;
    if (!busy) { I.fd = m; I.slave = s; I.pid = 0; }
    pthread_mutex_unlock(&mu);
    if (busy) { close(m); close(s); return -1; }
    snprintf(name, cap, "%s", nm);
    pthread_t th;
    pthread_create(&th, NULL, pty_reader, (void *)(intptr_t)m);
    pthread_detach(th);
    return 0;
}
static void *shell_reader(void *arg) {
    (void)arg;
    char buf[65536];
    int fd = SH.fd;
    pid_t pid = SH.pid;
    Term *t = shell_term();
    for (;;) {
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        term_lock(t);
        term_feed(t, buf, (size_t)r);
        term_unlock(t);
        app_post_wakeup();
    }
    int status;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    pthread_mutex_lock(&mu);
    close(fd);
    SH.fd = -1;
    SH.alive = 0;
    pthread_mutex_unlock(&mu);
    term_note(t, "\x1b[90m", "[shell exited — press Return for a new one]\n", 46);
    app_post_wakeup();
    return NULL;
}
void shell_stop(void) {
    pthread_mutex_lock(&mu);
    if (SH.alive && SH.pid > 0) kill(SH.pid, SIGHUP);
    pthread_mutex_unlock(&mu);
}
void shell_start(const char *cwd) {
    pthread_mutex_lock(&mu);
    int alive = SH.alive;
    pthread_mutex_unlock(&mu);
    if (alive) return;
    if (cwd && *cwd) snprintf(SH.cwd, sizeof(SH.cwd), "%s", cwd);
    const char *shell = getenv("SHELL");
    if (!shell || access(shell, X_OK) != 0) shell = "/bin/zsh";
    char **env = build_env(0);
    struct winsize ws = { .ws_row = (unsigned short)TROWS, .ws_col = (unsigned short)TCOLS };
    Term *t = shell_term();
    int fd = -1;
    pid_t pid = forkpty(&fd, NULL, NULL, &ws);
    if (pid < 0) { free(env); term_note(t, "\x1b[31m", "could not start a shell\n", 24); return; }
    if (pid == 0) {
        const char *home = getenv("HOME");
        if (SH.cwd[0] && chdir(SH.cwd) != 0 && home) { if (chdir(home) != 0) _exit(126); }
        const char *base = strrchr(shell, '/');
        char arg0[64];
        snprintf(arg0, sizeof(arg0), "-%s", base ? base + 1 : shell);
        char *argv[] = { arg0, NULL };
        execve(shell, argv, env);
        _exit(127);
    }
    free(env);
    pthread_mutex_lock(&mu);
    SH.fd = fd;
    SH.pid = pid;
    SH.alive = 1;
    pthread_mutex_unlock(&mu);
    pthread_t th;
    pthread_create(&th, NULL, shell_reader, NULL);
    pthread_detach(th);
}
int shell_alive(void) {
    pthread_mutex_lock(&mu);
    int a = SH.alive;
    pthread_mutex_unlock(&mu);
    return a;
}
void shell_input(const char *s, size_t n) {
    pthread_mutex_lock(&mu);
    int fd = SH.fd;
    pthread_mutex_unlock(&mu);
    if (fd < 0) {
        if (memchr(s, '\r', n)) { Term *t = shell_term(); term_lock(t); term_reset(t); term_unlock(t); shell_start(NULL); }
        return;
    }
    ssize_t w = write(fd, s, n);
    (void)w;
}
