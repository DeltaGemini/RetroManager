/* Bringing a game's files to the 3DS's SD card, under <root>/<system>/<path>, as the phone app does into RetroArch's roms folder.
   It never overwrites a file that's already there and never touches saves. */
#ifndef RM_FETCH_H
#define RM_FETCH_H
#include "api.h"

typedef enum { FETCH_OK = 0, FETCH_CANCELLED, FETCH_FAILED, FETCH_NO_SPACE, FETCH_CONFLICT, FETCH_UNSAFE } FetchResult;

typedef struct {
    /* Called as bytes arrive. `done`/`total` cover the whole game. Return non-zero to cancel (the part kept goes on next time). */
    int (*progress)(void *user, long long done, long long total, const char *file);
    void *user;
} FetchOpts;

typedef struct {
    int fetched;            /* files brought over */
    int skipped;            /* already there, same size */
    char message[200];      /* what to tell the person */
} FetchReport;

/* Where a game file goes: root/system/path. 0 on success. */
int fetch_dest(char *out, size_t size, const char *root, const char *system, const char *path);

/* How many of the game's files are already on the card at the right size. */
int fetch_count_present(const char *root, const char *system, const GameFiles *files);

FetchResult fetch_game(Api *api, const char *root, const char *system, const GameFiles *files, const FetchOpts *opts, FetchReport *report);

#endif
