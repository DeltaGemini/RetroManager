#include "api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

#define MAX_JSON (24u * 1024 * 1024)

/* ---- a growing buffer to receive a body into ---- */

typedef struct {
    unsigned char *data;
    size_t len, cap, max;
    int too_big;
} Buf;

static int buf_sink(void *user, const void *data, size_t len) {
    Buf *b = user;
    if (b->len + len + 1 > b->max) { b->too_big = 1; return 1; }
    if (b->len + len + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 16384;
        while (cap < b->len + len + 1) cap *= 2;
        unsigned char *d = realloc(b->data, cap);
        if (!d) return 1;
        b->data = d;
        b->cap = cap;
    }
    memcpy(b->data + b->len, data, len);
    b->len += len;
    b->data[b->len] = 0;
    return 0;
}

static void set_error(Api *a, const char *fmt, const char *detail, int status) {
    if (status) snprintf(a->error, sizeof a->error, fmt, status);
    else snprintf(a->error, sizeof a->error, fmt, detail);
}

static int make_url(const Api *a, const char *path, char *out, size_t size) {
    int n = snprintf(out, size, "%s%s", a->server, path);
    return n > 0 && (size_t)n < size ? 0 : -1;
}

/* One request; the body comes back in buf (NUL-terminated). Maps failures to the codes above. */
static int request(Api *a, const char *method, const char *path, const char *body, Buf *buf, size_t max, char *set_cookie, size_t set_cookie_size) {
    char url[1024];
    if (make_url(a, path, url, sizeof url)) { set_error(a, "That address is too long", "", 0); return API_FAILED; }
    memset(buf, 0, sizeof *buf);
    buf->max = max;
    HttpReq req = { .method = method, .url = url, .cookie = a->cookie[0] ? a->cookie : NULL, .body = body, .sink = buf_sink, .user = buf };
    int rc = http_perform(&req);
    if (rc) {
        free(buf->data);
        buf->data = NULL;
        if (buf->too_big) set_error(a, "The answer was too big for the 3DS", "", 0);
        else snprintf(a->error, sizeof a->error, "Can't reach %.100s: %.80s", a->server, http_error());
        return API_FAILED;
    }
    if (set_cookie && set_cookie_size) str_copy(set_cookie, set_cookie_size, req.set_cookie);
    if (req.status == 401) { set_error(a, "Sign in first", "", 0); free(buf->data); buf->data = NULL; return API_SIGN_IN; }
    if (req.status < 200 || req.status >= 300) {
        /* the server's own words, if it sent {error: ...} */
        JVal *j = buf->data ? json_parse((char *)buf->data, buf->len, NULL, 0) : NULL;
        const char *why = j ? json_str(j, "error") : "";
        if (*why) snprintf(a->error, sizeof a->error, "%.190s", why);
        else {
            /* not RetroManager's own answer: say who sent it, and the start of what it said (a proxy's or another program's page) */
            char snippet[60] = "";
            size_t k = 0;
            int in_tag = 0;
            for (size_t i = 0; buf->data && i < buf->len && k < sizeof snippet - 1; i++) {
                unsigned char ch = buf->data[i];
                if (ch == '<') { in_tag = 1; continue; }
                if (ch == '>') { in_tag = 0; if (k && snippet[k - 1] != ' ') snippet[k++] = ' '; continue; }
                if (in_tag || ch < 32) continue;
                snippet[k++] = (char)ch;
            }
            while (k && snippet[k - 1] == ' ') k--;
            snippet[k] = 0;
            snprintf(a->error, sizeof a->error, "The server said %d%s%.40s%s%.59s", req.status, req.server[0] ? " (" : "", req.server, req.server[0] ? ")" : "", snippet[0] ? ": " : "");
            if (snippet[0]) str_cat(a->error, sizeof a->error, snippet);
        }
        json_free(j);
        free(buf->data);
        buf->data = NULL;
        return req.status == 403 ? API_FAILED : API_FAILED;
    }
    return API_OK;
}

