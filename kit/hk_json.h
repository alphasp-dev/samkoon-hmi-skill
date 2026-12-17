/*
 * hk_json.h - reads JSON text into a small tree. Used by hk_gateway.h for its settings file and
 * for the messages that arrive over MQTT.
 *
 *   HkJson n[64];
 *   char err[96];
 *   int root = json_parse(text, n, 64, err, sizeof err);     text is changed: strings are decoded in it
 *   int t = json_get(n, root, "temp");                       -1 if there is none
 *
 * Comments (two slashes to the end of the line) are allowed, for settings files written by hand.
 */
#ifndef HK_JSON_H
#define HK_JSON_H
#include "hk_base.h"

enum { J_NULL, J_BOOL, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT };
typedef struct {
    int type;
    const char *key;               /* its name in the object around it, or NULL */
    const char *str;               /* J_STRING */
    double num;                    /* J_NUMBER; J_BOOL 0 or 1 */
    int child, next;               /* the first value inside, the next one beside; -1 = none */
    int line;                      /* for error messages, from 1 */
} HkJson;

typedef struct { char *s, *at; HkJson *n; int cnt, max, line, depth; const char *bad; } HkJsonIn;

HK void json_space(HkJsonIn *j)
{
    for (;; j->at++) {
        if (*j->at == '\n') j->line++;
        else if (j->at[0] == '/' && j->at[1] == '/') { while (j->at[1] && j->at[1] != '\n') j->at++; }
        else if (*j->at != ' ' && *j->at != '\t' && *j->at != '\r') return;
    }
}

HK int json_hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int c = p[i], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v << 4 | d;
    }
    return v;
}

/* Decodes the string at j->at (its opening quote) in place. */
HK const char *json_string(HkJsonIn *j)
{
    static const char ESC[] = "\"\"\\\\//b\bf\fn\nr\rt\t";     /* pairs: as written, as meant */
    char *w = ++j->at, *start = w;
    for (;;) {
        unsigned char c = (unsigned char)*j->at;
        if (c == '"') { j->at++; *w = 0; return start; }
        if (c < 32) { j->bad = c ? "a line break inside a text" : "a text without its closing quote"; return NULL; }
        if (c != '\\') { *w++ = (char)c; j->at++; continue; }
        j->at++;
        const char *k = strchr(ESC, *j->at);
        if (*j->at == 'u') {
            int u = json_hex4(j->at + 1);
            if (u < 0) { j->bad = "a bad \\u character"; return NULL; }
            j->at += 5;
            if (u >= 0xD800 && u < 0xDC00 && j->at[0] == '\\' && j->at[1] == 'u') {
                int lo = json_hex4(j->at + 2);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); j->at += 6; }
            }
            if (u < 0x80) *w++ = (char)u;                       /* never longer than its \u form */
            else if (u < 0x800) { *w++ = (char)(0xC0 | u >> 6); *w++ = (char)(0x80 | (u & 63)); }
            else if (u < 0x10000) { *w++ = (char)(0xE0 | u >> 12); *w++ = (char)(0x80 | (u >> 6 & 63)); *w++ = (char)(0x80 | (u & 63)); }
            else { *w++ = (char)(0xF0 | u >> 18); *w++ = (char)(0x80 | (u >> 12 & 63)); *w++ = (char)(0x80 | (u >> 6 & 63)); *w++ = (char)(0x80 | (u & 63)); }
        } else if (*j->at && k && (k - ESC) % 2 == 0) { *w++ = k[1]; j->at++; }
        else { j->bad = "a bad \\ character"; return NULL; }
    }
}

HK int json_value(HkJsonIn *j)
{
    json_space(j);
    if (j->cnt >= j->max) { j->bad = "too many values"; return -1; }
    if (j->depth > 12) { j->bad = "nested too deep"; return -1; }
    int me = j->cnt++;
    j->n[me] = (HkJson){ .type = J_NULL, .child = -1, .next = -1, .line = j->line };
    char c = *j->at;
    if (c == '{' || c == '[') {
        char end = c == '{' ? '}' : ']';
        int last = -1;
        j->n[me].type = c == '{' ? J_OBJECT : J_ARRAY;
        j->at++; j->depth++;
        json_space(j);
        if (*j->at == end) { j->at++; j->depth--; return me; }
        for (;;) {
            const char *key = NULL;
            json_space(j);
            if (c == '{') {
                if (*j->at != '"') { j->bad = "a name in quotes was expected"; return -1; }
                if (!(key = json_string(j))) return -1;
                json_space(j);
                if (*j->at != ':') { j->bad = "a colon was expected after the name"; return -1; }
                j->at++;
            }
            int kid = json_value(j);
            if (kid < 0) return -1;
            j->n[kid].key = key;
            if (last < 0) j->n[me].child = kid; else j->n[last].next = kid;
            last = kid;
            json_space(j);
            if (*j->at == ',') { j->at++; continue; }
            if (*j->at == end) { j->at++; j->depth--; return me; }
            j->bad = end == '}' ? "a comma or } was expected" : "a comma or ] was expected";
            return -1;
        }
    }
    if (c == '"') { j->n[me].type = J_STRING; return (j->n[me].str = json_string(j)) ? me : -1; }
    if (!strncmp(j->at, "true", 4)) { j->n[me].type = J_BOOL; j->n[me].num = 1; j->at += 4; return me; }
    if (!strncmp(j->at, "false", 5)) { j->n[me].type = J_BOOL; j->at += 5; return me; }
    if (!strncmp(j->at, "null", 4)) { j->at += 4; return me; }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char *e;
        j->n[me].type = J_NUMBER;
        j->n[me].num = strtod(j->at, &e);
        if (e > j->at && isfinite(j->n[me].num)) { j->at = e; return me; }
    }
    j->bad = c ? "a value was expected" : "the text ends too early";
    return -1;
}

/* Returns the root (0), or -1 with the reason and the line in err. */
HK int json_parse(char *s, HkJson *n, int max, char *err, size_t nerr)
{
    HkJsonIn j = { .s = s, .at = s, .n = n, .max = max, .line = 1 };
    if (!strncmp(s, "\xEF\xBB\xBF", 3)) j.at += 3;             /* Notepad's byte-order mark */
    int root = json_value(&j);
    if (root >= 0) { json_space(&j); if (*j.at) { j.bad = "something after the end"; root = -1; } }
    if (root < 0 && err) snprintf(err, nerr, "line %d: %s", j.line, j.bad);
    return root;
}

HK int json_get(const HkJson *n, int obj, const char *key)
{
    if (obj < 0 || n[obj].type != J_OBJECT) return -1;
    for (int i = n[obj].child; i >= 0; i = n[i].next) if (!strcmp(n[i].key, key)) return i;
    return -1;
}

/* Writes s as a JSON string, quotes included, at out[*at]; stops at the end of the buffer. */
HK void json_put(char *out, size_t max, size_t *at, const char *s)
{
    #define JP(c) do { if (*at + 1 < max) out[(*at)++] = (char)(c); } while (0)
    JP('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { JP('\\'); JP(c); }
        else if (c < 32) { char h[8]; snprintf(h, sizeof h, "\\u%04x", c); for (int i = 0; h[i]; i++) JP(h[i]); }
        else JP(c);
    }
    JP('"');
    out[*at < max ? *at : max - 1] = 0;
    #undef JP
}

#endif
