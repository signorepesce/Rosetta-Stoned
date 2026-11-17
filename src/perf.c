#include "perf.h"
#include <libproc.h>
#include <sys/proc_info.h>
#include <sys/resource.h>
#include <mach/mach_time.h>
static Perf P;
static double last_cpu_ns, last_wall;
const Perf *perf_get(void) { return &P; }
void perf_mark(int kind) {
    if (P.alive && P.n) P.mark[(P.head + PERF_N - 1) % PERF_N] = (unsigned char)kind;
}
static int leaf(int pid) {
    for (int d = 0; d < 12; d++) {
        int kids[32];
        int n = proc_listchildpids(pid, kids, (int)sizeof(kids));
        if (n <= 0) break;
        pid = kids[n > 32 ? 31 : n - 1];
    }
    return pid;
}
void perf_sample(int root) {
    int pid = root > 0 ? leaf(root) : 0;
    struct proc_taskinfo ti;
    if (pid <= 0 || proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &ti, sizeof(ti)) != (int)sizeof(ti)) { P.alive = 0; return; }
    static mach_timebase_info_data_t tb;
    if (!tb.denom) mach_timebase_info(&tb);
    double wall = now_ms(), cns = (double)(ti.pti_total_user + ti.pti_total_system) * tb.numer / tb.denom;
    char nm[64] = "";
    proc_name(pid, nm, sizeof(nm));
    if (pid != P.pid) {
        memset(&P, 0, sizeof(P));
        P.pid = pid;
        P.t0 = wall;
        last_cpu_ns = cns;
        last_wall = wall;
    }
    snprintf(P.name, sizeof(P.name), "%s", nm);
    P.alive = 1;
    double dt = wall - last_wall, cpu = dt > 1 ? (cns - last_cpu_ns) / (dt * 1e6) * 100.0 : 0;
    last_cpu_ns = cns;
    last_wall = wall;
    struct rusage_info_v4 ru;
    int ruok = proc_pid_rusage(pid, RUSAGE_INFO_V4, (rusage_info_t *)&ru) == 0;
    double mem = ruok ? (double)ru.ri_phys_footprint : (double)ti.pti_resident_size;
    double dr = ruok ? (double)ru.ri_diskio_bytesread : P.disk_r, dw = ruok ? (double)ru.ri_diskio_byteswritten : P.disk_w;
    double fl = ti.pti_faults, cs = ti.pti_csw, sc = (double)ti.pti_syscalls_unix + ti.pti_syscalls_mach;
    if (dt > 1 && P.n) {
        double s = dt / 1000.0;
        P.r_disk_r = PAP_MAX(0.0, dr - P.disk_r) / s;
        P.r_disk_w = PAP_MAX(0.0, dw - P.disk_w) / s;
        P.r_faults = PAP_MAX(0.0, fl - P.faults) / s;
        P.r_csw = PAP_MAX(0.0, cs - P.csw) / s;
        P.r_sys = PAP_MAX(0.0, sc - P.syscalls) / s;
    }
    P.disk_r = dr;
    P.disk_w = dw;
    P.faults = fl;
    P.csw = cs;
    P.syscalls = sc;
    P.pageins = ti.pti_pageins;
    if (dt > 1) {
        P.mark[P.head] = 0;
        P.cpu[P.head] = (float)PAP_MAX(0.0, cpu);
        P.mem[P.head] = (float)mem;
        P.head = (P.head + 1) % PERF_N;
        if (P.n < PERF_N) P.n++;
        P.peak_cpu = PAP_MAX(P.peak_cpu, cpu);
    }
    P.peak_mem = PAP_MAX(P.peak_mem, mem);
    P.cpu_secs = cns / 1e9;
    P.t_last = wall;
    P.threads = ti.pti_threadnum;
    uint64_t ids[PERF_TH];
    int nb = proc_pidinfo(pid, PROC_PIDLISTTHREADS, 0, ids, sizeof(ids)), k = 0;
    for (int i = 0; i < nb / (int)sizeof(uint64_t) && k < PERF_TH; i++) {
        struct proc_threadinfo th;
        if (proc_pidinfo(pid, PROC_PIDTHREADINFO, ids[i], &th, sizeof(th)) != (int)sizeof(th)) continue;
        PerfThread *t = &P.th[k++];
        t->id = ids[i];
        snprintf(t->name, sizeof(t->name), "%s", th.pth_name[0] ? th.pth_name : i == 0 ? "main" : "");
        t->cpu = th.pth_cpu_usage / 10.0;
        t->secs = (double)(th.pth_user_time + th.pth_system_time) / 1e9;
        t->state = th.pth_run_state;
    }
    P.nth = k;
}