/* A JSON answer, parsed. `success: false` counts as a failure. */
static int get_json(Api *a, const char *method, const char *path, const char *body, JVal **out, char *set_cookie, size_t sc_size) {
    Buf buf;
    int rc = request(a, method, path, body, &buf, MAX_JSON, set_cookie, sc_size);
    if (rc) return rc;
    char err[80];
    JVal *j = json_parse((char *)buf.data, buf.len, err, sizeof err);
    free(buf.data);
    if (!j) { snprintf(a->error, sizeof a->error, "The server didn't answer in JSON (%s). Is that RetroManager's address?", err); return API_FAILED; }
    const JVal *ok = json_get(j, "success");
    if (ok && !json_bool(j, "success")) {
        const char *why = json_str(j, "error");
        snprintf(a->error, sizeof a->error, "%.190s", *why ? why : "The server refused that");
        json_free(j);
        return API_FAILED;
    }
    *out = j;
    return API_OK;
}

void api_init(Api *a, const char *server, const char *cookie) {
    memset(a, 0, sizeof *a);
    str_copy(a->server, sizeof a->server, server ? server : "");
    str_copy(a->cookie, sizeof a->cookie, cookie ? cookie : "");
}

int api_health(Api *a) {
    JVal *j;
    int rc = get_json(a, "GET", "/api/health", NULL, &j, NULL, 0);
    if (!rc) json_free(j);
    return rc;
}

int api_accounts(Api *a, Accounts *out) {
    JVal *j;
    memset(out, 0, sizeof *out);
    int rc = get_json(a, "GET", "/api/accounts/me", NULL, &j, NULL, 0);
    if (rc) return rc;
    out->login = json_bool(j, "enabled");
    str_copy(out->who, sizeof out->who, json_str(j, "profile"));
    out->signed_in = out->who[0] != 0;
    const JVal *people = json_get(j, "profiles");
    for (int i = 0; i < json_len(people) && out->profile_count < 16; i++) {
        const JVal *p = json_at(people, i);
        AccountProfile *pr = &out->profiles[out->profile_count++];
        str_copy(pr->name, sizeof pr->name, json_str(p, "name"));
        pr->has_pin = json_bool(p, "has_pin") || json_bool(p, "pin");
        pr->admin = !strcmp(json_str(p, "role"), "admin");
    }
    json_free(j);
    return API_OK;
}

static void json_escape(char *out, size_t size, const char *in) {
    size_t n = 0;
    for (; *in && n + 7 < size; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = (char)c; }
        else if (c < 32) n += (size_t)snprintf(out + n, size - n, "\\u%04x", c);
        else out[n++] = (char)c;
    }
    out[n] = 0;
}

int api_login(Api *a, const char *profile, const char *pin) {
    char p[160], q[64], body[320], cookie[256] = "";
    json_escape(p, sizeof p, profile);
    json_escape(q, sizeof q, pin ? pin : "");
    snprintf(body, sizeof body, "{\"profile\":\"%s\",\"pin\":\"%s\"}", p, q);
    JVal *j;
    int rc = get_json(a, "POST", "/api/accounts/login", body, &j, cookie, sizeof cookie);
    if (rc) return rc;
    json_free(j);
    if (!cookie[0]) { set_error(a, "The server didn't sign us in", "", 0); return API_FAILED; }
    str_copy(a->cookie, sizeof a->cookie, cookie);
    return API_OK;
}

/* ---- systems ---- */

static int cmp_system(const void *x, const void *y) { return compare_nocase(((const System *)x)->label, ((const System *)y)->label); }

