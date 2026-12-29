#include "update.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"
#include "json.h"
#include "sha256.h"
#include "util.h"

int update_wanted(const char *offered, const char *mine) {
    return offered && offered[0] && mine && strncmp(mine, "dev", 3) != 0 && strcmp(offered, mine) != 0;
}

int update_check(Api *a, UpdateInfo *out) {
    char url[300];
    snprintf(url, sizeof url, "%s/app/3ds/version.json", a->server);
    unsigned char *data;
    size_t len;
    if (api_fetch(a, url, &data, &len, 16 * 1024)) return API_FAILED;
    JVal *j = json_parse((const char *)data, len, NULL, 0);
    free(data);
    memset(out, 0, sizeof *out);
    const char *name = j ? json_str(j, "name") : "";
    if (!j || !name[0]) {
        json_free(j);
        snprintf(a->error, sizeof a->error, "This server has no 3DS update to offer");
        return API_FAILED;
    }
    str_copy(out->name, sizeof out->name, name);
    const JVal *c = json_get(j, "cia"), *x = json_get(j, "3dsx");
    if (c) { out->size_cia = (long long)json_num(c, "size", 0); str_copy(out->sha_cia, sizeof out->sha_cia, json_str(c, "sha256")); }
    if (x) { out->size_3dsx = (long long)json_num(x, "size", 0); str_copy(out->sha_3dsx, sizeof out->sha_3dsx, json_str(x, "sha256")); }
    json_free(j);
    return API_OK;
}

typedef struct {
    FILE *f;
    Sha256 sha;
    long long got, total;
    UpdateProgress progress;
    void *user;
    int write_failed;
} Sink;

static int sink(void *user, const void *data, size_t len) {
    Sink *s = user;
    if (fwrite(data, 1, len, s->f) != len) { s->write_failed = 1; return 1; }
    sha256_add(&s->sha, data, len);
    s->got += (long long)len;
    if (s->progress) s->progress(s->user, s->got, s->total);
    return 0;
}

int update_download(Api *a, const UpdateInfo *info, const char *kind, const char *dest, UpdateProgress progress, void *user) {
    int cia = !strcmp(kind, "cia");
    long long want_size = cia ? info->size_cia : info->size_3dsx;
    const char *want_sha = cia ? info->sha_cia : info->sha_3dsx;
    if (want_size <= 0 || strlen(want_sha) != 64) { snprintf(a->error, sizeof a->error, "The server doesn't offer the %s build", kind); return API_FAILED; }

    char url[300];
    snprintf(url, sizeof url, "%s/app/3ds/RetroManager3DS.%s", a->server, kind);
    Sink s = { .progress = progress, .user = user, .total = want_size };
    s.f = fopen(dest, "wb");
    if (!s.f) { snprintf(a->error, sizeof a->error, "Can't write %s", dest); return API_FAILED; }
    sha256_init(&s.sha);
    HttpReq req = { .method = "GET", .url = url, .cookie = a->cookie[0] ? a->cookie : NULL, .sink = sink, .user = &s };
    int rc = http_perform(&req);
    int closed = fclose(s.f);
    char got_sha[65];
    sha256_hex(&s.sha, got_sha);
    const char *problem = NULL;
    if (rc) problem = http_error();
    else if (req.status != 200) problem = "The server doesn't have that build";
    else if (s.write_failed || closed) problem = "The SD card is full or can't be written";
    else if (s.got != want_size) problem = "The download came up short";
    else if (strcmp(got_sha, want_sha)) problem = "The download doesn't match what the server announced";
    if (problem) {
        remove(dest);
        snprintf(a->error, sizeof a->error, "%s", problem);
        return API_FAILED;
    }
    return API_OK;
}
