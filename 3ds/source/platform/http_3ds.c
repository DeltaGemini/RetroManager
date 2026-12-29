/* http.h on the 3DS, with its HTTP service (httpc). Plain http only: the app is for a server on your own network. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"

static char last_error[160];
const char *http_error(void) { return last_error; }

static int fail(const char *why, Result rc) {
    if (rc) snprintf(last_error, sizeof last_error, "%s (0x%08lX)", why, (unsigned long)rc);
    else snprintf(last_error, sizeof last_error, "%s", why);
    return -1;
}

#define CHUNK (64 * 1024)

/* A flat JSON object of string values ({"a":"b"}) as form fields, for the fallback below. Returns the number of fields. */
static int form_fields(const char *json, char names[][32], char values[][160], int max) {
    int n = 0;
    const char *p = json;
    while (n < max && (p = strchr(p, '"'))) {
        char *dst[2] = {names[n], values[n]};
        size_t cap[2] = {32, 160};
        values[n][0] = 0;
        for (int k = 0; k < 2; k++) {
            if (k == 1) {
                p = strchr(p, ':');
                if (!p) return n;
                p++;
                while (*p == ' ') p++;
                if (*p != '"') break;
            }
            p++;
            size_t i = 0;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1]) p++;
                if (i + 1 < cap[k]) dst[k][i++] = *p;
                p++;
            }
            dst[k][i] = 0;
            if (*p) p++;
        }
        n++;
    }
    return n;
}

static int perform(HttpReq *req, int as_form) {
    HTTPC_RequestMethod method = HTTPC_METHOD_GET;
    if (req->method && !strcmp(req->method, "POST")) method = HTTPC_METHOD_POST;
    else if (req->method && !strcmp(req->method, "PUT")) method = HTTPC_METHOD_PUT;

    req->status = 0;
    httpcContext ctx;
    Result rc = httpcOpenContext(&ctx, method, req->url, 0);   /* 0: not through a proxy set in the console's connection settings: the server is on the home network */
    if (R_FAILED(rc)) return fail("Can't start a request", rc);
    httpcSetKeepAlive(&ctx, HTTPC_KEEPALIVE_DISABLED);
    httpcAddRequestHeaderField(&ctx, "User-Agent", "RetroManager-3DS");
    if (req->cookie) httpcAddRequestHeaderField(&ctx, "Cookie", req->cookie);
    if (req->range_from > 0) {
        char range[48];
        snprintf(range, sizeof range, "bytes=%lld-", req->range_from);
        httpcAddRequestHeaderField(&ctx, "Range", range);
    }
    u32 *copy = NULL;   /* the service wants the body as words: a heap copy, padded and aligned */
    if (req->body && !as_form) {
        size_t len = strlen(req->body);
        copy = calloc(1, len + 4);
        if (!copy) { httpcCloseContext(&ctx); return fail("Out of memory", 0); }
        memcpy(copy, req->body, len);
        httpcAddRequestHeaderField(&ctx, "Content-Type", "application/json");
        httpcAddPostDataRaw(&ctx, copy, (u32)len);
    } else if (req->body) {
        static char names[8][32], values[8][160];
        int n = form_fields(req->body, names, values, 8);
        for (int i = 0; i < n; i++) httpcAddPostDataAscii(&ctx, names[i], values[i]);
    }

    rc = httpcBeginRequest(&ctx);
    free(copy);
    if (R_FAILED(rc)) { httpcCloseContext(&ctx); return fail("Couldn't connect", rc); }

    u32 status = 0;
    rc = httpcGetResponseStatusCode(&ctx, &status);
    if (R_FAILED(rc)) { httpcCloseContext(&ctx); return fail("The console's network service gave up on the request", rc); }
    req->status = (int)status;

    u32 got = 0, total = 0;
    req->total = httpcGetDownloadSizeState(&ctx, &got, &total) == 0 ? (long long)total : -1;
    req->set_cookie[0] = 0;
    char header[300];
    if (R_SUCCEEDED(httpcGetResponseHeader(&ctx, "Set-Cookie", header, sizeof header))) {
        size_t n = strcspn(header, ";\r\n");
        if (n < sizeof req->set_cookie) { memcpy(req->set_cookie, header, n); req->set_cookie[n] = 0; }
    }

    req->server[0] = 0;
    if (R_SUCCEEDED(httpcGetResponseHeader(&ctx, "Server", header, sizeof header))) snprintf(req->server, sizeof req->server, "%.63s", header);
    u8 *buf = malloc(CHUNK);
    if (!buf) { httpcCloseContext(&ctx); return fail("Out of memory", 0); }
    int stopped = 0, result = 0;
    for (;;) {
        u32 read = 0;
        rc = httpcDownloadData(&ctx, buf, CHUNK, &read);
        if (read && req->sink && req->sink(req->user, buf, read)) { stopped = 1; break; }
        if (rc == (Result)HTTPC_RESULTCODE_DOWNLOADPENDING) continue;
        if (R_FAILED(rc)) result = fail("The transfer broke off", rc);
        break;
    }
    free(buf);
    httpcCloseContext(&ctx);
    if (stopped) return fail("stopped", 0);
    return result;
}

/* A POST/PUT body goes as raw JSON first. If the console's HTTP service refuses that before any answer, the same fields go
   again as a form, which the server also reads: one try for the user, two for the console. */
int http_perform(HttpReq *req) {
    int rc = perform(req, 0);
    if (rc && req->body && req->status == 0) rc = perform(req, 1);
    return rc;
}