int api_systems(Api *a, System **out, int *count) {
    JVal *j;
    int rc = get_json(a, "GET", "/api/systems", NULL, &j, NULL, 0);
    if (rc) return rc;
    const JVal *arr = json_get(j, "systems");
    int n = json_len(arr), k = 0;
    System *list = calloc((size_t)n + 1, sizeof *list);
    if (!list) { json_free(j); set_error(a, "Out of memory", "", 0); return API_FAILED; }
    for (int i = 0; i < n; i++) {
        const JVal *s = json_at(arr, i);
        int games = (int)json_num(s, "rom_count", 0);
        if (games <= 0) continue;   /* a system with no games isn't worth a row */
        str_copy(list[k].name, sizeof list[k].name, json_str(s, "name"));
        const char *label = json_str(s, "full_name");
        str_copy(list[k].label, sizeof list[k].label, *label ? label : list[k].name);
        list[k].games = games;
        k++;
    }
    qsort(list, (size_t)k, sizeof *list, cmp_system);
    json_free(j);
    *out = list;
    *count = k;
    return API_OK;
}

void api_free_systems(System *s) { free(s); }

/* ---- games ---- */

static char *dup(const char *s) {
    size_t n = strlen(s);
    char *d = malloc(n + 1);
    if (d) memcpy(d, s, n + 1);
    return d;
}

/* The picture a list shows: a box front first, then the Mix, then whatever the game has. */
static const char *pick_art(const JVal *o) {
    static const char *const fields[] = { "box2d", "mix", "image", "thumbnail", "screenshot", "screenshottitle" };
    for (size_t i = 0; i < sizeof fields / sizeof *fields; i++) {
        const char *v = json_str(o, fields[i]);
        if (*v && strchr(v, '/')) return v;
    }
    return "";
}

void game_from_json(Game *g, const JVal *o, const char *system, const char *label) {
    const char *own = json_str(o, "_system"), *own_label = json_str(o, "_system_label");
    const char *path = json_str(o, "path"), *name = json_str(o, "name");
    while (path[0] == '.' && path[1] == '/') path += 2;
    g->path = dup(path);
    g->name = dup(*name ? name : path);
    g->system = dup(*own ? own : system);
    g->system_label = dup(*own_label ? own_label : label);
    g->art = dup(pick_art(o));
    str_copy(g->status, sizeof g->status, json_str(o, "play_status"));
    g->favorite = (unsigned char)json_bool(o, "favorite");
    g->rom_exists = (unsigned char)(json_get(o, "rom_exists") ? json_bool(o, "rom_exists") : 1);
    g->phone_playable = (unsigned char)json_bool(o, "phone_playable");
}

static void free_game(Game *g) {
    free(g->path); free(g->name); free(g->system); free(g->system_label); free(g->art);
}

static int cmp_game(const void *x, const void *y) { return compare_nocase(((const Game *)x)->name, ((const Game *)y)->name); }

/* Fill a GameList from a JSON array of games; keeps the server's order unless sort. */
static int games_from_array(GameList *out, const JVal *arr, const char *system, const char *label, int only_with_rom, int sort) {
    int n = json_len(arr), k = 0;
    out->games = calloc((size_t)n + 1, sizeof *out->games);
    if (!out->games) return API_FAILED;
    for (int i = 0; i < n; i++) {
        const JVal *o = json_at(arr, i);
        if (only_with_rom && json_get(o, "rom_exists") && !json_bool(o, "rom_exists")) continue;
        game_from_json(&out->games[k++], o, system, label);
    }
    if (sort) qsort(out->games, (size_t)k, sizeof *out->games, cmp_game);
    out->count = k;
    return API_OK;
}

void api_free_gamelist(GameList *l) {
    for (int i = 0; i < l->count; i++) free_game(&l->games[i]);
    free(l->games);
    free(l->id);
    free(l->name);
    memset(l, 0, sizeof *l);
}

