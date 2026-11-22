#include "toolkit.h"
#include <ctype.h>
static const char *const CN[34][2] = {
    { "NUL", "Null" }, { "SOH", "Start of Heading" }, { "STX", "Start of Text" }, { "ETX", "End of Text" }, { "EOT", "End of Transmission" },
    { "ENQ", "Enquiry" }, { "ACK", "Acknowledge" }, { "BEL", "Bell" }, { "BS", "Backspace" }, { "HT", "Horizontal Tab" }, { "LF", "Line Feed" },
    { "VT", "Vertical Tab" }, { "FF", "Form Feed" }, { "CR", "Carriage Return" }, { "SO", "Shift Out" }, { "SI", "Shift In" },
    { "DLE", "Data Link Escape" }, { "DC1", "Device Control 1 (XON)" }, { "DC2", "Device Control 2" }, { "DC3", "Device Control 3 (XOFF)" },
    { "DC4", "Device Control 4" }, { "NAK", "Negative Acknowledge" }, { "SYN", "Synchronous Idle" }, { "ETB", "End of Transmission Block" },
    { "CAN", "Cancel" }, { "EM", "End of Medium" }, { "SUB", "Substitute" }, { "ESC", "Escape" }, { "FS", "File Separator" },
    { "GS", "Group Separator" }, { "RS", "Record Separator" }, { "US", "Unit Separator" }, { "SP", "Space" }, { "DEL", "Delete" } };
