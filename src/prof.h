#pragma once
#include "common.h"
enum { PJ_SAMPLE, PJ_LEAKS, PJ_VMMAP, PJ_COUNT };
typedef struct { int depth, count, self, line, open; char func[160], module[64], file[128]; } PNode;
typedef struct { int count; char func[160], module[64]; } PHot;
typedef struct { int instances, frames, nframes, open; uint64_t bytes; char desc[200]; } PLeak;
typedef struct { char type[64]; double virt, resident, dirty; int count, cat; } PRegion;
typedef struct { int count; double bytes; char name[96], binary[64]; } PHeapRow;
typedef struct {
    PNode *tree;
    int ntree, total, secs;
    PHot *hot;
    int nhot;
    PLeak *leaks;
    int nleaks;
    PNode *lframes;
    int nlframes, leak_count, leak_stacks, leak_done;
    uint64_t leak_bytes;
    PRegion *reg, *prev;
    int nreg, nprev, heap_nodes, prev_nodes, nheap;
    double heap_bytes, prev_bytes, zone_alloc, zone_frag;
    PHeapRow *heap;
    char err[PJ_COUNT][300];
    double when[PJ_COUNT];
    int busy[PJ_COUNT];
    double started[PJ_COUNT];
    uint64_t gen;
} Prof;
const Prof *prof_get(void);
int prof_start(int kind, int pid, int secs);
void prof_pump(void);
void prof_bg(const char *cmd, void (*cb)(void *ctx, char *out), void *ctx);
void prof_parse_leaks(const char *s);
void prof_toggle(int node);
