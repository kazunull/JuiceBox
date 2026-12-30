#include <stdlib.h>
#include <string.h>

#include "json_scan.h"

const char *js_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
        p++;
    return p;
}

static int utf8_put(char *out, size_t out_size, size_t *o, unsigned cp)
{
    char tmp[4];
    int n;
    if (cp < 0x80)        { tmp[0] = (char)cp; n = 1; }
    else if (cp < 0x800)  { tmp[0] = (char)(0xC0 | (cp >> 6)); tmp[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp < 0x10000){ tmp[0] = (char)(0xE0 | (cp >> 12)); tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
                            tmp[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
    else                  { tmp[0] = (char)(0xF0 | (cp >> 18)); tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
                            tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); tmp[3] = (char)(0x80 | (cp & 0x3F)); n = 4; }
    if (*o + (size_t)n >= out_size) return 0;
    memcpy(out + *o, tmp, (size_t)n);
    *o += (size_t)n;
    return 1;
}

static unsigned hex4(const char *p)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
    }
    return v;
}

/* p zeigt auf '"'. Dekodiert nach out (darf NULL sein). Gibt Zeiger hinter das schliessende '"' zurueck. */
const char *js_string(const char *p, const char *end, char *out, size_t out_size)
{
    size_t o = 0;
    if (p >= end || *p != '"') return NULL;
    p++;
    while (p < end && *p != '"') {
        char c = *p++;
        if (c == '\\' && p < end) {
            char e = *p++;
            unsigned cp = 0;
            switch (e) {
            case 'n': cp = '\n'; break;
            case 't': cp = '\t'; break;
            case 'r': cp = '\r'; break;
            case 'b': cp = '\b'; break;
            case 'f': cp = '\f'; break;
            case 'u':
                if (end - p < 4) return NULL;
                cp = hex4(p); p += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = hex4(p + 2);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p += 6;
                    }
                }
                break;
            default: cp = (unsigned char)e; break; /* \" \\ \/ */
            }
            if (out) utf8_put(out, out_size, &o, cp);
        } else if (out && o + 1 < out_size) {
            out[o++] = c;
        }
    }
    if (out && out_size) out[o] = '\0';
    return (p < end) ? p + 1 : NULL;
}

const char *js_skip_value(const char *p, const char *end)
{
    p = js_ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return js_string(p, end, NULL, 0);
    if (*p == '{' || *p == '[') {
        char closing[128];
        size_t depth = 0;
        while (p < end) {
            if (*p == '"') { p = js_string(p, end, NULL, 0); if (!p) return NULL; continue; }
            if (*p == '{' || *p == '[') {
                if (depth == sizeof(closing)) return NULL;
                closing[depth++] = *p == '{' ? '}' : ']';
            } else if (*p == '}' || *p == ']') {
                if (*p != closing[--depth]) return NULL;
                if (!depth) return p + 1;
            }
            p++;
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']')
        p++;
    return p;
}

const char *js_field(const char *object, const char *end, const char *key)
{
    if (!object || object >= end || *object != '{') return NULL;
    const char *p = object + 1;
    while ((p = js_ws(p, end)) < end && *p == '"') {
        char name[64];
        p = js_string(p, end, name, sizeof(name));
        if (!p) break;
        p = js_ws(p, end);
        if (p >= end || *p++ != ':') break;
        p = js_ws(p, end);
        if (p >= end) break;
        if (!strcmp(name, key)) return p;
        p = js_skip_value(p, end);
        if (!p) break;
        p = js_ws(p, end);
        if (p >= end || *p++ != ',') break;
    }
    return NULL;
}

const char *js_list_first(const char *p, const char *end)
{
    if (!p || p >= end || *p != '[') return NULL;
    p = js_ws(p + 1, end);
    return p < end && *p != ',' && *p != '}' ? p : NULL;
}

const char *js_list_next(const char *p, const char *end)
{
    if (!p || p >= end) return NULL;
    const char *next = js_skip_value(p, end);
    if (!next || next <= p) return NULL;
    p = js_ws(next, end);
    if (p >= end) return NULL;
    if (*p == ']') return p;
    if (*p != ',') return NULL;
    p = js_ws(p + 1, end);
    return p < end && !strchr(",]}", *p) ? p : NULL;
}

int js_int(const char *p, int min, int max, int *out)
{
    if (!p) return 0;
    char *stop;
    long v = strtol(p, &stop, 10);
    if (stop == p || v < min || v > max || !strchr(",]}", *stop) || !*stop) return 0;
    *out = (int)v;
    return 1;
}

int js_text(const char *p, const char *end, char *out, size_t size)
{
    return out && size && p && js_string(p, end, out, size) && *out;
}
