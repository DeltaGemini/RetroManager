#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

int url_encode(char *out, size_t out_size, const char *in, int keep_slash) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        int plain = isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~' || (keep_slash && *p == '/');
        if (n + (plain ? 1 : 3) + 1 > out_size) return -1;
        if (plain) out[n++] = (char)*p;
        else { out[n++] = '%'; out[n++] = hex[*p >> 4]; out[n++] = hex[*p & 15]; }
    }
    if (n >= out_size) return -1;
    out[n] = 0;
    return (int)n;
}

int path_is_safe(const char *rel) {
    if (!rel || !*rel || rel[0] == '/' || rel[0] == '\\') return 0;
    const char *part = rel;
    for (const char *p = rel;; p++) {
        if (*p && (*p == ':' || *p == '\\' || (unsigned char)*p < 32)) return 0;
        if (*p == '/' || !*p) {
            size_t len = (size_t)(p - part);
            if (len == 0) return 0;                          /* "a//b" */
            if (part[0] == '.') return 0;                    /* "..", ".", and files like .syncthing.x.tmp */
            if (!*p) return 1;
            part = p + 1;
        }
    }
}

int normalise_server(char *out, size_t out_size, const char *typed) {
    char tmp[256];
    while (*typed && isspace((unsigned char)*typed)) typed++;
    str_copy(tmp, sizeof tmp, typed);
    size_t n = strlen(tmp);
    while (n && (isspace((unsigned char)tmp[n - 1]) || tmp[n - 1] == '/')) tmp[--n] = 0;
    if (!n || !strcmp(tmp, "http:")) return 0;
    if (!strncmp(tmp, "https://", 8)) { /* the 3DS can't check certificates, so the app doesn't pretend: plain http only */
        return 0;
    }
    int has_scheme = !strncmp(tmp, "http://", 7);
    int w = snprintf(out, out_size, "%s%s", has_scheme ? "" : "http://", tmp);
    if (w <= 0 || (size_t)w >= out_size) return 0;
    const char *host = out + 7;
    if (!*host || *host == ':' || *host == '/') return 0;
    /* No port typed: RetroManager's own, 5000 (port 80 is usually something else, such as the NAS's web page). Type ":80" to mean 80. */
    size_t authority = strcspn(host, "/");
    if (!memchr(host, ':', authority) && strlen(out) + 6 < out_size) memcpy(out + 7 + authority, ":5000", 6);
    return 1;
}

size_t str_cat(char *dst, size_t dst_size, const char *src) {
    size_t n = strlen(dst);
    if (n + 1 >= dst_size) return n;
    size_t room = dst_size - n - 1, l = strlen(src);
    if (l > room) l = room;
    memcpy(dst + n, src, l);
    dst[n + l] = 0;
    return n + l;
}

void str_copy(char *dst, size_t dst_size, const char *src) {
    if (!dst_size) return;
    size_t l = strlen(src);
    if (l >= dst_size) l = dst_size - 1;
    memcpy(dst, src, l);
    dst[l] = 0;
}

void format_size(char *out, size_t out_size, long long bytes) {
    if (bytes < 1024) snprintf(out, out_size, "%lld B", bytes);
    else if (bytes < 1024 * 1024) snprintf(out, out_size, "%.1f KB", bytes / 1024.0);
    else if (bytes < 1024LL * 1024 * 1024) snprintf(out, out_size, "%.1f MB", bytes / 1048576.0);
    else snprintf(out, out_size, "%.2f GB", bytes / 1073741824.0);
}

int contains_nocase(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return 1;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == n) return 1;
    }
    return 0;
}

int compare_nocase(const char *a, const char *b) {
    for (;; a++, b++) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d || !*a) return d;
    }
}

void path_parent(char *out, size_t out_size, const char *path) {
    char tmp[512];
    str_copy(tmp, sizeof tmp, path);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/' && tmp[n - 2] != ':') tmp[--n] = 0;
    if (n && tmp[n - 1] == '/' && (n == 1 || tmp[n - 2] == ':')) { str_copy(out, out_size, tmp); return; }   /* a root */
    char *slash = strrchr(tmp, '/');
    if (!slash) { str_copy(out, out_size, tmp); return; }
    if (slash == tmp || slash[-1] == ':') slash[1] = 0;   /* "/x" -> "/", "sdmc:/x" -> "sdmc:/" */
    else *slash = 0;
    if (!strcmp(tmp, path)) { str_copy(out, out_size, path); return; }
    str_copy(out, out_size, tmp);
}

void path_join(char *out, size_t out_size, const char *dir, const char *name) {
    size_t n = strlen(dir);
    snprintf(out, out_size, "%s%s%s", dir, n && dir[n - 1] == '/' ? "" : "/", name);
}

size_t tex_tile_offset(unsigned tw, unsigned x, unsigned row) {
    unsigned px = x & 7, py = row & 7;
    unsigned z = (px & 1) | ((py & 1) << 1) | ((px & 2) << 1) | ((py & 2) << 2) | ((px & 4) << 2) | ((py & 4) << 3);
    return ((size_t)(row >> 3) * (tw >> 3) + (x >> 3)) * 64 + z;
}

unsigned tex_memory_row(unsigned y, unsigned th) {
    (void)th;
    return y;
}
