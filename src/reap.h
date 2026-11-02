#pragma once
void reap_track(const int *roots, int nr);
int reap_kill(const int *roots, int nr, const unsigned *ttys, int ntty);
int reap_alive(int pid);
const char *reap_mark(void);
int reap_tree_count(const int *roots, int nr);
int reap_user_procs(void);
