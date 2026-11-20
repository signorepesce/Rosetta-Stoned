#pragma once
#include "common.h"
#include <limits.h>
enum { GA_FETCH, GA_PULL, GA_PUSH, GA_COMMIT, GA_COMMIT_PUSH, GA_STAGE, GA_UNSTAGE, GA_STAGE_ALL, GA_UNSTAGE_ALL, GA_DISCARD,
       GA_SWITCH, GA_NEW_BRANCH, GA_CHECKOUT, GA_DEL_BRANCH, GA_STASH, GA_POP, GA_REVERT, GA_CHERRY, GA_MERGE, GA_ABORT, GA_INIT, GA_RAW, GA_COUNT };
#define GIT_LANES 24
#define GIT_SEGS 40
typedef struct { signed char a, b, k; } GitSeg;
typedef struct { char x, y; char *path; } GitFile;
typedef struct { char hash[41]; char *par, *refs, *subject, *author; long long t; int col, nseg, head; GitSeg seg[GIT_SEGS]; } GitCommit;
typedef struct { char *name, *urem, *uref; int remote, current; } GitBranch;
typedef struct {
    int have_git, repo, ahead, behind, detached, merging, nstash, nfiles, nlog, lanes, nbr, busy, err, loaded, commits;
    char root[PATH_MAX], gitdir[PATH_MAX], branch[256], upstream[256], op[96], result[1024], fbranch[256], fpath[PATH_MAX];
    char **stash, **blk;
    int nblk, blk_same;
    GitFile *files;
    GitCommit *log;
    GitBranch *br;
    uint64_t gen, done;
} GitInfo;
const GitInfo *git_info(void);
void git_set_dir(const char *dir);
void git_reload(void);
void git_poll(void);
int git_act(int kind, const char *a, const char *b);
void git_cancel(void);
void git_filter(const char *branch, const char *path);
