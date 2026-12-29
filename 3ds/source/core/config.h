#ifndef RM_CONFIG_H
#define RM_CONFIG_H

#define CONFIG_DEFAULT_ROOT "sdmc:/roms"

typedef struct {
    char server[200];       /* http://host:port */
    char cookie[256];       /* the sign-in cookie, if the server has login on */
    char roms_root[200];    /* where fetched games go: <roms_root>/<system>/ */
    char saves_root[200];   /* where saves live: empty = beside the games, in <roms_root>/<system>/saves (as TWiLight Menu++ keeps DS saves); else this one folder. Kept for save sync; nothing writes saves yet. */
    int all_systems;        /* 1: the Console view shows every system, not just those that run well on a New 3DS */
} Config;

void config_defaults(Config *c);
/* Missing file is fine (defaults stay). Returns 1 if a file was read. */
int config_load(Config *c, const char *path);
int config_save(const Config *c, const char *path);

#endif
