/* http.h on the 3DS, with its HTTP service (httpc). Plain http only: the app is for a server on your own network. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"
#include "http_3ds.h"

static char last_error[160];
const char *http_error(void) { return last_error; }

static int fail(const char *why, Result rc) {
    if (rc) snprintf(last_error, sizeof last_error, "%s (0x%08lX)", why, (unsigned long)rc);
    else snprintf(last_error, sizeof last_error, "%s", why);
    return -1;
}

#define CHUNK (64 * 1024)

/* The shared memory is where a POST or PUT body is handed to the HTTP service: 0 only works for GET, and every sign-in failed. */
static Result init_rc = -1;
static int started;
void http_3ds_init(void) { init_rc = httpcInit(0x10000); started = R_SUCCEEDED(init_rc); }
void http_3ds_exit(void) { if (started) httpcExit(); started = 0; }

int http_perform(HttpReq *req) {
    HTTPC_RequestMethod method = HTTPC_METHOD_GET;
    if (req->method && !strcmp(req->method, "POST")) method = HTTPC_METHOD_POST;
    else if (req->method && !strcmp(req->method, "PUT")) method = HTTPC_METHOD_PUT;

    req->status = 0;
    if (!started) return fail("The network service did not start", init_rc);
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
    if (req->body) {
        size_t len = strlen(req->body);
        copy = calloc(1, len + 4);
        if (!copy) { httpcCloseContext(&ctx); return fail("Out of memory", 0); }
        memcpy(copy, req->body, len);
        rc = httpcAddRequestHeaderField(&ctx, "Content-Type", "application/json");
        if (R_SUCCEEDED(rc)) rc = httpcAddPostDataRaw(&ctx, copy, (u32)len);
        if (R_FAILED(rc)) { free(copy); httpcCloseContext(&ctx); return fail("Couldn't attach the request body", rc); }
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