int api_games(Api *a, const char *system, GameList *out) {
    char enc[200], path[320];
    if (url_encode(enc, sizeof enc, system, 0) < 0) return API_FAILED;
    snprintf(path, sizeof path, "/api/systems/%s/games?brief=1", enc);
    JVal *j;
    memset(out, 0, sizeof *out);
    int rc = get_json(a, "GET", path, NULL, &j, NULL, 0);
    if (rc) return rc;
    out->id = dup(system);
    out->name = dup(system);
    rc = games_from_array(out, json_get(j, "games"), system, system, 1, 1);
    json_free(j);
    if (rc) set_error(a, "Out of memory", "", 0);
    return rc;
}

int api_home(Api *a, Home *out) {
    JVal *j;
    memset(out, 0, sizeof *out);
    int rc = get_json(a, "GET", "/api/console/home", NULL, &j, NULL, 0);
    if (rc) return rc;
    if (json_bool(j, "pending")) { json_free(j); return API_PENDING; }
    struct { const char *id, *name; const JVal *games; } fixed[2] = {
        { "recent", "Continue playing", json_get(j, "recent") },
        { "added", "Recently added", json_get(j, "added") },
    };
    const JVal *lists = json_get(j, "lists");
    int total = 2 + json_len(lists);
    out->lists = calloc((size_t)total, sizeof *out->lists);
    if (!out->lists) { json_free(j); return API_FAILED; }
    for (int i = 0; i < total; i++) {
        const char *id, *name;
        const JVal *games;
        if (i < 2) { id = fixed[i].id; name = fixed[i].name; games = fixed[i].games; }
        else { const JVal *l = json_at(lists, i - 2); id = json_str(l, "id"); name = json_str(l, "name"); games = json_get(l, "games"); }
        if (!json_len(games)) continue;
        GameList *gl = &out->lists[out->count];
        if (games_from_array(gl, games, "", "", 1, 0) || !gl->count) { api_free_gamelist(gl); continue; }
        gl->id = dup(id);
        gl->name = dup(name);
        out->count++;
    }
    json_free(j);
    return API_OK;
}

void api_free_home(Home *h) {
    for (int i = 0; i < h->count; i++) api_free_gamelist(&h->lists[i]);
    free(h->lists);
    memset(h, 0, sizeof *h);
}

/* ---- one game ---- */

int api_details(Api *a, const char *system, const char *path, Details *out) {
    char url[1024];
    memset(out, 0, sizeof *out);
    char s[200], r[700];
    if (url_encode(s, sizeof s, system, 0) < 0 || url_encode(r, sizeof r, path, 1) < 0) return API_FAILED;
    snprintf(url, sizeof url, "/api/systems/%s/games/%s", s, r);
    JVal *j;
    int rc = get_json(a, "GET", url, NULL, &j, NULL, 0);
    if (rc) return rc;
    const JVal *g = json_get(j, "game");
    out->desc = dup(json_str(g, "desc"));
    out->developer = dup(json_str(g, "developer"));
    out->publisher = dup(json_str(g, "publisher"));
    out->genre = dup(json_str(g, "genre"));
    out->players = dup(json_str(g, "players"));
    /* "19930101T000000" -> "1993" */
    char date[8] = "";
    const char *rel = json_str(g, "releasedate");
    if (strlen(rel) >= 4) { memcpy(date, rel, 4); date[4] = 0; }
    out->released = dup(date);
    const JVal *rating = json_get(g, "rating");
    if (rating && rating->type == J_NUM) out->rating = rating->num;
    else if (rating && rating->type == J_STR) out->rating = atof(rating->str);
    json_free(j);
    return API_OK;
}

void api_free_details(Details *d) {
    free(d->desc); free(d->developer); free(d->publisher); free(d->released); free(d->genre); free(d->players);
    memset(d, 0, sizeof *d);
}

