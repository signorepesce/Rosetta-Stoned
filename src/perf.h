#pragma once
#include "common.h"
#define PERF_N 600
#define PERF_TH 64
typedef struct { uint64_t id; char name[64]; double cpu, secs; int state; } PerfThread;
typedef struct {
    int pid, alive, n, head, nth, threads;
    char name[64];
    float cpu[PERF_N], mem[PERF_N];
    unsigned char mark[PERF_N];
    double disk_r, disk_w, faults, csw, syscalls, pageins, r_disk_r, r_disk_w, r_faults, r_csw, r_sys;
    double peak_cpu, peak_mem, cpu_secs, t0, t_last;
    PerfThread th[PERF_TH];
} Perf;
const Perf *perf_get(void);
void perf_mark(int kind);
void perf_sample(int root);
