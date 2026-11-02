#include "conv.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
static const char *const CTRL[33] = { "NUL", "SOH", "STX", "ETX", "EOT", "ENQ", "ACK", "BEL", "BS", "HT", "LF", "VT", "FF", "CR", "SO", "SI", "DLE",
                                      "DC1", "DC2", "DC3", "DC4", "NAK", "SYN", "ETB", "CAN", "EM", "SUB", "ESC", "FS", "GS", "RS", "US", "space" };
static const char *esc_of(uint32_t c) {
    switch (c) {
    case 0: return "\\0";
    case 7: return "\\a";
    case 8: return "\\b";
    case 9: return "\\t";
    case 10: return "\\n";
    case 11: return "\\v";
    case 12: return "\\f";
    case 13: return "\\r";
    case 27: return "\\e";
    case 39: return "\\'";
    case 92: return "\\\\";
    default: return NULL;
    }
}
static int utf8_enc(uint32_t c, char *o) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | (c >> 6)); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xE0 | (c >> 12)); o[1] = (char)(0x80 | ((c >> 6) & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xF0 | (c >> 18)); o[1] = (char)(0x80 | ((c >> 12) & 63)); o[2] = (char)(0x80 | ((c >> 6) & 63)); o[3] = (char)(0x80 | (c & 63));
    return 4;
}
void conv_char(uint32_t c, char *out, size_t cap) {
    const char *e = esc_of(c);
    if (c < 32) snprintf(out, cap, e ? "'%s'  %s" : "%s", e ? e : CTRL[c], CTRL[c]);
    else if (c == 32) snprintf(out, cap, "' '  space");
    else if (c == 127) snprintf(out, cap, "DEL");
    else if (e) snprintf(out, cap, "'%s'", e);
    else if (c < 127) snprintf(out, cap, "'%c'", (char)c);
    else if (c < 0xA0) snprintf(out, cap, "U+%04X  C1 control (Latin-1 0x%02X)", c, c);
    else if (c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF)) {
        char u[5] = { 0 };
        int n = utf8_enc(c, u);
        char hx[16] = "";
        size_t k = 0;
        for (int i = 0; i < n && k + 4 < sizeof(hx); i++) k += (size_t)snprintf(hx + k, sizeof(hx) - k, "%s%02X", i ? " " : "", (unsigned char)u[i]);
        snprintf(out, cap, c < 256 ? "U+%04X %s  (UTF-8 %s, Latin-1 0x%02X)" : "U+%04X %s  (UTF-8 %s)", c, u, hx, c);
    } else snprintf(out, cap, "not a character");
}
static int bad_char(ConvVal *v) {
    snprintf(v->err, sizeof(v->err), "a character literal looks like 'A' or '\\n'");
    return 0;
}
static int parse_char(const char *s, ConvVal *v) {
    const char *p = s + 1;
    uint32_t c;
    if (!*p || *p == '\'') return bad_char(v);
    if (*p == '\\') {
        p++;
        char *e;
        switch (*p) {
        case 0: return bad_char(v);
        case 'n': c = 10; p++; break;
        case 't': c = 9; p++; break;
        case 'r': c = 13; p++; break;
        case 'a': c = 7; p++; break;
        case 'b': c = 8; p++; break;
        case 'f': c = 12; p++; break;
        case 'v': c = 11; p++; break;
        case 'e': c = 27; p++; break;
        case 'x': c = (uint32_t)strtoul(p + 1, &e, 16); p = e; break;
        default:
            if (*p >= '0' && *p <= '7') { c = (uint32_t)strtoul(p, &e, 8); p = e; }
            else c = (unsigned char)*p++;
        }
    } else {
        const unsigned char *u = (const unsigned char *)p;
        int n = u[0] < 0x80 ? 1 : (u[0] >> 5) == 6 ? 2 : (u[0] >> 4) == 14 ? 3 : (u[0] >> 3) == 30 ? 4 : 1;
        c = n == 1 ? u[0] : n == 2 ? u[0] & 31 : n == 3 ? u[0] & 15 : u[0] & 7;
        int i = 1;
        for (; i < n && u[i]; i++) c = (c << 6) | (u[i] & 63);
        if (i < n) return bad_char(v);
        p += i;
    }
    if (*p != '\'' && *p) return bad_char(v);
    v->u = c;
    v->bits = c < 256 ? 8 : c < 65536 ? 16 : 32;
    v->ok = 1;
    return 1;
}
int conv_parse(const char *in, ConvVal *v) {
    memset(v, 0, sizeof(*v));
    char s[160];
    size_t k = 0;
    while (*in == ' ' || *in == '\t') in++;
    int chr = *in == '\'';
    for (const char *p = in; *p && k + 1 < sizeof(s); p++) {
        if (!chr && (*p == '_' || *p == '\'' || *p == ' ')) continue;
        s[k++] = *p;
    }
    while (k && (s[k - 1] == ' ' || s[k - 1] == '\t')) k--;
    s[k] = 0;
    if (!k) { snprintf(v->err, sizeof(v->err), "type a number: 42 · 0x2A · 0b101010 · 052 · 'A' · 3.14"); return 0; }
    if (chr) return parse_char(s, v);
    if (k == 1 && !isdigit((unsigned char)s[0])) { v->u = (unsigned char)s[0]; v->bits = 8; v->ok = 1; return 1; }
    if ((unsigned char)s[0] >= 0x80) { char q[160]; snprintf(q, sizeof(q), "'%s'", s); return parse_char(q, v); }
    const char *p = s;
    int neg = 0;
    if (*p == '-' || *p == '+') { neg = *p == '-'; p++; }
    int hex = (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'));
    int flt = !hex && (strchr(p, '.') || strpbrk(p, "eE") || ((s[k - 1] == 'f' || s[k - 1] == 'F') && !strpbrk(p, "xX")));
    if (flt || (hex && strpbrk(p, "pP."))) {
        char *e;
        errno = 0;
        double d = strtod(p, &e);
        while (*e == 'f' || *e == 'F' || *e == 'l' || *e == 'L') e++;
        if (*e || e == p) { snprintf(v->err, sizeof(v->err), "“%s” is not a number", s); return 0; }
        v->d = neg ? -d : d;
        v->is_float = 1;
        v->neg = v->d < 0;
        v->bits = 64;
        v->ok = 1;
        return 1;
    }
    uint64_t u = 0;
    const char *q;
    errno = 0;
    char *e = NULL;
    if (hex) { q = p + 2; u = strtoull(q, &e, 16); }
    else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) {
        q = p + 2;
        size_t bi = 0;
        for (int i = 0; (q[bi] == '0' || q[bi] == '1') && i < 65; i++, bi++) {
            if (u >> 63) { errno = ERANGE; break; }
            u = (u << 1) | (uint64_t)(q[bi] == '1');
        }
        e = s + (q - s) + bi;
    } else if (p[0] == '0' && (p[1] == 'o' || p[1] == 'O')) { q = p + 2; u = strtoull(q, &e, 8); }
    else if (p[0] == '0' && isdigit((unsigned char)p[1])) { q = p; u = strtoull(q, &e, 8); }
    else { q = p; u = strtoull(q, &e, 10); }
    if (!e || e == q) { snprintf(v->err, sizeof(v->err), "“%s” is not a number", s); return 0; }
    while (*e && strchr("uUlLzZ", *e)) e++;
    if (*e) {
        if (*e >= '0' && *e <= '9') snprintf(v->err, sizeof(v->err), "“%c” is not a digit in this base", *e);
        else snprintf(v->err, sizeof(v->err), "“%s” is not a number", s);
        return 0;
    }
    if (errno == ERANGE) { snprintf(v->err, sizeof(v->err), "too big for 64 bits"); return 0; }
    if (neg && u > (1ull << 63)) { snprintf(v->err, sizeof(v->err), "too small for 64 bits"); return 0; }
    v->neg = neg && u;
    v->u = neg ? (uint64_t)0 - u : u;
    if (v->neg) {
        int64_t sv = (int64_t)v->u;
        v->bits = sv >= -128 ? 8 : sv >= -32768 ? 16 : sv >= INT32_MIN ? 32 : 64;
    } else v->bits = u <= 0xFF ? 8 : u <= 0xFFFF ? 16 : u <= 0xFFFFFFFFull ? 32 : 64;
    v->ok = 1;
    return 1;
}
static uint64_t mask_of(int bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }
static void bin_str(uint64_t u, int bits, char *out, size_t cap) {
    size_t k = 0;
    if (cap > 3) { out[k++] = '0'; out[k++] = 'b'; }
    for (int b = bits - 1; b >= 0 && k + 2 < cap; b--) {
        out[k++] = (u >> b) & 1 ? '1' : '0';
        if (b && b % 4 == 0 && k + 2 < cap) out[k++] = '_';
    }
    out[k] = 0;
}
static int add(ConvRow *rows, int n, int max, const char *label, const char *value, const char *note) {
    if (n >= max) return n;
    snprintf(rows[n].label, sizeof(rows[n].label), "%s", label);
    snprintf(rows[n].value, sizeof(rows[n].value), "%s", value);
    snprintf(rows[n].note, sizeof(rows[n].note), "%s", note ? note : "");
    return n + 1;
}
int conv_rows(const ConvVal *v, ConvRow *rows, int max) {
    int n = 0;
    char b[160], nt[96];
    if (!v->ok) return 0;
    if (v->is_float) {
        float f = (float)v->d;
        uint32_t fb;
        uint64_t db;
        memcpy(&fb, &f, 4);
        memcpy(&db, &v->d, 8);
        snprintf(b, sizeof(b), "%.17g", v->d);
        n = add(rows, n, max, "Decimal", b, "double");
        snprintf(b, sizeof(b), "%.9g", (double)f);
        n = add(rows, n, max, "As float", b, (double)f == v->d ? "exact" : "rounded to 32 bits");
        snprintf(b, sizeof(b), "0x%08X", fb);
        snprintf(nt, sizeof(nt), "sign %u · exponent %u · mantissa 0x%06X", fb >> 31, (fb >> 23) & 0xFF, fb & 0x7FFFFF);
        n = add(rows, n, max, "float bits", b, nt);
        snprintf(b, sizeof(b), "0x%016llX", (unsigned long long)db);
        snprintf(nt, sizeof(nt), "sign %llu · exponent %llu", (unsigned long long)(db >> 63), (unsigned long long)((db >> 52) & 0x7FF));
        n = add(rows, n, max, "double bits", b, nt);
        bin_str(fb, 32, b, sizeof(b));
        n = add(rows, n, max, "float binary", b, "1 sign · 8 exponent · 23 mantissa bits");
        snprintf(b, sizeof(b), "%a", v->d);
        n = add(rows, n, max, "Hex float", b, "C99 %a / 0x1.8p+1 syntax");
        snprintf(b, sizeof(b), "%e", v->d);
        n = add(rows, n, max, "Scientific", b, NULL);
        if (fabs(v->d) < 9.2e18) {
            long long iv = (long long)v->d;
            snprintf(b, sizeof(b), "%lld  (0x%llX)", iv, (unsigned long long)iv);
            n = add(rows, n, max, "(int) cast", b, "truncated toward zero");
        }
        return n;
    }
    int bits = v->bits;
    uint64_t m = v->u & mask_of(bits);
    if (v->neg) snprintf(b, sizeof(b), "%lld", (long long)(int64_t)v->u);
    else snprintf(b, sizeof(b), "%llu", (unsigned long long)v->u);
    n = add(rows, n, max, "Decimal", b, v->neg ? "signed" : NULL);
    if (v->neg) {
        snprintf(b, sizeof(b), "%llu", (unsigned long long)m);
        snprintf(nt, sizeof(nt), "the same %d bits read as uint%d_t", bits, bits);
        n = add(rows, n, max, "Unsigned", b, nt);
    } else if (bits < 64 && (m >> (bits - 1)) & 1) {
        snprintf(b, sizeof(b), "%lld", (long long)(m | ~mask_of(bits)));
        snprintf(nt, sizeof(nt), "the same %d bits read as int%d_t", bits, bits);
        n = add(rows, n, max, "Signed", b, nt);
    }
    snprintf(b, sizeof(b), "0x%0*llX", bits / 4, (unsigned long long)m);
    snprintf(nt, sizeof(nt), "%d-bit", bits);
    n = add(rows, n, max, "Hexadecimal", b, nt);
    snprintf(b, sizeof(b), "0%llo", (unsigned long long)m);
    n = add(rows, n, max, "Octal", b, "C octal starts with 0");
    bin_str(m, bits, b, sizeof(b));
    n = add(rows, n, max, "Binary", b, nt);
    if (!v->neg && v->u <= 0x10FFFF) {
        conv_char((uint32_t)v->u, b, sizeof(b));
        n = add(rows, n, max, v->u < 128 ? "ASCII" : "Character", b, v->u < 128 ? NULL : "Unicode");
    }
    size_t k = 0;
    for (int i = 0; i < bits / 8 && k + 4 < sizeof(b); i++) k += (size_t)snprintf(b + k, sizeof(b) - k, "%s%02llX", i ? " " : "", (unsigned long long)((m >> (i * 8)) & 0xFF));
    n = add(rows, n, max, "Bytes in memory", b, "little-endian (Apple silicon, x86) — lowest byte first");
    if (v->neg) {
        k = 0;
        for (int w = bits; w <= 64 && k + 30 < sizeof(b); w *= 2) k += (size_t)snprintf(b + k, sizeof(b) - k, "%s0x%0*llX", w > bits ? "  " : "", w / 4, (unsigned long long)(v->u & mask_of(w)));
        n = add(rows, n, max, "Two's complement", b, "8 / 16 / 32 / 64 bits");
    }
    const char *fit = v->neg ? (bits == 8 ? "int8_t (signed char) and wider" : bits == 16 ? "int16_t (short) and wider" : bits == 32 ? "int32_t (int) and wider" : "int64_t (long long)")
                             : (v->u <= 127 ? "char, int8_t, uint8_t and wider" : v->u <= 255 ? "uint8_t (unsigned char), int16_t and wider" : v->u <= 32767 ? "int16_t (short) and wider"
                                : v->u <= 65535 ? "uint16_t, int32_t and wider" : v->u <= 2147483647ull ? "int32_t (int) and wider" : v->u <= 4294967295ull ? "uint32_t, int64_t" : v->u <= 9223372036854775807ull ? "int64_t (long long)" : "uint64_t only");
    n = add(rows, n, max, "Fits in", fit, NULL);
    return n;
}
int conv_literal(const char *s, size_t n) {
    if (!n || n > 80) return 0;
    if (s[0] == '\'') return n >= 3 && s[n - 1] == '\'';
    size_t i = s[0] == '-' ? 1 : 0;
    if (i >= n || !(isdigit((unsigned char)s[i]) || (s[i] == '.' && i + 1 < n && isdigit((unsigned char)s[i + 1])))) return 0;
    for (; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && s[i] != '.' && s[i] != '\'' && s[i] != '_' && !((s[i] == '+' || s[i] == '-') && i && strchr("eEpP", s[i - 1]))) return 0;
    return 1;
}
int conv_summary(const char *lit, char *out, size_t cap) {
    ConvVal v;
    if (!conv_parse(lit, &v)) return 0;
    if (v.is_float) {
        float f = (float)v.d;
        uint32_t fb;
        memcpy(&fb, &f, 4);
        snprintf(out, cap, "%s = %.17g · float bits 0x%08X · %a", lit, v.d, fb, v.d);
        return 1;
    }
    char bin[100], ch[96] = "";
    uint64_t m = v.u & mask_of(v.bits);
    bin_str(m, v.bits, bin, sizeof(bin));
    if (!v.neg && v.u < 0x110000) { char c[96]; conv_char((uint32_t)v.u, c, sizeof(c)); snprintf(ch, sizeof(ch), " = %s", c); }
    if (v.neg) snprintf(out, cap, "%s = %lld = 0x%0*llX = %s (%d-bit)", lit, (long long)(int64_t)v.u, v.bits / 4, (unsigned long long)m, bin, v.bits);
    else snprintf(out, cap, "%s = %llu = 0x%llX = 0%llo = %s%s", lit, (unsigned long long)v.u, (unsigned long long)v.u, (unsigned long long)v.u, bin, ch);
    return 1;
}
