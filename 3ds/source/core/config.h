#ifndef RM_CONFIG_H
#define RM_CONFIG_H

#define CONFIG_DEFAULT_ROOT "sdmc:/roms"

typedef struct {
    char server[200];       /* http://host:port */
    char cookie[256];       /* the sign-in cookie, if the server has login on */
    char roms_root[200];    /* where fetched games go: <roms_root>/<system>/ */
} Config;

void config_defaults(Config *c);
/* Missing file is fine (defaults stay). Returns 1 if a file was read. */
int config_load(Config *c, const char *path);
int config_save(const Config *c, const char *path);

#endif
