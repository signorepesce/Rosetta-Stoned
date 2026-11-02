#include "reap.h"
#include <libproc.h>
#include <sys/proc_info.h>
#include <sys/proc.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>
#define RMAX 1024
#define KMAX 256
typedef struct { int pid; uint64_t t; } RP;
static RP TK[RMAX];
static int NTK;
static uint64_t start_of(int pid) {
    struct proc_bsdinfo bi;
    if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bi, (int)sizeof(bi)) != (int)sizeof(bi)) return 0;
    return (uint64_t)bi.pbi_start_tvsec * 1000000u + (uint64_t)bi.pbi_start_tvusec;
}
const char *reap_mark(void) {
    static char m[48];
    if (!m[0]) snprintf(m, sizeof(m), "ROSETTA_STONED_RUN=%d-%lx", (int)getpid(), (unsigned long)(uintptr_t)TK);
    return m;
}
static int env_has(int pid) {
    static char buf[1 << 20];
    int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid };
    size_t sz = sizeof(buf);
    if (sysctl(mib, 3, buf, &sz, NULL, 0) != 0 || sz < 8) return 0;
    const char *mk = reap_mark();
    size_t ml = strlen(mk);
    for (size_t i = 5; i + ml <= sz; i++)
        if (!buf[i - 1] && buf[i] == mk[0] && !memcmp(buf + i, mk, ml) && (i + ml == sz || !buf[i + ml])) return 1;
    return 0;
}
static int safe(int pid) { return pid > 1 && pid != getpid() && pid != getppid(); }
static int has(const RP *a, int n, int pid) {
    for (int i = 0; i < n; i++)
        if (a[i].pid == pid) return 1;
    return 0;
}
static int add(RP *a, int n, int pid, uint64_t t) {
    if (n >= RMAX || !safe(pid) || has(a, n, pid)) return n;
    a[n].pid = pid;
    a[n].t = t ? t : start_of(pid);
    return n + 1;
}
static int expand(RP *a, int n, int freeze) {
    for (int i = 0; i < n && i < RMAX; i++) {
        if (freeze) kill(a[i].pid, SIGSTOP);
        int kids[KMAX];
        int k = proc_listchildpids(a[i].pid, kids, (int)sizeof(kids));
        for (int j = 0; j < k && j < KMAX; j++) n = add(a, n, kids[j], 0);
    }
    return n;
}
void reap_track(const int *roots, int nr) {
    if (nr <= 0) { NTK = 0; return; }
    for (int i = 0; i < nr; i++) NTK = add(TK, NTK, roots[i], 0);
    NTK = expand(TK, NTK, 0);
}
int reap_tree_count(const int *roots, int nr) {
    static RP T[RMAX];
    int n = 0;
    for (int i = 0; i < nr; i++) n = add(T, n, roots[i], 1);
    return expand(T, n, 0);
}
int reap_user_procs(void) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_RUID, (int)getuid() };
    for (int k = 0; k < 3; k++) {
        size_t sz = 0;
        if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || !sz) return 0;
        sz += sz / 4;
        void *p = malloc(sz);
        if (!p) return 0;
        int r = sysctl(mib, 4, p, &sz, NULL, 0);
        free(p);
        if (!r) return (int)(sz / sizeof(struct kinfo_proc));
    }
    return 0;
}
int reap_alive(int pid) {
    struct proc_bsdinfo bi;
    if (pid <= 1 || proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bi, (int)sizeof(bi)) != (int)sizeof(bi)) return 0;
    return bi.pbi_status != SZOMB;
}
static int sweep(RP *a, int n, const unsigned *ttys, int ntty) {
    static int all[16384];
    int me = getpgrp(), uid = (int)getuid();
    int pg[RMAX], npg = 0;
    for (int i = 0; i < n; i++) {
        int g = getpgid(a[i].pid);
        if (g > 1 && g != me && npg < RMAX) pg[npg++] = g;
    }
    int m = proc_listallpids(all, (int)sizeof(all));
    for (int i = 0; i < m && i < 16384; i++) {
        struct proc_bsdinfo bi;
        if (!safe(all[i]) || proc_pidinfo(all[i], PROC_PIDTBSDINFO, 0, &bi, (int)sizeof(bi)) != (int)sizeof(bi)) continue;
        if ((int)bi.pbi_uid != uid) continue;
        int hit = 0;
        for (int k = 0; k < ntty && !hit; k++) hit = ttys[k] && bi.e_tdev == ttys[k];
        for (int k = 0; k < npg && !hit; k++) hit = (int)bi.pbi_pgid == pg[k];
        if (!hit && !has(a, n, all[i])) hit = env_has(all[i]);
        if (hit) n = add(a, n, all[i], (uint64_t)bi.pbi_start_tvsec * 1000000u + (uint64_t)bi.pbi_start_tvusec);
    }
    return n;
}
int reap_kill(const int *roots, int nr, const unsigned *ttys, int ntty) {
    static RP L[RMAX];
    int n = 0;
    for (int i = 0; i < nr; i++) n = add(L, n, roots[i], 0);
    for (int i = 0; i < NTK; i++)
        if (TK[i].t && start_of(TK[i].pid) == TK[i].t) n = add(L, n, TK[i].pid, TK[i].t);
    for (int pass = 0; pass < 3; pass++) {
        int before = n;
        n = expand(L, n, 1);
        n = sweep(L, n, ttys, ntty);
        if (n == before && pass) break;
    }
    int me = getpgrp();
    for (int i = 0; i < n; i++) {
        int g = getpgid(L[i].pid);
        kill(L[i].pid, SIGKILL);
        if (g > 1 && g != me && safe(g)) kill(-g, SIGKILL);
    }
    NTK = 0;
    return n;
}
