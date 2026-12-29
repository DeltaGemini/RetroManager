/* The app updating itself from the RetroManager server it browses: /app/3ds/ holds version.json and the builds of the
   release that server runs. Nothing replaces the app until the whole file has arrived and its checksum matches. */
#ifndef RM_UPDATE_H
#define RM_UPDATE_H
#include "api.h"

typedef struct {
    char name[32];                 /* the version the server has */
    long long size_cia, size_3dsx;
    char sha_cia[65], sha_3dsx[65];
} UpdateInfo;

/* API_OK with info filled; API_FAILED with api->error (including: this server has no 3DS build to offer). */
int update_check(Api *a, UpdateInfo *out);

/* Is `offered` worth offering to someone running `mine`? Not for a development build, and not for the same version. */
int update_wanted(const char *offered, const char *mine);

typedef void (*UpdateProgress)(void *user, long long got, long long total);

/* Download "cia" or "3dsx" to `dest`, checking size and checksum. On any failure `dest` is removed and api->error says why. */
int update_download(Api *a, const UpdateInfo *info, const char *kind, const char *dest, UpdateProgress progress, void *user);

#endif
