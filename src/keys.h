#pragma once
#include "common.h"
typedef struct { const char *menu, *title; int tag; const char *dkey; int dmods; char key[12]; int mods; } MenuCmd;
int keys_count(void);
MenuCmd *keys_at(int i);
void settings_save(void);
void keys_label(const char *key, int mods, char *out, size_t cap);
int keys_conflict(int i, const char **system_name);
int keys_set(int i, const char *key, int mods);
void keys_reset(int i);
void keys_reset_all(void);
void keys_load(void);
int keys_modified(int i);
void plat_set_key(int tag, const char *key, int mods);
