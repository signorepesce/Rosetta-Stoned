#include "app.h"
#include "keys.h"
static const PlatHost *PH;
static void *PW;
void engine_bind(const PlatHost *h, void *w) { PH = h; PW = w; }
void plat_redraw(void) { PH->redraw(PW); }
void plat_redraw_rect(double x, double y, double w, double h) { PH->redraw_rect(PW, x * UZ, y * UZ, w * UZ, h * UZ); }
void plat_set_title(const char *t) { PH->set_title(PW, t); }
void plat_clipboard_set(const char *s, size_t n) { PH->clipboard_set(PW, s, n); }
char *plat_clipboard_get(size_t *n) { return PH->clipboard_get(PW, n); }
char *plat_open_panel(void) { return PH->open_panel(PW); }
char *plat_save_panel(const char *name) { return PH->save_panel(PW, name); }
int plat_alert(const char *msg, const char *info, const char *b1, const char *b2, const char *b3) { return PH->alert(PW, msg, info, b1, b2, b3); }
int plat_menu(const char *const *items, int n, double x, double y) { return PH->menu(PW, items, n, x * UZ, y * UZ); }
void plat_watch(const char *root) { PH->watch(PW, root); }
int plat_trash(const char *path) { return PH->trash(PW, path); }
void plat_reveal(const char *path) { PH->reveal(PW, path); }
int plat_resource(const char *name, char *out, size_t cap) { return PH->resource(PW, name, out, cap); }
void plat_set_key(int tag, const char *key, int mods) { PH->set_key(PW, tag, key, mods); }
void plat_new_window(void) { PH->new_window(PW); }
