/* RetroManager's HTTP API, as the 3DS app uses it (docs/api.md): systems, games, lists, details, the files of a game, favourites, play status, sign-in. */
#ifndef RM_API_H
#define RM_API_H
#include <stddef.h>

#include "http.h"
#include "json.h"

typedef struct {
    char server[200];       /* http://host:port */
    char cookie[256];       /* the sign-in, when the server has login on */
    char error[200];        /* why the last call failed, for the person */
} Api;

enum { API_OK = 0, API_FAILED = -1, API_SIGN_IN = -2, API_PENDING = -3 };

typedef struct {
    char name[64];          /* folder name, as the API wants it */
    char label[96];
    int games;
} System;

typedef struct {
    char *path, *name, *system, *system_label, *art;   /* art: a path for /api/thumb/, "" if none */
    char status[16];        /* playing, backlog, finished or "" */
    unsigned char favorite, rom_exists, phone_playable;
} Game;

typedef struct {
    char *id, *name;
    Game *games;
    int count;
} GameList;

typedef struct {
    GameList *lists;
    int count;
} Home;

typedef struct {
    char *desc, *developer, *publisher, *released, *genre, *players;
    double rating;          /* 0..1, 0 if unknown */
} Details;

typedef struct {
    char path[512];         /* relative to the system's folder */
    long long size;
} GameFile;

typedef struct {
    int playable;
    char error[160];
    GameFile *files;
    int count;
} GameFiles;

typedef struct {
    char name[48];
    int has_pin;
    int admin;
} AccountProfile;

typedef struct {
    int login;              /* the server has login switched on */
    int signed_in;
    char who[48];
    AccountProfile profiles[16];
    int profile_count;
} Accounts;

void api_init(Api *a, const char *server, const char *cookie);

/* Library */
int api_health(Api *a);
int api_accounts(Api *a, Accounts *out);
int api_login(Api *a, const char *profile, const char *pin);
int api_systems(Api *a, System **out, int *count);
int api_games(Api *a, const char *system, GameList *out);
int api_home(Api *a, Home *out);                       /* API_PENDING while the server works the lists out */
int api_details(Api *a, const char *system, const char *path, Details *out);
int api_game_files(Api *a, const char *system, const char *path, GameFiles *out);
int api_set_favorite(Api *a, const char *system, const char *path, int favorite);
int api_set_status(Api *a, const char *system, const char *path, const char *status);   /* "" clears */

/* The URL of a game's picture, as a small JPEG (what the 3DS can draw). */
int api_art_url(const Api *a, const char *art, char *out, size_t out_size);
/* The URL of one of a game's files for downloading. */
int api_file_url(const Api *a, const char *system, const char *path, char *out, size_t out_size);

/* GET `url` into memory (at most max bytes; NUL-terminated). For pictures. */
int api_fetch(Api *a, const char *url, unsigned char **data, size_t *len, size_t max);

void api_free_systems(System *s);
void api_free_gamelist(GameList *l);
void api_free_home(Home *h);
void api_free_details(Details *d);
void api_free_files(GameFiles *f);

/* Parse helpers, exposed for the tests */
void game_from_json(Game *g, const JVal *o, const char *system, const char *label);

#endif
