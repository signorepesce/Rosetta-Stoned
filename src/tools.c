#include "tools.h"
#include "lang.h"
#include "rpc.h"
#include <pthread.h>
#include <stdatomic.h>
#include <ctype.h>
extern void app_post_wakeup(void);
static ToolRow *ROWS;
static int NROWS;
static atomic_int STATE;
static int first_tool(const char *cmd, char *out, size_t cap) {
    if (!cmd || !*cmd) return 0;
    if (!strncmp(cmd, "builtin:", 8)) { snprintf(out, cap, "built-in"); return 2; }
    while (*cmd == ' ') cmd++;
    if (*cmd == '{') return 0;
    size_t k = 0;
    while (*cmd && *cmd != ' ' && k + 1 < cap) out[k++] = *cmd++;
    out[k] = 0;
    return k > 0;
}
static void detect(ToolRow *r, const char *name, char *path, size_t cap) {
    if (!name[0]) return;
    if (!strcmp(name, "built-in")) { snprintf(path, cap, "built into Rosetta Stoned"); return; }
    if (!tool_resolve(name, path, cap)) path[0] = 0;
    (void)r;
}
static void *detect_main(void *arg) {
    (void)arg;
    int n = lang_count();
    ToolRow *rows = xcalloc((size_t)n, sizeof(ToolRow));
    int k = 0;
    for (int i = 1; i < n; i++) {
        const Lang *L = lang_get(i);
        if (!L->run && !L->lsp && !L->debug && !L->build) continue;
        ToolRow *r = &rows[k++];
        r->lang = i;
        if (L->build && first_tool(L->build, r->run, sizeof(r->run))) {}
        else first_tool(L->run, r->run, sizeof(r->run));
        if (!strcmp(r->run, "mkdir")) first_tool(L->run, r->run, sizeof(r->run));
        if (L->debug) {
            if (!strcmp(L->debug, "lldb")) snprintf(r->dbg, sizeof(r->dbg), "lldb-dap");
            else first_tool(L->debug, r->dbg, sizeof(r->dbg));
        }
        if (L->lsp) {
            char alts[1024];
            snprintf(alts, sizeof(alts), "%s", L->lsp);
            char *save = NULL;
            for (char *a = strtok_r(alts, ";", &save); a; a = strtok_r(NULL, ";", &save)) {
                char nm[128];
                while (*a == ' ') a++;
                if (!first_tool(a, nm, sizeof(nm))) continue;
                if (!r->lsp[0]) snprintf(r->lsp, sizeof(r->lsp), "%s", nm);
                char path[1024];
                if (tool_resolve(nm, path, sizeof(path))) {
                    snprintf(r->lsp, sizeof(r->lsp), "%s", nm);
                    snprintf(r->lsp_path, sizeof(r->lsp_path), "%s", path);
                    break;
                }
            }
        }
        detect(r, r->run, r->run_path, sizeof(r->run_path));
        detect(r, r->dbg, r->dbg_path, sizeof(r->dbg_path));
        snprintf(r->install, sizeof(r->install), "%s", L->install_lsp ? L->install_lsp : L->install_debug ? L->install_debug : "");
    }
    ROWS = rows;
    NROWS = k;
    atomic_store(&STATE, 2);
    app_post_wakeup();
    return NULL;
}
void tools_detect(void) {
    int expected = 0;
    if (!atomic_compare_exchange_strong(&STATE, &expected, 1)) {
        if (expected == 2) { atomic_store(&STATE, 1); }
        else return;
    }
    pthread_t th;
    pthread_create(&th, NULL, detect_main, NULL);
    pthread_detach(th);
}
int tools_rows(const ToolRow **out) {
    if (atomic_load(&STATE) != 2 && !ROWS) return -1;
    *out = ROWS;
    return NROWS;
}
