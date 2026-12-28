/* What the app needs from the network. platform/http_3ds.c does it with the 3DS's HTTP service; tests/http_host.c with plain sockets. */
#ifndef RM_HTTP_H
#define RM_HTTP_H
#include <stddef.h>

/* Called with each piece of the body as it arrives; return non-zero to stop the transfer. */
typedef int (*HttpSink)(void *user, const void *data, size_t len);

typedef struct {
    const char *method;      /* "GET" (default when NULL), "POST", "PUT" */
    const char *url;         /* http://host:port/path */
    const char *cookie;      /* sent as Cookie: when set */
    const char *body;        /* sent as application/json when set */
    long long range_from;    /* > 0: ask only for the bytes from here on (a download carried on) */
    HttpSink sink;
    void *user;
    /* answers */
    int status;              /* HTTP status, 0 when nothing was received */
    char set_cookie[256];    /* the first name=value of a Set-Cookie header, if any */
    char server[64];         /* the Server: header, if any (who answered: gunicorn, nginx...) */
    long long total;         /* the whole body's length, if the server said (for Range: of what's left) */
} HttpReq;

/* 0 when a response arrived (whatever its status); non-zero when the connection or transfer failed (http_error() says why). */
int http_perform(HttpReq *req);
const char *http_error(void);

#endif
