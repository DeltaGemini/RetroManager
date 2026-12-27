#include "json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p, *end;
    char *err;
    size_t err_size;
    int depth;
} Parser;

static void fail(Parser *ps, const char *why) {
    if (ps->err && ps->err_size && !ps->err[0]) snprintf(ps->err, ps->err_size, "%s", why);
}

static void skip_space(Parser *ps) {
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\n' || *ps->p == '\r' || *ps->p == '\t')) ps->p++;
}

static int hex4(const char *p) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return -1;
    }
    return v;
}

static char *put_utf8(char *o, unsigned cp) {
    if (cp < 0x80) *o++ = (char)cp;
    else if (cp < 0x800) { *o++ = (char)(0xC0 | (cp >> 6)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { *o++ = (char)(0xE0 | (cp >> 12)); *o++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    else { *o++ = (char)(0xF0 | (cp >> 18)); *o++ = (char)(0x80 | ((cp >> 12) & 0x3F)); *o++ = (char)(0x80 | ((cp >> 6) & 0x3F)); *o++ = (char)(0x80 | (cp & 0x3F)); }
    return o;
}

/* At the opening quote. Returns a malloc'd, unescaped copy. */
static char *parse_string(Parser *ps) {
    const char *p = ps->p + 1;
    size_t cap = 0;
    for (const char *q = p; q < ps->end && *q != '"'; q++) { if (*q == '\\') q++; cap++; }
    char *out = malloc(cap * 3 / 2 + 8), *o = out;
    if (!out) { fail(ps, "out of memory"); return NULL; }
    while (p < ps->end && *p != '"') {
        if (*p != '\\') { *o++ = *p++; continue; }
        if (++p >= ps->end) break;
        switch (*p++) {
        case 'n': *o++ = '\n'; break;
        case 't': *o++ = '\t'; break;
        case 'r': *o++ = '\r'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'u': {
            if (ps->end - p < 4 || hex4(p) < 0) { free(out); fail(ps, "bad \\u escape"); return NULL; }
            unsigned cp = (unsigned)hex4(p);
            p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && ps->end - p >= 6 && p[0] == '\\' && p[1] == 'u' && hex4(p + 2) >= 0) {
                unsigned lo = (unsigned)hex4(p + 2);
                if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
            }
            o = put_utf8(o, cp);
            break;
        }
        default: *o++ = p[-1];   /* \" \\ \/ */
        }
    }
    if (p >= ps->end) { free(out); fail(ps, "unterminated string"); return NULL; }
    *o = 0;
    ps->p = p + 1;
    return out;
}

static int parse_value(Parser *ps, JVal *v);

static int grow(JVal *v, int *cap) {
    if (v->count < *cap) return 1;
    *cap = *cap ? *cap * 2 : 8;
    JVal *items = realloc(v->items, (size_t)*cap * sizeof *items);
    if (!items) return 0;
    v->items = items;
    if (v->type == J_OBJ) {
        char **keys = realloc(v->keys, (size_t)*cap * sizeof *keys);
        if (!keys) return 0;
        v->keys = keys;
    }
    return 1;
}

static int parse_container(Parser *ps, JVal *v, char close) {
    int cap = 0;
    ps->p++;
    skip_space(ps);
    if (ps->p < ps->end && *ps->p == close) { ps->p++; return 1; }
    for (;;) {
        skip_space(ps);
        if (!grow(v, &cap)) { fail(ps, "out of memory"); return 0; }
        if (v->type == J_OBJ) {
            if (ps->p >= ps->end || *ps->p != '"') { fail(ps, "expected a name"); return 0; }
            char *key = parse_string(ps);
            if (!key) return 0;
            v->keys[v->count] = key;
            skip_space(ps);
            if (ps->p >= ps->end || *ps->p != ':') { free(key); fail(ps, "expected ':'"); return 0; }
            ps->p++;
        }
        JVal *slot = &v->items[v->count];
        memset(slot, 0, sizeof *slot);
        v->count++;   /* counted first, so json_free sees (and frees) a half-parsed item */
        if (!parse_value(ps, slot)) return 0;
        skip_space(ps);
        if (ps->p < ps->end && *ps->p == ',') { ps->p++; continue; }
        if (ps->p < ps->end && *ps->p == close) { ps->p++; return 1; }
        fail(ps, "expected ',' or the end of the list");
        return 0;
    }
}

static int parse_value(Parser *ps, JVal *v) {
    skip_space(ps);
    if (ps->p >= ps->end) { fail(ps, "unexpected end"); return 0; }
    if (++ps->depth > 64) { fail(ps, "nested too deeply"); return 0; }
    int ok = 1;
    char c = *ps->p;
    if (c == '{') { v->type = J_OBJ; ok = parse_container(ps, v, '}'); }
    else if (c == '[') { v->type = J_ARR; ok = parse_container(ps, v, ']'); }
    else if (c == '"') { v->type = J_STR; v->str = parse_string(ps); ok = v->str != NULL; }
    else if (ps->end - ps->p >= 4 && !strncmp(ps->p, "true", 4)) { v->type = J_BOOL; v->num = 1; ps->p += 4; }
    else if (ps->end - ps->p >= 5 && !strncmp(ps->p, "false", 5)) { v->type = J_BOOL; ps->p += 5; }
    else if (ps->end - ps->p >= 4 && !strncmp(ps->p, "null", 4)) { v->type = J_NULL; ps->p += 4; }
    else if (c == '-' || (c >= '0' && c <= '9')) {
        char tmp[48];
        size_t n = 0;
        while (ps->p + n < ps->end && n < sizeof tmp - 1 && strchr("+-.eE0123456789", ps->p[n])) { tmp[n] = ps->p[n]; n++; }
        tmp[n] = 0;
        v->type = J_NUM;
        v->num = strtod(tmp, NULL);
        ps->p += n;
    } else { fail(ps, "unexpected character"); ok = 0; }
    ps->depth--;
    return ok;
}

static void free_inside(JVal *v) {
    if (v->type == J_STR) free(v->str);
    for (int i = 0; i < v->count; i++) {
        if (v->type == J_OBJ) free(v->keys[i]);
        free_inside(&v->items[i]);
    }
    free(v->items);
    free(v->keys);
}

void json_free(JVal *v) {
    if (!v) return;
    free_inside(v);
    free(v);
}

JVal *json_parse(const char *text, size_t len, char *err, size_t err_size) {
    Parser ps = { text, text + len, err, err_size, 0 };
    if (err && err_size) err[0] = 0;
    JVal *root = calloc(1, sizeof *root);
    if (!root) return NULL;
    if (!parse_value(&ps, root)) {
        if (err && err_size && !err[0]) snprintf(err, err_size, "not JSON");
        json_free(root);
        return NULL;
    }
    return root;
}

const JVal *json_get(const JVal *obj, const char *key) {
    if (!obj || obj->type != J_OBJ) return NULL;
    for (int i = 0; i < obj->count; i++)
        if (!strcmp(obj->keys[i], key)) return &obj->items[i];
    return NULL;
}

const char *json_str(const JVal *obj, const char *key) {
    const JVal *v = json_get(obj, key);
    return v && v->type == J_STR && v->str ? v->str : "";
}

double json_num(const JVal *obj, const char *key, double fallback) {
    const JVal *v = json_get(obj, key);
    return v && (v->type == J_NUM || v->type == J_BOOL) ? v->num : fallback;
}

int json_bool(const JVal *obj, const char *key) {
    const JVal *v = json_get(obj, key);
    return v && (v->type == J_BOOL || v->type == J_NUM) && v->num != 0;
}

int json_len(const JVal *arr) { return arr && arr->type == J_ARR ? arr->count : 0; }

const JVal *json_at(const JVal *arr, int i) { return arr && arr->type == J_ARR && i >= 0 && i < arr->count ? &arr->items[i] : NULL; }
