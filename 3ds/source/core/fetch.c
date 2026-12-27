#include "fetch.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "fs.h"
#include "util.h"

static long long file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return -1;
    return (long long)st.st_size;
}

/* mkdir -p for the folder holding `file` */
static int make_parents(const char *file) {
    char tmp[1024];
    str_copy(tmp, sizeof tmp, file);
    for (char *p = tmp; *p; p++) {
        if (*p != '/') continue;
        if (p == tmp || p[-1] == ':') continue;   /* "sdmc:/" and a leading slash */
        *p = 0;
        if (mkdir(tmp, 0777) && errno != EEXIST) return -1;
        *p = '/';
    }
    return 0;
}

int fetch_dest(char *out, size_t size, const char *root, const char *system, const char *path) {
    if (!path_is_safe(path) || !path_is_safe(system)) return -1;
    size_t r = strlen(root);
    while (r && root[r - 1] == '/') r--;
    int n = snprintf(out, size, "%.*s/%s/%s", (int)r, root, system, path);
    return n > 0 && (size_t)n < size ? 0 : -1;
}

int fetch_count_present(const char *root, const char *system, const GameFiles *files) {
    int present = 0;
    for (int i = 0; i < files->count; i++) {
        char dest[1024];
        if (!fetch_dest(dest, sizeof dest, root, system, files->files[i].path) && file_size(dest) == files->files[i].size) present++;
    }
    return present;
}

/* The temporary name a file arrives under: Syncthing never sends a ".syncthing.<name>.tmp" on. */
static int temp_name(char *out, size_t size, const char *dest) {
    const char *slash = strrchr(dest, '/');
    size_t dir = slash ? (size_t)(slash - dest) + 1 : 0;
    int n = snprintf(out, size, "%.*s.syncthing.%s.tmp", (int)dir, dest, dest + dir);
    return n > 0 && (size_t)n < size ? 0 : -1;
}

typedef struct {
    FILE *f;
    const char *tmp;
    long long done_before;   /* bytes of the game finished before this file */
    long long file_done;
    long long total;
    long long resumed;
    const char *name;
    const FetchOpts *opts;
    HttpReq *req;
    int started, stopped, bad_status, io_error;
} Download;

static int download_sink(void *user, const void *data, size_t len) {
    Download *d = user;
    if (!d->started) {
        d->started = 1;
        if (d->req->status != 200 && d->req->status != 206) { d->bad_status = 1; return 1; }
        if (d->resumed && d->req->status == 200) {
            /* the server sent it all again: start the file over */
            fclose(d->f);
            d->f = fopen(d->tmp, "wb");
            if (!d->f) { d->io_error = 1; return 1; }
            d->file_done = 0;
            d->resumed = 0;
        }
    }
    if (fwrite(data, 1, len, d->f) != len) { d->io_error = 1; return 1; }
    d->file_done += (long long)len;
    if (d->opts && d->opts->progress && d->opts->progress(d->opts->user, d->done_before + d->file_done, d->total, d->name)) {
        d->stopped = 1;
        return 1;
    }
    return 0;
}

FetchResult fetch_game(Api *api, const char *root, const char *system, const GameFiles *files, const FetchOpts *opts, FetchReport *report) {
    memset(report, 0, sizeof *report);
    long long total = 0, needed = 0;
    for (int i = 0; i < files->count; i++) {
        char dest[1024];
        if (fetch_dest(dest, sizeof dest, root, system, files->files[i].path)) {
            snprintf(report->message, sizeof report->message, "The server named a file I won't write: %.100s", files->files[i].path);
            return FETCH_UNSAFE;
        }
        long long have = file_size(dest), size = files->files[i].size;
        total += size;
        if (have >= 0 && have != size) {
            snprintf(report->message, sizeof report->message, "%.100s is already on the card, but a different size. Left alone.", files->files[i].path);
            return FETCH_CONFLICT;
        }
        if (have < 0) {
            char tmp[1100];
            long long part = !temp_name(tmp, sizeof tmp, dest) ? file_size(tmp) : -1;
            needed += size - (part > 0 && part < size ? part : 0);
        }
    }
    long long space = fs_free_space(root);
    if (space >= 0 && needed + 1024 * 1024 > space) {
        char a[32], b[32];
        format_size(a, sizeof a, needed);
        format_size(b, sizeof b, space);
        snprintf(report->message, sizeof report->message, "It needs %s and the card has %s free.", a, b);
        return FETCH_NO_SPACE;
    }

    long long done = 0;
    for (int i = 0; i < files->count; i++) {
        const GameFile *gf = &files->files[i];
        char dest[1024], tmp[1100], url[1024];
        fetch_dest(dest, sizeof dest, root, system, gf->path);
        if (file_size(dest) == gf->size) { report->skipped++; done += gf->size; continue; }
        if (temp_name(tmp, sizeof tmp, dest) || make_parents(dest) || api_file_url(api, system, gf->path, url, sizeof url)) {
            snprintf(report->message, sizeof report->message, "Can't make a place for %.100s", gf->path);
            return FETCH_FAILED;
        }
        long long part = file_size(tmp);
        if (part < 0 || part > gf->size) part = 0;
        Download d = { .tmp = tmp, .done_before = done, .file_done = part, .total = total, .resumed = part, .name = gf->path, .opts = opts };
        d.f = fopen(tmp, part ? "ab" : "wb");
        if (!d.f) {
            snprintf(report->message, sizeof report->message, "Can't write to the card (%s).", strerror(errno));
            return FETCH_FAILED;
        }
        HttpReq req = { .method = "GET", .url = url, .cookie = api->cookie[0] ? api->cookie : NULL, .range_from = part, .sink = download_sink, .user = &d };
        d.req = &req;
        int rc = part < gf->size ? http_perform(&req) : 0;   /* a part that's whole already (stopped just at the end) needs no more */
        if (d.f) fclose(d.f);
        if (d.stopped) { snprintf(report->message, sizeof report->message, "Stopped. What arrived is kept for next time."); return FETCH_CANCELLED; }
        if (d.io_error) { snprintf(report->message, sizeof report->message, "Writing to the card failed (full or locked?)."); return FETCH_FAILED; }
        if (req.status == 416) {   /* the part doesn't fit the server's file any more (replaced): start that file over next time */
            remove(tmp);
            snprintf(report->message, sizeof report->message, "%.100s changed on the server. Try again.", gf->path);
            return FETCH_FAILED;
        }
        if (d.bad_status || (!rc && part < gf->size && req.status != 200 && req.status != 206)) {
            snprintf(report->message, sizeof report->message, "The server said %d for %.100s", req.status, gf->path);
            return FETCH_FAILED;
        }
        if (rc) { snprintf(report->message, sizeof report->message, "Connection lost: %.150s. Try again to carry on.", http_error()); return FETCH_FAILED; }
        if (file_size(tmp) != gf->size) {
            snprintf(report->message, sizeof report->message, "%.100s arrived incomplete. Try again to carry on.", gf->path);
            return FETCH_FAILED;
        }
        if (rename(tmp, dest)) {
            snprintf(report->message, sizeof report->message, "Couldn't finish %.100s (%s).", gf->path, strerror(errno));
            return FETCH_FAILED;
        }
        report->fetched++;
        done += gf->size;
    }
    if (report->fetched) snprintf(report->message, sizeof report->message, "%d file%s now on the card.", report->fetched, report->fetched == 1 ? "" : "s");
    else snprintf(report->message, sizeof report->message, "Already on the card.");
    return FETCH_OK;
}
