/* http.h on a desktop, with plain sockets, so the app's logic can be tested against a real RetroManager. (On the 3DS: source/platform/http_3ds.c.) */
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include "http.h"

static char last_error[160];
const char *http_error(void) { return last_error; }

static int fail(const char *why) { snprintf(last_error, sizeof last_error, "%s", why); return -1; }

int http_perform(HttpReq *req) {
    char host[128], port[8] = "80", path[1024] = "/";
    const char *u = req->url;
    if (strncmp(u, "http://", 7)) return fail("not an http:// address");
    u += 7;
    size_t n = strcspn(u, "/:");
    if (n >= sizeof host) return fail("host too long");
    memcpy(host, u, n);
    host[n] = 0;
    u += n;
    if (*u == ':') { u++; size_t m = strcspn(u, "/"); if (m >= sizeof port) return fail("bad port"); memcpy(port, u, m); port[m] = 0; u += m; }
    if (*u) snprintf(path, sizeof path, "%s", u);

    struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM }, *res;
    if (getaddrinfo(host, port, &hints, &res)) return fail("no such host");
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0 || connect(fd, res->ai_addr, res->ai_addrlen)) { freeaddrinfo(res); if (fd >= 0) close(fd); return fail("connection refused"); }
    freeaddrinfo(res);

    char head[2048];
    size_t body_len = req->body ? strlen(req->body) : 0;
    int h = snprintf(head, sizeof head, "%s %s HTTP/1.0\r\nHost: %s:%s\r\nConnection: close\r\n", req->method ? req->method : "GET", path, host, port);
    if (req->cookie) h += snprintf(head + h, sizeof head - (size_t)h, "Cookie: %s\r\n", req->cookie);
    if (req->range_from > 0) h += snprintf(head + h, sizeof head - (size_t)h, "Range: bytes=%lld-\r\n", req->range_from);
    if (req->body) h += snprintf(head + h, sizeof head - (size_t)h, "Content-Type: application/json\r\nContent-Length: %zu\r\n", body_len);
    h += snprintf(head + h, sizeof head - (size_t)h, "\r\n");
    if (write(fd, head, (size_t)h) != h || (body_len && write(fd, req->body, body_len) != (ssize_t)body_len)) { close(fd); return fail("send failed"); }

    /* read the header, then hand the rest to the sink */
    char buf[16384];
    size_t have = 0;
    char *end = NULL;
    while (!end) {
        ssize_t r = read(fd, buf + have, sizeof buf - have - 1);
        if (r <= 0) { close(fd); return fail("connection closed before an answer"); }
        have += (size_t)r;
        buf[have] = 0;
        end = strstr(buf, "\r\n\r\n");
        if (!end && have >= sizeof buf - 1) { close(fd); return fail("header too long"); }
    }
    *end = 0;
    req->status = 0;
    sscanf(buf, "HTTP/%*s %d", &req->status);
    req->total = -1;
    req->set_cookie[0] = 0;
    req->server[0] = 0;
    for (char *line = strstr(buf, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
        if (!strncasecmp(line + 2, "Content-Length:", 15)) req->total = atoll(line + 17);
        if (!strncasecmp(line + 2, "Server:", 7)) { size_t len = strcspn(line + 10, "\r\n"); snprintf(req->server, sizeof req->server, "%.*s", (int)len, line + 10); }
        if (!strncasecmp(line + 2, "Set-Cookie:", 11)) {
            const char *v = line + 13;
            size_t len = strcspn(v, ";\r\n");
            if (!req->set_cookie[0] && len < sizeof req->set_cookie) { memcpy(req->set_cookie, v, len); req->set_cookie[len] = 0; }
        }
    }
    char *body = end + 4;
    size_t first = have - (size_t)(body - buf);
    int stop = 0;
    if (first && req->sink && req->sink(req->user, body, first)) stop = 1;
    while (!stop) {
        ssize_t r = read(fd, buf, sizeof buf);
        if (r < 0) { close(fd); return fail("connection lost"); }
        if (r == 0) break;
        if (req->sink && req->sink(req->user, buf, (size_t)r)) stop = 1;
    }
    close(fd);
    if (stop) return fail("stopped");
    return 0;
}