int api_game_files(Api *a, const char *system, const char *path, GameFiles *out) {
    char s[200], r[700], url[1024];
    memset(out, 0, sizeof *out);
    if (url_encode(s, sizeof s, system, 0) < 0 || url_encode(r, sizeof r, path, 1) < 0) return API_FAILED;
    snprintf(url, sizeof url, "/api/phone/info?system=%s&rom=", s);
    char rom_q[760];
    url_encode(rom_q, sizeof rom_q, path, 0);   /* in a query string a '/' is encoded too */
    str_cat(url, sizeof url, rom_q);
    JVal *j;
    int rc = get_json(a, "GET", url, NULL, &j, NULL, 0);
    if (rc) return rc;
    out->playable = json_bool(j, "playable");
    str_copy(out->error, sizeof out->error, json_str(j, "error"));
    const JVal *files = json_get(j, "files");
    int n = json_len(files);
    out->files = calloc((size_t)n + 1, sizeof *out->files);
    if (!out->files) { json_free(j); return API_FAILED; }
    for (int i = 0; i < n; i++) {
        const JVal *f = json_at(files, i);
        str_copy(out->files[out->count].path, sizeof out->files[0].path, json_str(f, "path"));
        out->files[out->count].size = (long long)json_num(f, "size", 0);
        out->count++;
    }
    json_free(j);
    return API_OK;
}

void api_free_files(GameFiles *f) { free(f->files); memset(f, 0, sizeof *f); }

int api_set_favorite(Api *a, const char *system, const char *path, int favorite) {
    char s[220], p[760], body[1100];
    json_escape(s, sizeof s, system);
    json_escape(p, sizeof p, path);
    snprintf(body, sizeof body, "{\"system\":\"%s\",\"rom_path\":\"%s\",\"favorite\":%s}", s, p, favorite ? "true" : "false");
    JVal *j;
    int rc = get_json(a, "PUT", "/api/favorite", body, &j, NULL, 0);
    if (!rc) json_free(j);
    return rc;
}

int api_set_status(Api *a, const char *system, const char *path, const char *status) {
    char s[220], p[760], body[1100];
    json_escape(s, sizeof s, system);
    json_escape(p, sizeof p, path);
    if (status && *status) snprintf(body, sizeof body, "{\"system\":\"%s\",\"rom_path\":\"%s\",\"status\":\"%s\"}", s, p, status);
    else snprintf(body, sizeof body, "{\"system\":\"%s\",\"rom_path\":\"%s\",\"status\":null}", s, p);
    JVal *j;
    int rc = get_json(a, "PUT", "/api/play-status", body, &j, NULL, 0);
    if (!rc) json_free(j);
    return rc;
}

/* ---- pictures and files ---- */

int api_art_url(const Api *a, const char *art, char *out, size_t out_size) {
    char enc[700];
    if (!*art || url_encode(enc, sizeof enc, art, 1) < 0) return -1;
    int n = snprintf(out, out_size, "%s/api/thumb/160/%s?fmt=jpg", a->server, enc);
    return n > 0 && (size_t)n < out_size ? 0 : -1;
}

int api_file_url(const Api *a, const char *system, const char *path, char *out, size_t out_size) {
    char s[200], r[700];
    if (url_encode(s, sizeof s, system, 0) < 0 || url_encode(r, sizeof r, path, 1) < 0) return -1;
    int n = snprintf(out, out_size, "%s/api/phone/rom/%s/%s", a->server, s, r);
    return n > 0 && (size_t)n < out_size ? 0 : -1;
}

int api_fetch(Api *a, const char *url, unsigned char **data, size_t *len, size_t max) {
    Buf buf = { 0 };
    buf.max = max;
    HttpReq req = { .method = "GET", .url = url, .cookie = a->cookie[0] ? a->cookie : NULL, .sink = buf_sink, .user = &buf };
    int rc = http_perform(&req);
    if (rc || req.status != 200 || !buf.data) {
        free(buf.data);
        if (rc) snprintf(a->error, sizeof a->error, "%s", http_error());
        else set_error(a, "The server said %d", "", req.status);
        return API_FAILED;
    }
    *data = buf.data;
    *len = buf.len;
    return API_OK;
}