const char *tk_ctrl_name(int c) {
    if (c >= 0 && c <= 32) return CN[c][1];
    return c == 127 ? CN[33][1] : NULL;
}
const char *tk_ctrl_key(int c, char *buf, size_t cap) {
    if (c >= 0 && c < 32) snprintf(buf, cap, "%s · ^%c", CN[c][0], c + 64);
    else if (c == 127) snprintf(buf, cap, "DEL · ^?");
    else if (c == 32) snprintf(buf, cap, "SP");
    else buf[0] = 0;
    return buf;
}
static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int byte_list(const char *s, uint8_t *out, int cap) {
    int n = 0;
    for (const char *p = s; *p;) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
        int k = 0, v = 0;
        while (p[k] && p[k] != ' ' && p[k] != ',' && p[k] != '\t') {
            int h = hexv((unsigned char)p[k]);
            if (h < 0 || k >= 2) return 0;
            v = v * 16 + h;
            k++;
        }
        if (!k || n >= cap) return 0;
        out[n++] = (uint8_t)v;
        p += k;
    }
    return n >= 2 ? n : 0;
}
int tk_parse(const char *in, TkInput *t) {
    memset(t, 0, sizeof(*t));
    while (*in == ' ' || *in == '\t') in++;
    size_t n = strlen(in);
    while (n && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\n')) n--;
    char s[512];
    snprintf(s, sizeof(s), "%.*s", (int)PAP_MIN(n, sizeof(s) - 1), in);
    if (!s[0]) return t->kind = TKK_EMPTY;
    if (s[0] == '"') {
        for (const char *p = s + 1; *p && *p != '"' && t->nbytes < (int)sizeof(t->bytes); p++) {
            int c = (unsigned char)*p;
            if (c == '\\' && p[1]) {
                p++;
                if (*p == 'x' && hexv((unsigned char)p[1]) >= 0) {
                    c = hexv((unsigned char)p[1]);
                    if (hexv((unsigned char)p[2]) >= 0) { c = c * 16 + hexv((unsigned char)p[2]); p++; }
                    p++;
                } else c = *p == 'n' ? 10 : *p == 't' ? 9 : *p == 'r' ? 13 : *p == '0' ? 0 : *p == 'a' ? 7 : *p == 'b' ? 8 : *p == 'f' ? 12 : *p == 'v' ? 11 : *p == 'e' ? 27 : (unsigned char)*p;
            }
            t->bytes[t->nbytes++] = (uint8_t)c;
        }
        return t->kind = TKK_TEXT;
    }
    int nd = 0, only01 = 1, seps = 0;
    for (const char *p = s; *p; p++) {
        if (*p == '0' || *p == '1') nd++;
        else if (*p == ' ' || *p == '_') seps++;
        else only01 = 0;
    }
    if (only01 && nd >= 4 && nd <= 64 && (seps || s[0] == '0')) {
        char b[80] = "0b";
        size_t k = 2;
        for (const char *p = s; *p && k + 1 < sizeof(b); p++) if (*p == '0' || *p == '1') b[k++] = *p;
        b[k] = 0;
        snprintf(s, sizeof(s), "%s", b);
        snprintf(t->how, sizeof(t->how), "binary — only 0 and 1%s; to mean decimal, start with 1–9", seps ? " in groups" : " with a leading 0");
    }
    int nb = t->how[0] ? 0 : byte_list(s, t->bytes, (int)sizeof(t->bytes));
    if (nb) { t->nbytes = nb; return t->kind = TKK_BYTES; }
    ConvVal v;
    if (!t->how[0]) {
        const char *q = s + (s[0] == '-' || s[0] == '+');
        if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) snprintf(t->how, sizeof(t->how), "hexadecimal (0x)");
        else if (q[0] == '0' && (q[1] == 'b' || q[1] == 'B')) snprintf(t->how, sizeof(t->how), "binary (0b)");
        else if (q[0] == '\'') snprintf(t->how, sizeof(t->how), "a character");
        else if (q[0] == '0' && q[1] >= '0' && q[1] <= '9' && !strpbrk(q, ".eE")) snprintf(t->how, sizeof(t->how), "octal — in C a leading 0 means octal; write 0b… for binary, 0x… for hex");
        else if (strpbrk(q, ".eE") && !(q[0] == '0' && (q[1] == 'x' || q[1] == 'X'))) snprintf(t->how, sizeof(t->how), "a floating-point number");
        else snprintf(t->how, sizeof(t->how), "decimal");
    }
    if (conv_parse(s, &v)) {
        t->u = v.u;
        t->nbits = v.is_float ? 64 : PAP_MAX(v.bits, 8);
        const char *q = s + (s[0] == '-' || s[0] == '+');
        int dig = 0, per = q[0] == '0' && (q[1] == 'b' || q[1] == 'B') ? 1 : q[0] == '0' && (q[1] == 'x' || q[1] == 'X') ? 4 : 0;
        for (const char *p = q + 2; per && *p; p++) dig += isxdigit((unsigned char)*p) != 0;
        while (!v.is_float && per && t->nbits < 64 && t->nbits < dig * per) t->nbits *= 2;
        snprintf(t->src, sizeof(t->src), "%s", s);
        return t->kind = v.is_float ? TKK_FLOAT : TKK_NUMBER;
    }
    t->nbytes = (int)PAP_MIN(strlen(s), sizeof(t->bytes));
    memcpy(t->bytes, s, (size_t)t->nbytes);
    return t->kind = TKK_TEXT;
}
static uint32_t tk_crc(const uint8_t *b, size_t n, int which) {
    uint32_t c = which == 0 ? 0 : which == 1 ? 0xFFFF : which == 2 ? 0 : which == 3 ? 0xFFFF : 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        if (which == 0) {
            c ^= b[i];
            for (int k = 0; k < 8; k++) c = (c & 0x80) ? ((c << 1) ^ 0x07) & 0xFF : (c << 1) & 0xFF;
        } else if (which == 1 || which == 2) {
            c ^= (uint32_t)b[i] << 8;
            for (int k = 0; k < 8; k++) c = (c & 0x8000) ? ((c << 1) ^ 0x1021) & 0xFFFF : (c << 1) & 0xFFFF;
        } else if (which == 3) {
            c ^= b[i];
            for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
        } else {
            c ^= b[i];
            for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
        }
    }
    return which == 4 ? ~c : c;
}
static int tk_base64(const uint8_t *b, size_t n, char *out, size_t cap) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t k = 0;
    for (size_t i = 0; i < n && k + 5 < cap; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16 | (i + 1 < n ? (uint32_t)b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        out[k++] = T[(v >> 18) & 63];
        out[k++] = T[(v >> 12) & 63];
        out[k++] = i + 1 < n ? T[(v >> 6) & 63] : '=';
        out[k++] = i + 2 < n ? T[v & 63] : '=';
    }
    out[k] = 0;
    return (int)k;
}
static int add(TkRow *r, int n, int max, const char *sect, const char *label, const char *value, const char *note) {
    if (n >= max) return n;
    snprintf(r[n].sect, sizeof(r[n].sect), "%s", sect);
    snprintf(r[n].label, sizeof(r[n].label), "%s", label);
    snprintf(r[n].value, sizeof(r[n].value), "%s", value);
    snprintf(r[n].note, sizeof(r[n].note), "%s", note ? note : "");
    return n + 1;
}
static uint64_t mask_of(int w) { return w >= 64 ? ~0ull : (1ull << w) - 1; }
static uint64_t swap_bytes(uint64_t x, int w) {
    uint64_t r = 0;
    for (int i = 0; i < w / 8; i++) r |= ((x >> (8 * i)) & 0xFF) << (8 * (w / 8 - 1 - i));
    return r;
}
static uint64_t rev_bits(uint64_t x, int w) {
    uint64_t r = 0;
    for (int i = 0; i < w; i++) r |= ((x >> i) & 1) << (w - 1 - i);
    return r;
}
static int bits_rows(const TkInput *t, TkRow *r, int n, int max) {
    int w = t->nbits;
    uint64_t x = t->u & mask_of(w);
    char v[200], nt[120];
    int pc = __builtin_popcountll(x);
    size_t k = 0;
    v[0] = 0;
    for (int b = w - 1, shown = 0; b >= 0 && k + 8 < sizeof(v); b--) {
        if (!((x >> b) & 1)) continue;
        if (shown++ == 24) { snprintf(v + k, sizeof(v) - k, " …"); break; }
        k += (size_t)snprintf(v + k, sizeof(v) - k, "%s%d", shown > 1 ? " " : "", b);
    }
    n = add(r, n, max, "BITS", "Set bits", x ? v : "none", "bit 0 is the lowest");
    k = 0;
    if (pc && pc <= 6) {
        for (int b = w - 1; b >= 0 && k + 24 < sizeof(v); b--) if ((x >> b) & 1) k += (size_t)snprintf(v + k, sizeof(v) - k, "%s(1%s << %d)", k ? " | " : "", b >= 31 ? "ull" : "u", b);
    } else snprintf(v, sizeof(v), "0x%llX%s", (unsigned long long)x, w > 32 ? "ull" : "u");
    n = add(r, n, max, "BITS", "As a mask", x ? v : "0", "set with |=, clear with &= ~, toggle with ^=, test with &");
    snprintf(v, sizeof(v), "%d of %d bits set", pc, w);
    n = add(r, n, max, "BITS", "Bit count", v, pc & 1 ? "odd parity" : "even parity");
    if (x) {
        snprintf(v, sizeof(v), "bit %d · bit %d", 63 - __builtin_clzll(x), __builtin_ctzll(x));
        n = add(r, n, max, "BITS", "Highest · lowest set", v, "__builtin_clz / __builtin_ctz");
        uint64_t lo = x & (~x + 1);
        if (!(x & (x - 1))) snprintf(v, sizeof(v), "yes — 1 << %d", __builtin_ctzll(x));
        else {
            int hb = 63 - __builtin_clzll(x);
            if (hb < 63) snprintf(v, sizeof(v), "no — next %llu, previous %llu", (unsigned long long)(1ull << (hb + 1)), (unsigned long long)(1ull << hb));
            else snprintf(v, sizeof(v), "no — previous %llu", (unsigned long long)(1ull << hb));
        }
        n = add(r, n, max, "BITS", "Power of two", v, NULL);
        snprintf(v, sizeof(v), "%llu byte%s", (unsigned long long)lo, lo == 1 ? "" : "s");
        n = add(r, n, max, "BITS", "Aligned to", v, "the largest power of two that divides it");
    }
    snprintf(v, sizeof(v), "0x%0*llX", w / 4, (unsigned long long)(~x & mask_of(w)));
    snprintf(nt, sizeof(nt), "~x in %d bits", w);
    n = add(r, n, max, "BITS", "Inverted", v, nt);
    if (w >= 16) {
        snprintf(v, sizeof(v), "0x%0*llX", w / 4, (unsigned long long)swap_bytes(x, w));
        snprintf(nt, sizeof(nt), "__builtin_bswap%d — little ↔ big-endian", w);
        n = add(r, n, max, "BITS", "Bytes swapped", v, nt);
    }
    snprintf(v, sizeof(v), "0x%0*llX", w / 4, (unsigned long long)rev_bits(x, w));
    n = add(r, n, max, "BITS", "Bits reversed", v, "bit 0 ↔ the highest bit (LSB-first serial, some CRCs)");
    uint64_t g = x ^ (x >> 1), dg = x;
    for (int s = 1; s < 64; s <<= 1) dg ^= dg >> s;
    snprintf(v, sizeof(v), "0x%llX · decoded from Gray 0x%llX", (unsigned long long)g, (unsigned long long)(dg & mask_of(w)));
    n = add(r, n, max, "BITS", "Gray code", v, "rotary encoders: one bit changes per step");
    if (x < 100000000ull) {
        uint64_t bcd = 0, d = x;
        for (int i = 0; d; i++, d /= 10) bcd |= (d % 10) << (4 * i);
        int ok = 1;
        uint64_t dec = 0, mul = 1;
        for (uint64_t q = x; q; q >>= 4, mul *= 10) { if ((q & 15) > 9) ok = 0; dec += (q & 15) * mul; }
        if (ok && x) snprintf(v, sizeof(v), "0x%llX · read as BCD: %llu", (unsigned long long)bcd, (unsigned long long)dec);
        else snprintf(v, sizeof(v), "0x%llX", (unsigned long long)bcd);
        n = add(r, n, max, "BITS", "BCD", v, "RTC chips and 7-segment drivers store one digit per nibble");
    }
    int64_t sv = w < 64 && (x >> (w - 1)) & 1 ? (int64_t)(x | ~mask_of(w)) : (int64_t)x;
    if (w == 8) snprintf(v, sizeof(v), "Q7 %.6f", (double)sv / 128.0);
    else if (w == 16) snprintf(v, sizeof(v), "Q15 %.6f · Q8.8 %.5f", (double)sv / 32768.0, (double)sv / 256.0);
    else if (w == 32) snprintf(v, sizeof(v), "Q31 %.9f · Q16.16 %.6f", (double)sv / 2147483648.0, (double)sv / 65536.0);
    else snprintf(v, sizeof(v), "Q32.32 %.9f", (double)sv / 4294967296.0);
    return add(r, n, max, "BITS", "Fixed point", v, "the same bits read as a signed fraction (DSP, sensors)");
}
static int bytes_rows(const TkInput *t, TkRow *r, int n, int max) {
    const uint8_t *b = t->bytes;
    int nb = t->nbytes;
    char v[200];
    size_t k = 0;
    int chars = 0;
    for (int i = 0; i < nb; i++) chars += (b[i] & 0xC0) != 0x80;
    snprintf(v, sizeof(v), "%d byte%s", nb, nb == 1 ? "" : "s");
    char nt[120];
    snprintf(nt, sizeof(nt), "%d character%s in UTF-8 · sizeof a C string literal: %d", chars, chars == 1 ? "" : "s", nb + 1);
    n = add(r, n, max, "BYTES", "Length", v, t->kind == TKK_TEXT ? nt : NULL);
    for (int i = 0; i < nb && k + 5 < sizeof(v); i++) k += (size_t)snprintf(v + k, sizeof(v) - k, "%s%02x", i ? " " : "", b[i]);
    n = add(r, n, max, "BYTES", "Hex", v, NULL);
    k = 0;
    for (int i = 0; i < nb && k + 5 < sizeof(v); i++) k += (size_t)snprintf(v + k, sizeof(v) - k, "%s%u", i ? " " : "", b[i]);
    n = add(r, n, max, "BYTES", "Decimal", v, NULL);
    k = 0;
    for (int i = 0; i < nb && k + 10 < sizeof(v); i++) {
        if (i) v[k++] = ' ';
        for (int q = 7; q >= 0; q--) v[k++] = (b[i] >> q) & 1 ? '1' : '0';
    }
    v[k] = 0;
    n = add(r, n, max, "BYTES", "Binary", v, NULL);
    k = 0;
    v[k++] = '"';
    for (int i = 0; i < nb && k + 6 < sizeof(v); i++) {
        uint8_t c = b[i];
        const char *e = c == 10 ? "\\n" : c == 9 ? "\\t" : c == 13 ? "\\r" : c == 0 ? "\\0" : c == '"' ? "\\\"" : c == '\\' ? "\\\\" : NULL;
        if (e) k += (size_t)snprintf(v + k, sizeof(v) - k, "%s", e);
        else if (c < 32 || c == 127 || (c >= 0x80 && t->kind == TKK_BYTES)) k += (size_t)snprintf(v + k, sizeof(v) - k, "\\x%02x", c);
        else v[k++] = (char)c;
    }
    snprintf(v + k, sizeof(v) - k, "\"");
    n = add(r, n, max, "BYTES", "C string", v, NULL);
    k = (size_t)snprintf(v, sizeof(v), "{ ");
    for (int i = 0; i < nb && k + 8 < sizeof(v); i++) k += (size_t)snprintf(v + k, sizeof(v) - k, "%s0x%02x", i ? ", " : "", b[i]);
    snprintf(v + k, sizeof(v) - k, " }");
    n = add(r, n, max, "BYTES", "C array", v, "uint8_t data[] = …");
    tk_base64(b, (size_t)nb, v, sizeof(v));
    n = add(r, n, max, "BYTES", "Base64", v, NULL);
    if (nb == 2 || nb == 4 || nb == 8) {
        uint64_t le = 0, be = 0;
        for (int i = 0; i < nb; i++) { le |= (uint64_t)b[i] << (8 * i); be = (be << 8) | b[i]; }
        snprintf(v, sizeof(v), "%llu · 0x%0*llX", (unsigned long long)le, nb * 2, (unsigned long long)le);
        snprintf(nt, sizeof(nt), "uint%d_t, little-endian (ARM, x86)", nb * 8);
        n = add(r, n, max, "BYTES", "As integer LE", v, nt);
        snprintf(v, sizeof(v), "%llu · 0x%0*llX", (unsigned long long)be, nb * 2, (unsigned long long)be);
        snprintf(nt, sizeof(nt), "uint%d_t, big-endian (network order)", nb * 8);
        n = add(r, n, max, "BYTES", "As integer BE", v, nt);
        if (nb == 4) { uint32_t w = (uint32_t)le; float f; memcpy(&f, &w, 4); snprintf(v, sizeof(v), "%.9g", (double)f); n = add(r, n, max, "BYTES", "As float LE", v, NULL); }
        if (nb == 8) { double d; memcpy(&d, &le, 8); snprintf(v, sizeof(v), "%.17g", d); n = add(r, n, max, "BYTES", "As double LE", v, NULL); }
    }
    static const char *const cn[5][2] = { { "CRC-8", "poly 0x07, init 0x00 (SMBus, ATM)" }, { "CRC-16/CCITT-FALSE", "poly 0x1021, init 0xFFFF" },
                                          { "CRC-16/XMODEM", "poly 0x1021, init 0x0000" }, { "CRC-16/MODBUS", "poly 0x8005 reflected, init 0xFFFF — low byte sent first" },
                                          { "CRC-32", "poly 0x04C11DB7 reflected — zip, Ethernet, PNG" } };
    for (int i = 0; i < 5; i++) {
        snprintf(v, sizeof(v), i == 0 ? "0x%02X" : i < 4 ? "0x%04X" : "0x%08X", tk_crc(b, (size_t)nb, i));
        n = add(r, n, max, "CHECKSUMS", cn[i][0], v, cn[i][1]);
    }
    unsigned sum = 0, x = 0;
    for (int i = 0; i < nb; i++) { sum += b[i]; x ^= b[i]; }
    snprintf(v, sizeof(v), "0x%02X · two's complement 0x%02X", sum & 0xFF, (0x100 - (sum & 0xFF)) & 0xFF);
    n = add(r, n, max, "CHECKSUMS", "Sum of bytes", v, "the two's complement makes the total 0 (Intel HEX, NMEA-style frames)");
    snprintf(v, sizeof(v), "0x%02X", x & 0xFF);
    n = add(r, n, max, "CHECKSUMS", "XOR of bytes", v, "NMEA 0183 and many serial protocols");
    for (int i = 0; i < nb && i < 48; i++) {
        uint32_t cp = b[i];
        int len = 1;
        if (t->kind == TKK_TEXT && b[i] >= 0xC0) {
            len = b[i] >= 0xF0 ? 4 : b[i] >= 0xE0 ? 3 : 2;
            if (i + len > nb) len = 1;
            else {
                cp = b[i] & (len == 2 ? 31u : len == 3 ? 15u : 7u);
                for (int q = 1; q < len; q++) cp = (cp << 6) | (b[i + q] & 63u);
            }
        }
        char lab[40], cc[64];
        conv_char(cp, cc, sizeof(cc));
        snprintf(lab, sizeof(lab), "[%d]", i);
        if (len > 1) snprintf(v, sizeof(v), "%s · U+%04X · %d bytes", cc, cp, len);
        else snprintf(v, sizeof(v), "%-4u 0x%02X  0b%d%d%d%d_%d%d%d%d", b[i], b[i], (b[i] >> 7) & 1, (b[i] >> 6) & 1, (b[i] >> 5) & 1, (b[i] >> 4) & 1, (b[i] >> 3) & 1, (b[i] >> 2) & 1, (b[i] >> 1) & 1, b[i] & 1);
        n = add(r, n, max, "CHARACTERS", lab, v, len > 1 ? NULL : cc);
        i += len - 1;
    }
    return n;
}
int tk_rows(const TkInput *t, TkRow *rows, int max) {
    int n = 0;
    if (t->kind == TKK_NUMBER || t->kind == TKK_FLOAT) {
        ConvVal v;
        ConvRow cr[24];
        int nc = conv_parse(t->src, &v) ? conv_rows(&v, cr, 24) : 0;
        n = add(rows, n, max, t->kind == TKK_FLOAT ? "FLOATING POINT" : "NUMBER", "Read as", t->how, NULL);
        for (int i = 0; i < nc; i++) n = add(rows, n, max, t->kind == TKK_FLOAT ? "FLOATING POINT" : "NUMBER", cr[i].label, cr[i].value, cr[i].note);
        if (t->kind == TKK_NUMBER) n = bits_rows(t, rows, n, max);
        else {
            float f = (float)v.d;
            uint32_t fb;
            memcpy(&fb, &f, 4);
            char val[200];
            snprintf(val, sizeof(val), "sign %u · exponent %u − 127 = %d · fraction 0x%06X", fb >> 31, (fb >> 23) & 255, (int)((fb >> 23) & 255) - 127, fb & 0x7FFFFF);
            n = add(rows, n, max, "FLOATING POINT", "float fields", val, "value = (−1)^sign × 1.fraction × 2^exponent");
            uint64_t db;
            memcpy(&db, &v.d, 8);
            snprintf(val, sizeof(val), "sign %u · exponent %u − 1023 = %d · fraction 0x%013llX", (unsigned)(db >> 63), (unsigned)((db >> 52) & 2047), (int)((db >> 52) & 2047) - 1023, (unsigned long long)(db & 0xFFFFFFFFFFFFFull));
            n = add(rows, n, max, "FLOATING POINT", "double fields", val, NULL);
        }
    } else if (t->kind == TKK_TEXT || t->kind == TKK_BYTES) n = bytes_rows(t, rows, n, max);
    return n;
}
