#include "keys.h"
#include "app.h"
#include "json.h"
#include <ctype.h>
#include <sys/stat.h>
enum { C = MOD_CMD, S = MOD_SHIFT, O = MOD_ALT, K = MOD_CTRL };
static MenuCmd MC[] = {
    { APP_NAME, "Settings…", M_SETTINGS, ",", C }, { APP_NAME, "Language Tools…", M_TOOLS, ",", C | S },
    { "File", "New", M_NEW, "n", C }, { "File", "New Window", M_NEW_WINDOW, "n", C | S }, { "File", "Open…", M_OPEN, "o", C }, { "File", "-", 0, "", 0 },
    { "File", "Save", M_SAVE, "s", C }, { "File", "Save As…", M_SAVE_AS, "s", C | S }, { "File", "Save All", M_SAVE_ALL, "s", C | O },
    { "File", "-", 0, "", 0 }, { "File", "Close Tab", M_CLOSE_TAB, "w", C }, { "File", "Reopen Closed Tab", M_REOPEN, "t", C | S },
    { "Edit", "Undo", M_UNDO, "z", C }, { "Edit", "Redo", M_REDO, "z", C | S }, { "Edit", "-", 0, "", 0 },
    { "Edit", "Cut", M_CUT, "x", C }, { "Edit", "Copy", M_COPY, "c", C }, { "Edit", "Paste", M_PASTE, "v", C },
    { "Edit", "Select All", M_SELECT_ALL, "a", C }, { "Edit", "Quick Fix…", M_QUICKFIX, "Return", O }, { "Edit", "Add Next Occurrence", M_ADD_NEXT, "d", C },
    { "Edit", "Select All Occurrences", M_SELECT_ALL_OCC, "g", C | K }, { "Edit", "-", 0, "", 0 },
    { "Edit", "Toggle Comment", M_TOGGLE_COMMENT, "/", C }, { "Edit", "Format Code", M_FORMAT, "l", C | O }, { "Edit", "Compare with Clipboard", M_DIFF_CLIP, "", 0 },
    { "Edit", "Move Line Up", M_LINE_UP, "Up", O | S }, { "Edit", "Move Line Down", M_LINE_DOWN, "Down", O | S }, { "Edit", "Duplicate Line", M_DUP_LINE, "d", C | S },
    { "Edit", "Delete Line", M_DEL_LINE, "k", K | S }, { "Edit", "Shift Right", M_INDENT, "]", C },
    { "Edit", "Shift Left", M_OUTDENT, "[", C }, { "Edit", "Complete", M_COMPLETE, "Esc", O }, { "Edit", "-", 0, "", 0 },
    { "Edit", "Find…", M_FIND, "f", C }, { "Edit", "Find Next", M_FIND_NEXT, "g", C }, { "Edit", "Find Previous", M_FIND_PREV, "g", C | S },
    { "Edit", "Use Selection for Find", M_USE_SELECTION_FIND, "e", C }, { "Edit", "Replace All…", M_REPLACE_ALL, "f", C | O },
    { "Edit", "Find in Project…", M_FIND_IN_PROJECT, "f", C | S }, { "Edit", "Rename Symbol…", M_RENAME, "e", C | K },
    { "Go", "Go to File…", M_GOTO_FILE, "t", C }, { "Go", "Go to Line…", M_GOTO_LINE, "l", C },
    { "Go", "Jump to Definition", M_GOTO_DEFINITION, "j", C | K }, { "Go", "Documentation", M_DOCS, "h", C | K },
    { "Go", "Go to Symbol…", M_GOTO_SYMBOL, "o", C | S }, { "Go", "Find References", M_FIND_REFS, "F7", O }, { "Go", "Callers of This Function", M_CALLERS, "h", K | O }, { "Go", "-", 0, "", 0 }, { "Go", "Next Problem", M_NEXT_PROBLEM, "'", C },
    { "Go", "Show Problems", M_SHOW_PROBLEMS, "m", C | S }, { "Go", "-", 0, "", 0 }, { "Go", "Back", M_NAV_BACK, "-", K },
    { "Go", "Forward", M_NAV_FORWARD, "-", K | S }, { "Go", "-", 0, "", 0 }, { "Go", "Next Tab", M_NEXT_TAB, "]", C | S },
    { "Go", "Previous Tab", M_PREV_TAB, "[", C | S },
    { "Run", "Run", M_RUN, "r", C }, { "Run", "Debug", M_DEBUG, "y", C }, { "Run", "Pause / Resume", M_PAUSE, "y", C | K },
    { "Run", "Stop", M_STOP, ".", C }, { "Run", "-", 0, "", 0 }, { "Run", "Step Over", M_STEP_OVER, "F6", 0 },
    { "Run", "Step Into", M_STEP_INTO, "F7", 0 }, { "Run", "Step Out", M_STEP_OUT, "F8", 0 }, { "Run", "-", 0, "", 0 },
    { "Run", "Run to Cursor", M_RUN_TO_CURSOR, "r", C | O }, { "Run", "Edit Configurations…", M_RUNCFG, "r", C | S },
    { "Run", "Evaluate Expression…", M_EVAL, "F8", O }, { "Run", "View Breakpoints…", M_BPLIST, "F8", C | S },
    { "Run", "Analyze File", M_ANALYZE, "a", C | K }, { "Run", "Analyze Project", M_ANALYZE_ALL, "", 0 }, { "Run", "Show Assembly", M_ASM, "a", C | O }, { "Run", "Stack Usage per Function", M_STACK, "", 0 }, { "Run", "Run with Coverage", M_COVERAGE, "", 0 },
    { "Run", "Profile Running Program", M_PROFILE, "p", C | K }, { "Run", "Check Leaks Now", M_LEAKS, "", 0 }, { "Run", "Run with Leak Check", M_LEAKRUN, "l", C | O | S },
    { "Run", "Memory Map Snapshot", M_VMMAP, "", 0 },
    { "Run", "Mute Breakpoints", M_BPMUTE, "", 0 }, { "Run", "-", 0, "", 0 }, { "Run", "Toggle Breakpoint", M_TOGGLE_BP, "\\", C },
    { "Run", "Edit Breakpoint Condition…", M_EDIT_BP, "\\", C | O }, { "Run", "Add Watch…", M_ADD_WATCH, "w", C | K },
    { "Run", "View Memory…", M_VIEW_MEMORY, "m", C | K }, { "Run", "-", 0, "", 0 }, { "Run", "Clear Console", M_CLEAR_CONSOLE, "k", C },
    { "Run", "-", 0, "", 0 }, { "Run", "Sanitizers: Off", M_SAN_NONE, "", 0 }, { "Run", "Sanitizers: Address + Undefined", M_SAN_ASAN, "", 0 },
    { "Run", "Sanitizers: Thread", M_SAN_TSAN, "", 0 },
    { "View", "Fold / Unfold", M_FOLD, "[", C | O }, { "View", "Unfold All", M_UNFOLD_ALL, "]", C | O },
    { "View", "Soft Wrap", M_SOFT_WRAP, "w", C | O }, { "View", "Language…", M_LANG, "l", C | K }, { "View", "-", 0, "", 0 },
    { "View", "Split Editor", M_SPLIT, "s", C | K }, { "View", "Split Top / Bottom", M_SPLIT_ORIENT, "", 0 },
    { "View", "Focus Other Editor", M_FOCUS_OTHER, "o", C | K }, { "View", "-", 0, "", 0 },
    { "View", "Toggle Sidebar", M_TOGGLE_SIDEBAR, "0", C }, { "View", "Toggle Panel", M_TOGGLE_CONSOLE, "c", C | S },
    { "View", "Code Map", M_CODEMAP, "", 0 }, { "View", "Terminal", M_TERMINAL, "`", K }, { "View", "Sidebar on Right", M_SIDE_RIGHT, "0", C | K },
    { "View", "Panel on Right", M_PANEL_RIGHT, "", 0 }, { "View", "-", 0, "", 0 }, { "View", "Bigger Font", M_FONT_BIGGER, "+", C },
    { "View", "Smaller Font", M_FONT_SMALLER, "-", C }, { "View", "Actual Size", M_FONT_RESET, "0", C | O },
    { "Help", APP_NAME " Manual", M_MANUAL, "?", C }, { "Help", "Rosetta Toolkit — numbers, text, bits, CRC, ASCII", M_CONVERT, "x", C | K }, { "Help", "C Library Reference", M_REF_C, "", 0 }, { "Help", "Compiler Flags", M_FLAGS, "", 0 }, { "Help", "MISRA, CERT and NASA Rules", M_REF_RULES, "", 0 },
    { "Help", "Documentation for the Word at the Cursor", M_DOCS, "", 0 },
    { "Git", "Show Git", M_GIT_SHOW, "9", C }, { "Git", "-", 0, "", 0 }, { "Git", "Commit…", M_GIT_COMMIT, "k", C | O },
    { "Git", "Push…", M_GIT_PUSH, "k", C | S }, { "Git", "Update Project…", M_GIT_UPDATE, "", 0 }, { "Git", "Pull", M_GIT_PULL, "p", C | S }, { "Git", "Fetch", M_GIT_FETCH, "", 0 },
    { "Git", "-", 0, "", 0 }, { "Git", "Branches…", M_GIT_SWITCH, "b", C | K }, { "Git", "New Branch…", M_GIT_BRANCH, "", 0 }, { "Git", "New Tag…", M_GIT_TAG, "", 0 },
    { "Git", "Checkout Tag or Revision…", M_GIT_REV, "", 0 },
    { "Git", "-", 0, "", 0 }, { "Git", "Stash Changes…", M_GIT_STASH, "", 0 }, { "Git", "Unstash Changes…", M_GIT_UNSTASH, "", 0 }, { "Git", "Pop Stash", M_GIT_POP, "", 0 },
    { "Git", "-", 0, "", 0 }, { "Git", "Annotate with Git Blame", M_GIT_BLAME, "", 0 }, { "Git", "Show Diff", M_GIT_DIFF, "", 0 }, { "Git", "Show History", M_GIT_HISTORY, "", 0 },
    { "Git", "Rollback Lines", M_GIT_ROLLBACK, "z", C | O }, { "Git", "-", 0, "", 0 }, { "Git", "Add Remote…", M_GIT_REMOTE, "", 0 },
};
static const struct { const char *key; int mods; const char *name; } RESERVED[] = {
    { "q", C, "Quit " APP_NAME " (macOS)" }, { "h", C, "Hide " APP_NAME " (macOS)" }, { "h", C | O, "Hide Others (macOS)" }, { "m", C, "Minimize (macOS)" },
};
static int inited;
static void keys_init(void) {
    if (inited) return;
    inited = 1;
    for (size_t i = 0; i < PAP_COUNTOF(MC); i++) { snprintf(MC[i].key, sizeof(MC[i].key), "%s", MC[i].dkey); MC[i].mods = MC[i].dmods; }
}
int keys_count(void) { keys_init(); return (int)PAP_COUNTOF(MC); }
MenuCmd *keys_at(int i) { keys_init(); return i >= 0 && i < (int)PAP_COUNTOF(MC) ? &MC[i] : NULL; }
void keys_label(const char *key, int mods, char *out, size_t cap) {
    static const struct { const char *k, *g; } NAMES[] = { { "Esc", "⎋" }, { "Up", "↑" }, { "Down", "↓" }, { "Left", "←" }, { "Right", "→" },
                                                            { "Return", "↩" }, { "Tab", "⇥" }, { "Space", "Space" }, { "Delete", "⌦" } };
    if (!key[0]) { snprintf(out, cap, "%s", ""); return; }
    const char *g = NULL;
    for (size_t i = 0; i < PAP_COUNTOF(NAMES); i++) if (!strcmp(key, NAMES[i].k)) g = NAMES[i].g;
    char up[12];
    snprintf(up, sizeof(up), "%s", key);
    if (!g && !up[1] && islower((unsigned char)up[0])) up[0] = (char)toupper((unsigned char)up[0]);
    snprintf(out, cap, "%s%s%s%s%s", (mods & MOD_CTRL) ? "⌃" : "", (mods & MOD_ALT) ? "⌥" : "", (mods & MOD_SHIFT) ? "⇧" : "", (mods & MOD_CMD) ? "⌘" : "", g ? g : up);
}
static int same(const char *a, int am, const char *b, int bm) { return a[0] && am == bm && !strcasecmp(a, b); }
int keys_conflict(int i, const char **sysname) {
    keys_init();
    if (sysname) *sysname = NULL;
    if (i < 0 || i >= (int)PAP_COUNTOF(MC) || !MC[i].tag || !MC[i].key[0]) return -1;
    for (size_t j = 0; j < PAP_COUNTOF(MC); j++)
        if ((int)j != i && MC[j].tag && same(MC[i].key, MC[i].mods, MC[j].key, MC[j].mods)) return (int)j;
    for (size_t j = 0; j < PAP_COUNTOF(RESERVED) && sysname; j++)
        if (same(MC[i].key, MC[i].mods, RESERVED[j].key, RESERVED[j].mods)) *sysname = RESERVED[j].name;
    return -1;
}
int keys_modified(int i) { keys_init(); return i >= 0 && i < (int)PAP_COUNTOF(MC) && (strcmp(MC[i].key, MC[i].dkey) || MC[i].mods != MC[i].dmods); }
static void keys_path(char *out, size_t cap) {
    char dir[1024];
    app_support(dir, sizeof(dir));
    snprintf(out, cap, "%s/settings.json", dir);
}
static void keys_save(void) {
    if (G.headless) return;
    JBuf b = { 0 };
    jb_raw(&b, "{\"keys\":{");
    int first = 1;
    for (size_t i = 0; i < PAP_COUNTOF(MC); i++) {
        if (!MC[i].tag || !keys_modified((int)i)) continue;
        char id[128];
        snprintf(id, sizeof(id), "%s/%s", MC[i].menu, MC[i].title);
        if (!first) jb_raw(&b, ",");
        first = 0;
        jb_str(&b, id);
        jb_raw(&b, ":{\"k\":");
        jb_str(&b, MC[i].key);
        jb_raw(&b, ",\"m\":");
        jb_int(&b, MC[i].mods);
        jb_raw(&b, "}");
    }
    jb_raw(&b, "},\"zoom\":");
    jb_num(&b, G.ui_zoom > 0 ? G.ui_zoom : 1);
    jb_raw(&b, "}");
    char p[1100];
    keys_path(p, sizeof(p));
    FILE *f = fopen(p, "w");
    if (f) { fwrite(b.s, 1, b.n, f); fclose(f); }
    jb_free(&b);
}
void settings_save(void) { keys_save(); }
static void apply(int i) { if (MC[i].tag) plat_set_key(MC[i].tag, MC[i].key, MC[i].mods); }
int keys_set(int i, const char *key, int mods) {
    keys_init();
    if (i < 0 || i >= (int)PAP_COUNTOF(MC) || !MC[i].tag) return -1;
    snprintf(MC[i].key, sizeof(MC[i].key), "%s", key);
    MC[i].mods = key[0] ? mods : 0;
    apply(i);
    keys_save();
    return 0;
}
void keys_reset(int i) { MenuCmd *m = keys_at(i); if (m) keys_set(i, m->dkey, m->dmods); }
void keys_reset_all(void) {
    keys_init();
    for (size_t i = 0; i < PAP_COUNTOF(MC); i++) { snprintf(MC[i].key, sizeof(MC[i].key), "%s", MC[i].dkey); MC[i].mods = MC[i].dmods; apply((int)i); }
    keys_save();
}
void keys_load(void) {
    keys_init();
    if (G.headless) return;
    char p[1100];
    keys_path(p, sizeof(p));
    FILE *f = fopen(p, "r");
    if (!f) return;
    char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    JArena ar = { 0 };
    JVal *v = json_parse(&ar, buf, n), *k = jget(v, "keys");
    G.ui_zoom = PAP_CLAMP(jnum(v, "zoom", 1), 0.5, 2.0);
    for (size_t i = 0; i < PAP_COUNTOF(MC); i++) {
        char id[128];
        snprintf(id, sizeof(id), "%s/%s", MC[i].menu, MC[i].title);
        JVal *e = MC[i].tag ? jget(k, id) : NULL;
        if (!e) continue;
        snprintf(MC[i].key, sizeof(MC[i].key), "%s", jstr(e, "k", ""));
        MC[i].mods = (int)jnum(e, "m", 0);
        apply((int)i);
    }
    json_arena_free(&ar);
}
