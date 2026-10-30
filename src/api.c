#include "api.h"
#include "lang.h"
#include <compression.h>
#include <ctype.h>
#include <unistd.h>
extern const unsigned char api_lz[];
extern const unsigned int api_lz_len, api_raw_len;
typedef struct { char id[8]; ApiEnt *e; int n, cap; } ApiSet;
static ApiSet SETS[4];
static int nsets = -1;
static char *RAW;
static int idc(int c) { return c == '_' || (c & 0x80) || isalnum(c); }
static void api_load(void) {
    if (nsets >= 0) return;
    nsets = 0;
    RAW = xmalloc((size_t)api_raw_len + 1);
    size_t got = compression_decode_buffer((uint8_t *)RAW, api_raw_len, api_lz, api_lz_len, NULL, COMPRESSION_LZFSE);
    RAW[got] = 0;
    ApiSet *s = NULL;
    for (char *p = RAW; *p;) {
        char *nl = strchr(p, '\n');
        if (!nl) nl = p + strlen(p);
        char *next = *nl ? nl + 1 : nl;
        *nl = 0;
        if (*p == '#') {
            s = nsets < 4 ? &SETS[nsets++] : NULL;
            if (s) snprintf(s->id, sizeof(s->id), "%s", p + 1);
        } else if (s) {
            char *f[6];
            int k = 1;
            f[0] = p;
            for (char *q = p; *q && k < 6; q++)
                if (*q == '\t') { *q = 0; f[k++] = q + 1; }
            if (k == 6) {
                PAP_GROW(s->e, s->cap, s->n + 1);
                s->e[s->n++] = (ApiEnt){ f[0], f[2], f[3], f[4], f[5], f[1][0] };
            }
        }
        p = next;
    }
}
static int set_id(const char *id) {
    api_load();
    for (int i = 0; i < nsets; i++)
        if (!strcmp(SETS[i].id, id)) return i;
    return -1;
}
int api_set(const char *id) { return set_id(id); }
int api_range(int set, const char *scope, int *lo) {
    api_load();
    *lo = 0;
    if (set < 0 || set >= nsets) return 0;
    const ApiSet *s = &SETS[set];
    int a = 0, b = s->n;
    while (a < b) { int m = (a + b) / 2; if (strcmp(s->e[m].scope, scope) < 0) a = m + 1; else b = m; }
    int c = a, e = s->n;
    while (c < e) { int m = (c + e) / 2; if (strcmp(s->e[m].scope, scope) <= 0) c = m + 1; else e = m; }
    *lo = a;
    return c - a;
}
const ApiEnt *api_ent(int set, int i) { return set >= 0 && set < nsets && i >= 0 && i < SETS[set].n ? &SETS[set].e[i] : NULL; }
static int ncmp(const char *s, const char *name, size_t n) {
    int c = strncmp(s, name, n);
    return c ? c : s[n] != 0;
}
static const ApiEnt *find(int set, const char *scope, const char *name, size_t n) {
    int lo, cnt = api_range(set, scope, &lo), a = lo, b = lo + cnt;
    if (!cnt) return NULL;
    const ApiEnt *e = SETS[set].e;
    while (a < b) { int m = (a + b) / 2; if (ncmp(e[m].name, name, n) < 0) a = m + 1; else b = m; }
    return a < lo + cnt && !ncmp(e[a].name, name, n) ? &e[a] : NULL;
}
static int has_scope(int set, const char *scope) {
    int lo;
    return set >= 0 && api_range(set, scope, &lo) > 0;
}
static void add(ApiCtx *c, int set, const char *scope) {
    if (set < 0 || c->n >= 3) return;
    c->s[c->n].set = set;
    snprintf(c->s[c->n].scope, sizeof(c->s[0].scope), "%s", scope);
    c->n++;
}
static int cpp_scope(int ps, int cs, const char *ty, ApiCtx *c) {
    char s[160];
    const char *last = strrchr(ty, ':');
    last = last ? last + 1 : ty;
    if (!*last) return 0;
    if (ps >= 0 && has_scope(ps, ty)) { add(c, ps, ty); return 1; }
    snprintf(s, sizeof(s), "std::%s", ty);
    if (ps >= 0 && has_scope(ps, s)) { add(c, ps, s); return 1; }
    snprintf(s, sizeof(s), "std::%s", last);
    if (ps >= 0 && has_scope(ps, s)) { add(c, ps, s); return 1; }
    if (cs >= 0 && has_scope(cs, last)) { add(c, cs, last); return 1; }
    return 0;
}
static int infer_c(const char *t, int end, const char *w, int ps, int cs, ApiCtx *c) {
    int wl = (int)strlen(w), tries = 0;
    for (int p = end - wl; p >= 0 && tries < 64; p--) {
        if (memcmp(t + p, w, (size_t)wl) || (p > 0 && idc((unsigned char)t[p - 1])) || idc((unsigned char)t[p + wl])) continue;
        tries++;
        int q = p;
        while (q > 0 && strchr(" \t\n*&", t[q - 1])) q--;
        if (q > 0 && t[q - 1] == '>') {
            int i = q - 1, dep = 0;
            for (; i >= 0; i--) {
                if (t[i] == '>') dep++;
                else if (t[i] == '<' && !--dep) break;
            }
            if (i < 0) continue;
            q = i;
            while (q > 0 && t[q - 1] == ' ') q--;
        }
        int r = q;
        while (r > 0 && (idc((unsigned char)t[r - 1]) || t[r - 1] == ':')) r--;
        if (r == q || q - r >= 120) continue;
        char ty[128];
        snprintf(ty, sizeof(ty), "%.*s", q - r, t + r);
        if (cpp_scope(ps, cs, ty, c)) return 1;
    }
    return 0;
}
static int go_pkg(Doc *d, int gs, const char *name, char *path, size_t cap) {
    uint64_t hn = PAP_MIN(d->len, (uint64_t)32768);
    char *h = doc_text(d, 0, hn);
    size_t nl = strlen(name);
    for (char *q = strchr(h, '"'); q; q = strchr(q + 1, '"')) {
        char *e = strchr(q + 1, '"'), *ls = q;
        if (!e || memchr(q, '\n', (size_t)(e - q))) continue;
        while (ls > h && ls[-1] != '\n') ls--;
        char pre[64] = { 0 };
        int k = 0;
        for (char *x = ls; x < q && k < 63; x++) if (*x != ' ' && *x != '\t') pre[k++] = *x;
        pre[k] = 0;
        const char *alias = !strncmp(pre, "import", 6) ? pre + 6 : pre;
        int ok = 1;
        for (const char *x = alias; *x; x++) ok &= idc((unsigned char)*x) || *x == '.';
        if (!ok) { q = e; continue; }
        const char *pe = e, *ps = pe;
        while (ps > q + 1 && ps[-1] != '/') ps--;
        if (ps[0] == 'v' && isdigit((unsigned char)ps[1]) && ps > q + 2) { pe = ps - 1; ps = pe; while (ps > q + 1 && ps[-1] != '/') ps--; }
        int hit = *alias ? !strcmp(alias, name) : (size_t)(pe - ps) == nl && !memcmp(ps, name, nl);
        if (hit) { snprintf(path, cap, "%.*s", (int)(e - q - 1), q + 1); free(h); return 1; }
        q = e;
    }
    free(h);
    int lo, cnt = api_range(gs, "", &lo);
    size_t best = 0;
    for (int i = lo; i < lo + cnt; i++) {
        const ApiEnt *e = &SETS[gs].e[i];
        if (e->kind != 'p' || strcmp(e->name, name)) continue;
        const char *a = strchr(e->sig, '"'), *b = a ? strchr(a + 1, '"') : NULL;
        if (!b || (best && (size_t)(b - a - 1) >= best)) continue;
        best = (size_t)(b - a - 1);
        snprintf(path, cap, "%.*s", (int)best, a + 1);
    }
    return best > 0;
}
static int go_ret(const char *sig, char *out, size_t cap) {
    const char *p = strchr(sig, '(');
    int dep = 0;
    for (; p && *p; p++) {
        if (*p == '(') dep++;
        else if (*p == ')' && !--dep) break;
    }
    if (!p || !*p) return 0;
    p++;
    while (*p == ' ' || *p == '(' || *p == '*') p++;
    size_t k = 0;
    while ((idc((unsigned char)*p) || *p == '.') && k + 1 < cap) out[k++] = *p++;
    out[k] = 0;
    return k > 0;
}
static int go_type(Doc *d, int gs, const char *qual, const char *cur, ApiCtx *c) {
    char path[160], s[192];
    const char *dot = strchr(qual, '.');
    if (dot) {
        char pk[64];
        snprintf(pk, sizeof(pk), "%.*s", (int)(dot - qual), qual);
        if (!go_pkg(d, gs, pk, path, sizeof(path))) return 0;
        snprintf(s, sizeof(s), "%s.%s", path, dot + 1);
    } else {
        if (!cur) return 0;
        snprintf(s, sizeof(s), "%s.%s", cur, qual);
    }
    if (!has_scope(gs, s)) return 0;
    add(c, gs, s);
    return 1;
}
static int infer_go(Doc *d, const char *t, int end, const char *w, int gs, ApiCtx *c) {
    int wl = (int)strlen(w), tries = 0;
    for (int p = end - wl; p >= 0 && tries < 64; p--) {
        if (memcmp(t + p, w, (size_t)wl) || (p > 0 && idc((unsigned char)t[p - 1])) || idc((unsigned char)t[p + wl])) continue;
        tries++;
        int r = p + wl, decl = 0;
        while (t[r] == ' ') r++;
        for (int it = 0; it < 4 && t[r] == ','; it++) {
            r++;
            while (t[r] == ' ') r++;
            while (idc((unsigned char)t[r])) r++;
            while (t[r] == ' ') r++;
        }
        if (t[r] == ':' && t[r + 1] == '=') r += 2;
        else if (t[r] == '=' && t[r + 1] != '=') r++;
        else decl = 1;
        while (t[r] == ' ' || t[r] == '&' || t[r] == '*') r++;
        int a = r;
        while (idc((unsigned char)t[r])) r++;
        if (t[r] == '.' && idc((unsigned char)t[r + 1])) { r++; while (idc((unsigned char)t[r])) r++; }
        if (r == a || r - a >= 120) continue;
        char q[128];
        snprintf(q, sizeof(q), "%.*s", r - a, t + a);
        if (decl || t[r] == '{') { if (go_type(d, gs, q, NULL, c)) return 1; continue; }
        if (t[r] != '(') continue;
        char *dot = strchr(q, '.'), path[160], ret[128];
        if (!dot) continue;
        *dot = 0;
        if (!go_pkg(d, gs, q, path, sizeof(path))) continue;
        const ApiEnt *fe = find(gs, path, dot + 1, strlen(dot + 1));
        if (fe && go_ret(fe->sig, ret, sizeof(ret)) && go_type(d, gs, ret, path, c)) return 1;
    }
    return 0;
}
int api_ctx(Doc *d, uint64_t start, ApiCtx *c) {
    memset(c, 0, sizeof(*c));
    const char *id = lang_get(d->lang)->id;
    int lc = !strcmp(id, "c") || !strcmp(id, "objc"), lp = !strcmp(id, "cpp") || !strcmp(id, "cuda") || !strcmp(id, "objcpp"),
        lg = !strcmp(id, "go");
    if (!lc && !lp && !lg) return 0;
    int cs = set_id("c"), ps = lp ? set_id("cpp") : -1, gs = lg ? set_id("go") : -1;
    c->go = lg;
    int b1 = start ? doc_byte(d, start - 1) : -1, b2 = start > 1 ? doc_byte(d, start - 2) : -1;
    int op = b1 == '.' ? '.' : b1 == '>' && b2 == '-' ? '>' : b1 == ':' && b2 == ':' ? ':' : 0;
    if (!op) {
        if (lg) add(c, gs, "");
        else {
            uint64_t hn = PAP_MIN(d->len, (uint64_t)262144);
            char *h = lp ? doc_text(d, 0, hn) : NULL;
            if (h && pap_memmem(h, hn, "using namespace std", 19)) add(c, ps, "std");
            free(h);
            add(c, cs, "");
        }
        return c->n;
    }
    uint64_t a = start > 65536 ? start - 65536 : 0;
    char *t = doc_text(d, a, start);
    int n = (int)(start - a), j = n - (op == '.' ? 1 : 2);
    c->member = -1;
    int k = j;
    while (k > 0 && idc((unsigned char)t[k - 1])) k--;
    if (k == j || j - k >= 100) { free(t); return 0; }
    char w[128];
    snprintf(w, sizeof(w), "%.*s", j - k, t + k);
    if (op == ':' && lp) {
        int q = k;
        for (int it = 0; it < 4 && q >= 2 && t[q - 1] == ':' && t[q - 2] == ':'; it++) {
            int r = q - 2;
            while (r > 0 && idc((unsigned char)t[r - 1])) r--;
            if (r == q - 2) break;
            q = r;
        }
        char ty[128];
        snprintf(ty, sizeof(ty), "%.*s", PAP_MIN(j - q, 127), t + q);
        if (cpp_scope(ps, -1, ty, c)) c->member = 1;
    } else if (op != ':' && !lg) {
        if (infer_c(t, k, w, ps, cs, c)) c->member = 1;
    } else if (op == '.' && lg) {
        char path[160];
        if (infer_go(d, t, k, w, gs, c)) c->member = 1;
        else if (go_pkg(d, gs, w, path, sizeof(path)) && has_scope(gs, path)) { add(c, gs, path); c->member = 1; }
    }
    free(t);
    return c->member == 1 ? c->n : 0;
}
const ApiEnt *api_lookup(const ApiCtx *c, const char *name, size_t n) {
    for (int i = 0; i < c->n; i++) {
        const ApiEnt *e = find(c->s[i].set, c->s[i].scope, name, n);
        if (e) return e;
    }
    return NULL;
}
const ApiEnt *api_at(Doc *d, uint64_t a, uint64_t b) {
    ApiCtx c;
    if (b <= a || b - a > 100 || !api_ctx(d, a, &c)) return NULL;
    char w[128];
    doc_read(d, a, b - a, w);
    return api_lookup(&c, w, (size_t)(b - a));
}
static int split(const ApiEnt *e, int go, int *pa, int *pb, int cap) {
    const char *s = e->sig, *nm = NULL;
    size_t nl = strlen(e->name);
    for (const char *q = strstr(s, e->name); q; q = strstr(q + 1, e->name))
        if ((q == s || !idc((unsigned char)q[-1])) && (q[nl] == '(' || q[nl] == '[')) { nm = q; break; }
    if (!nm) return -1;
    const char *p = nm + nl;
    if (*p == '[') {
        int dep = 0;
        for (; *p; p++) {
            if (*p == '[') dep++;
            else if (*p == ']' && !--dep) { p++; break; }
        }
    }
    if (*p != '(') return -1;
    const char *open = go ? "([{" : "([{<", *close = go ? ")]}" : ")]}>";
    int k = 0, dep = 0;
    const char *st = p + 1;
    for (const char *q = p + 1; *q; q++) {
        int cl = strchr(close, *q) != NULL;
        if (strchr(open, *q)) dep++;
        else if (cl && dep) dep--;
        else if ((cl && !dep) || (*q == ',' && !dep)) {
            const char *x = st, *y = q;
            while (x < y && *x == ' ') x++;
            while (y > x && y[-1] == ' ') y--;
            if (y > x && k < cap && !(y - x == 4 && !memcmp(x, "void", 4) && !k && cl)) { pa[k] = (int)(x - s); pb[k] = (int)(y - s); k++; }
            if (cl) return k;
            st = q + 1;
        }
    }
    return k;
}
int api_params(const ApiEnt *e, int *pa, int *pb, int cap) { return split(e, e->sig[0] == 'f' && !strncmp(e->sig, "func", 4), pa, pb, cap); }
static void esc(char *out, size_t cap, size_t *k, const char *s, size_t n) {
    for (size_t i = 0; i < n && *k + 3 < cap; i++) {
        if (s[i] == '$' || s[i] == '}' || s[i] == '\\') out[(*k)++] = '\\';
        out[(*k)++] = s[i];
    }
    out[*k] = 0;
}
int api_snippet(const ApiEnt *e, int go, char *out, size_t cap) {
    int pa[16], pb[16], n = split(e, go, pa, pb, 16), tab = 1;
    if (n < 0 || cap < 64) return 0;
    size_t k = 0;
    esc(out, cap, &k, e->name, strlen(e->name));
    out[k++] = '(';
    int var = 0;
    for (int i = 0; i < n; i++) {
        const char *x = e->sig + pa[i], *y = e->sig + pb[i];
        if ((y - x == 3 && !memcmp(x, "...", 3)) || (go && !strncmp(x, "...", 3))) { var = 1; break; }
        const char *eq = memchr(x, '=', (size_t)(y - x));
        if (eq && !go) { y = eq; while (y > x && y[-1] == ' ') y--; }
        if (!go) {
            const char *fp = strstr(x, "(*");
            if (fp && fp < y) {
                x = fp + 2;
                y = x;
                while (idc((unsigned char)*y)) y++;
            } else {
                while (y > x && y[-1] == ']') { while (y > x && y[-1] != '[') y--; if (y > x) y--; }
                const char *z = y;
                while (z > x && idc((unsigned char)z[-1])) z--;
                if (z < y) x = z;
            }
        }
        if (k + 16 >= cap) return 0;
        k += (size_t)snprintf(out + k, cap - k, "%s${%d:", i ? ", " : "", tab++);
        esc(out, cap, &k, x, (size_t)(y - x));
        if (k + 2 >= cap) return 0;
        out[k++] = '}';
    }
    if (k + 16 >= cap) return 0;
    if (var) k += (size_t)snprintf(out + k, cap - k, "$%d", tab);
    snprintf(out + k, cap - k, ")$0");
    return 1;
}
const ApiEnt *api_call(Doc *d, uint64_t off, int *argi) {
    uint64_t a = off > 4096 ? off - 4096 : 0;
    char *t = doc_text(d, a, off);
    int n = (int)(off - a), dep = 0, commas = 0, i = n - 1, ls = n, qn = 0, lq = -1;
    while (ls > 0 && t[ls - 1] != '\n') ls--;
    for (int x = ls; x < n; x++)
        if (t[x] == '"' && (x == ls || t[x - 1] != '\\')) { qn++; lq = x; }
    if (qn & 1) i = lq - 1;
    for (; i >= 0; i--) {
        char ch = t[i];
        if (ch == '"' || ch == '\'') {
            int j = i - 1;
            while (j >= 0 && t[j] != '\n' && !(t[j] == ch && (j == 0 || t[j - 1] != '\\'))) j--;
            if (j >= 0 && t[j] == ch) i = j;
            continue;
        }
        if (ch == ')' || ch == ']' || ch == '}') dep++;
        else if (ch == '(' || ch == '[' || ch == '{') { if (!dep) break; dep--; }
        else if (ch == ',' && !dep) commas++;
        else if (ch == ';' && !dep) { i = -1; break; }
    }
    const ApiEnt *r = NULL;
    if (i >= 0 && t[i] == '(') {
        int e = i;
        while (e > 0 && t[e - 1] == ' ') e--;
        int s = e;
        while (s > 0 && idc((unsigned char)t[s - 1])) s--;
        ApiCtx c;
        if (s < e && api_ctx(d, a + (uint64_t)s, &c)) r = api_lookup(&c, t + s, (size_t)(e - s));
        if (r && !strchr("fF", r->kind)) r = NULL;
    }
    free(t);
    *argi = commas;
    return r;
}
static char MAN_SDK[1024];
void api_man_sdk(const char *sdk) { snprintf(MAN_SDK, sizeof(MAN_SDK), "%s/usr/share/man", sdk ? sdk : ""); }
int api_man(const char *name, const ApiEnt *e, char *path, size_t cap) {
    const char *const dirs[] = {
        MAN_SDK[0] == '/' ? MAN_SDK : "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/share/man",
        "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/share/man",
        "/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/share/man",
        "/usr/share/man", "/opt/homebrew/share/man", "/usr/local/share/man",
    };
    char pg[3][96], sec[3][8];
    int nc = 0;
    if (e && e->ref[0]) {
        const char *p = strchr(e->ref, '(');
        if (p && p - e->ref < 90) {
            snprintf(pg[nc], sizeof(pg[0]), "%.*s", (int)(p - e->ref), e->ref);
            snprintf(sec[nc], sizeof(sec[0]), "%.*s", (int)strcspn(p + 1, ")"), p + 1);
            nc++;
        }
    }
    for (const char *s = "32"; *s && strlen(name) < 90; s++) {
        snprintf(pg[nc], sizeof(pg[0]), "%s", name);
        snprintf(sec[nc], sizeof(sec[0]), "%c", *s);
        nc++;
    }
    for (int i = 0; i < nc; i++) {
        for (const char *x = pg[i]; *x; x++)
            if (!idc((unsigned char)*x)) return 0;
        for (size_t k = 0; k < PAP_COUNTOF(dirs); k++) {
            snprintf(path, cap, "%s/man%s/%s.%s", dirs[k], sec[i], pg[i], sec[i]);
            if (access(path, R_OK) == 0) return 1;
        }
    }
    return 0;
}
char *api_man_render(const char *path, size_t *n) {
    char cmd[1200];
    *n = 0;
    if (strchr(path, '\'') || access("/usr/bin/mandoc", X_OK)) return NULL;
    snprintf(cmd, sizeof(cmd), "/usr/bin/mandoc -T utf8 -O width=78 '%s' 2>/dev/null", path);
    FILE *f = popen(cmd, "r");
    if (!f) return NULL;
    size_t cap = 1 << 16, k = 0, got;
    char *b = xmalloc(cap);
    while ((got = fread(b + k, 1, cap - k - 1, f)) > 0) {
        k += got;
        if (cap - k < 4096) { cap *= 2; b = xrealloc(b, cap); }
    }
    pclose(f);
    size_t o = 0;
    for (size_t i = 0; i < k; i++) {
        if (b[i] == '\b') {
            while (o && ((unsigned char)b[o - 1] & 0xC0) == 0x80) o--;
            if (o) o--;
            continue;
        }
        b[o++] = b[i];
    }
    b[o] = 0;
    *n = o;
    if (!o) { free(b); return NULL; }
    return b;
}
