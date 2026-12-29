#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

void config_defaults(Config *c) {
    memset(c, 0, sizeof *c);
    str_copy(c->roms_root, sizeof c->roms_root, CONFIG_DEFAULT_ROOT);
}

int config_load(Config *c, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *key = line, *value = eq + 1;
        if (!strcmp(key, "server")) str_copy(c->server, sizeof c->server, value);
        else if (!strcmp(key, "cookie")) str_copy(c->cookie, sizeof c->cookie, value);
        else if (!strcmp(key, "all_systems")) c->all_systems = atoi(value) != 0;
        else if (!strcmp(key, "saves_root")) str_copy(c->saves_root, sizeof c->saves_root, value);
        else if (!strcmp(key, "roms_root") && *value) str_copy(c->roms_root, sizeof c->roms_root, value);
    }
    fclose(f);
    return 1;
}

int config_save(const Config *c, const char *path) {
    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "server=%s\ncookie=%s\nroms_root=%s\nsaves_root=%s\nall_systems=%d\n", c->server, c->cookie, c->roms_root, c->saves_root, c->all_systems);
    if (fclose(f)) return -1;
    remove(path);   /* the card's file system won't rename over a file */
    return rename(tmp, path);
}
