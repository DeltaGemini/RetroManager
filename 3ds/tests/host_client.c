#define _DEFAULT_SOURCE
#include <unistd.h>
/* The app's portable code against a real RetroManager: ./host_client <server> <scratch folder>. Prints one line per check, exits non-zero on the first failure. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "api.h"
#include "config.h"
#include "fetch.h"
#include "json.h"
#include "sha256.h"
#include "sysinfo.h"
#include "update.h"
#include "util.h"

static int checks;
#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } } while (0)

static void units(void) {
    char out[64];
    JVal *j = json_parse("{\"a\":[1,2.5,true,null,\"x\\u00e9\\n\"],\"b\":{\"c\":\"d\"},\"e\":\"\\ud83c\\udfae\"}", 62, NULL, 0);
    CHECK(j == NULL || json_len(json_get(j, "a")) == 5);
    json_free(j);
    const char *doc = "{\"a\":[1,2.5,true,null,\"x\\u00e9\\n\"],\"b\":{\"c\":\"d\"},\"e\":\"\\ud83c\\udfae\"}";
    j = json_parse(doc, strlen(doc), NULL, 0);
    CHECK(j && json_len(json_get(j, "a")) == 5);
    CHECK(json_num(json_at(json_get(j, "a"), 1) ? j : j, "zzz", 7) == 7);
    CHECK(!strcmp(json_str(json_get(j, "b"), "c"), "d"));
    CHECK(!strcmp(json_at(json_get(j, "a"), 4)->str, "x\xc3\xa9\n"));
    CHECK(!strcmp(json_str(j, "e"), "\xf0\x9f\x8e\xae"));
    CHECK(json_str(j, "missing")[0] == 0);
    json_free(j);
    const char *bad[] = { "", "{", "[1,", "{\"a\" 1}", "{\"a\":}", "\"abc", "[1 2]", "nul" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { char err[64]; CHECK(json_parse(bad[i], strlen(bad[i]), err, sizeof err) == NULL); CHECK(err[0]); }

    CHECK(url_encode(out, sizeof out, "a b/ü.png", 1) > 0 && !strcmp(out, "a%20b/%C3%BC.png"));
    CHECK(url_encode(out, sizeof out, "a/b", 0) > 0 && !strcmp(out, "a%2Fb"));
    CHECK(url_encode(out, 4, "abcdef", 1) < 0);
    CHECK(path_is_safe("Game.sfc") && path_is_safe("sub/Game (USA).sfc"));
    CHECK(!path_is_safe("../x") && !path_is_safe("/x") && !path_is_safe("a/../b") && !path_is_safe("a//b") && !path_is_safe(".hidden") && !path_is_safe("c:/x") && !path_is_safe("a\\b") && !path_is_safe(""));
    CHECK(normalise_server(out, sizeof out, " 192.168.1.10:5000/ ") && !strcmp(out, "http://192.168.1.10:5000"));
    CHECK(normalise_server(out, sizeof out, "192.168.1.10") && !strcmp(out, "http://192.168.1.10:5000"));
    CHECK(normalise_server(out, sizeof out, "nas.local:80") && !strcmp(out, "http://nas.local:80"));
    CHECK(normalise_server(out, sizeof out, "http://nas.local") && !strcmp(out, "http://nas.local:5000"));
    CHECK(!normalise_server(out, sizeof out, "https://nas.local") && !normalise_server(out, sizeof out, "  ") && !normalise_server(out, sizeof out, "http://"));
    path_parent(out, sizeof out, "sdmc:/roms/nds");
    CHECK(!strcmp(out, "sdmc:/roms"));
    path_parent(out, sizeof out, "sdmc:/roms/");
    CHECK(!strcmp(out, "sdmc:/"));
    path_parent(out, sizeof out, "sdmc:/");
    CHECK(!strcmp(out, "sdmc:/"));
    path_join(out, sizeof out, "sdmc:/", "roms");
    CHECK(!strcmp(out, "sdmc:/roms"));
    path_join(out, sizeof out, "sdmc:/roms", "nds");
    CHECK(!strcmp(out, "sdmc:/roms/nds"));
    CHECK(contains_nocase("Super Mario Land", "mario") && !contains_nocase("Zelda", "mario") && contains_nocase("x", ""));
    format_size(out, sizeof out, 1536);
    CHECK(!strcmp(out, "1.5 KB"));
}

static long long last_done, last_total;
static int progress(void *user, long long done, long long total, const char *file) {
    (void)file;
    int *limit = user;
    last_done = done;
    last_total = total;
    return limit && *limit && done >= *limit;   /* cancel once this much has arrived */
}

static long long size_of(const char *path) { struct stat st; return stat(path, &st) ? -1 : (long long)st.st_size; }

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: host_client <server> <scratch>\n"); return 2; }
    units();

    Config cfg;
    char path[600];
    snprintf(path, sizeof path, "%s/config.ini", argv[2]);
    config_defaults(&cfg);
    CHECK(!config_load(&cfg, path) && !strcmp(cfg.roms_root, "sdmc:/roms"));
    strcpy(cfg.server, argv[1]);
    strcpy(cfg.cookie, "rm_profile=abc");
    strcpy(cfg.saves_root, "sdmc:/roms/nds/saves");
    CHECK(config_save(&cfg, path) == 0 && config_save(&cfg, path) == 0);
    Config again;
    config_defaults(&again);
    CHECK(config_load(&again, path) && !strcmp(again.server, argv[1]) && !strcmp(again.cookie, "rm_profile=abc") && !strcmp(again.saves_root, "sdmc:/roms/nds/saves"));

    CHECK(again.all_systems == 0);
    again.all_systems = 1;
    CHECK(config_save(&again, path) == 0);
    Config third;
    config_defaults(&third);
    CHECK(config_load(&third, path) && third.all_systems == 1);
    CHECK(sysinfo_for("PSX")->runs_well && sysinfo_for("ps1")->runs_well && sysinfo_for("megadrive")->runs_well && sysinfo_for("nds")->runs_well);
    CHECK(!sysinfo_for("n64")->runs_well && !sysinfo_for("neogeo")->runs_well && !sysinfo_for("arcade")->runs_well && !sysinfo_for("segacd")->runs_well);
    CHECK(!sysinfo_for("something-new")->runs_well && !sysinfo_for("")->runs_well && sysinfo_for("snes")->year == 1990 && !strcmp(sysinfo_for("gba")->maker, "Nintendo"));

    /* the GPU's texture layout: 8x8 tiles in Z order, tiles left to right then down */
    CHECK(tex_tile_offset(32, 0, 0) == 0 && tex_tile_offset(32, 1, 0) == 1 && tex_tile_offset(32, 0, 1) == 2 && tex_tile_offset(32, 2, 0) == 4 &&
          tex_tile_offset(32, 7, 7) == 63 && tex_tile_offset(32, 8, 0) == 64 && tex_tile_offset(32, 0, 8) == 4 * 64 && tex_tile_offset(32, 31, 15) == 7 * 64 + 63);
    {
        static char seen[64 * 32];
        int ok = 1;
        for (unsigned y = 0; y < 32; y++)
            for (unsigned x = 0; x < 64; x++) { size_t o = tex_tile_offset(64, x, y); if (o >= sizeof seen || seen[o]) ok = 0; else seen[o] = 1; }
        CHECK(ok);
    }
    /* sampling model: a 160-high picture in a 256-high texture, drawn with top = 1, bottom = 1 - h/th. The GPU reads v = 1 at
       memory row 0 (the first console photo showed it: padding first, then the picture upside down). */
    {
        unsigned h = 160, th = 256;
        int right = 1;
        for (unsigned screen_row = 0; screen_row < h; screen_row++) {   /* the cell's rows, top to bottom, run from v = 1 down to 1 - h/th */
            double v = 1.0 - ((double)screen_row + 0.5) / (double)th;
            unsigned memory_row = (unsigned)((1.0 - v) * (double)th);
            if (tex_memory_row(screen_row, th) != memory_row) right = 0;   /* the row written where this screen row reads is picture row screen_row */
        }
        CHECK(right);
        /* the layout of the first console build and PR 40 wrote picture row y to memory row th - 1 - y: reading memory rows 0..159 gave 96 blank rows, then the last 64 picture rows upside down */
        unsigned blank = 0, strip = 0;
        for (unsigned memory_row = 0; memory_row < h; memory_row++) { if (th - 1 - memory_row >= h) blank++; else strip++; }
        CHECK(blank == 96 && strip == 64);
    }

    Api api;
    api_init(&api, argv[1], "");
    CHECK(api_health(&api) == API_OK);
    Api wrong;
    api_init(&wrong, "http://127.0.0.1:1", "");
    CHECK(api_health(&wrong) == API_FAILED && strstr(wrong.error, "Can't reach"));

    Accounts acc;
    CHECK(api_accounts(&api, &acc) == API_OK && !acc.login);

    System *systems;
    int n_systems;
    CHECK(api_systems(&api, &systems, &n_systems) == API_OK);
    int snes = -1;
    for (int i = 0; i < n_systems; i++) if (!strcmp(systems[i].name, "snes")) snes = i;
    CHECK(snes >= 0 && systems[snes].games >= 2);
    api_free_systems(systems);

    GameList games;
    CHECK(api_games(&api, "snes", &games) == API_OK && games.count >= 2);
    int one = -1;
    for (int i = 0; i < games.count; i++) if (strstr(games.games[i].name, "Game One")) one = i;
    CHECK(one >= 0 && !strcmp(games.games[one].system, "snes") && !games.games[one].favorite);
    for (int i = 1; i < games.count; i++) CHECK(compare_nocase(games.games[i - 1].name, games.games[i].name) <= 0);
    char rom[512];
    strcpy(rom, games.games[one].path);

    CHECK(api_set_favorite(&api, "snes", rom, 1) == API_OK);
    CHECK(api_set_status(&api, "snes", rom, "playing") == API_OK);
    api_free_gamelist(&games);
    CHECK(api_games(&api, "snes", &games) == API_OK);
    for (int i = 0; i < games.count; i++) if (!strcmp(games.games[i].path, rom)) { CHECK(games.games[i].favorite); CHECK(!strcmp(games.games[i].status, "playing")); }
    api_free_gamelist(&games);

    Home home;
    int rc = API_PENDING;
    for (int tries = 0; tries < 50 && rc == API_PENDING; tries++) { rc = api_home(&api, &home); if (rc == API_PENDING) usleep(200000); }
    CHECK(rc == API_OK);
    int has_playing = 0, has_fav = 0;
    for (int i = 0; i < home.count; i++) { if (!strcmp(home.lists[i].id, "playing")) has_playing = 1; if (!strcmp(home.lists[i].id, "favourites")) has_fav = 1; }
    CHECK(has_playing && has_fav);
    api_free_home(&home);

    CHECK(api_set_favorite(&api, "snes", rom, 0) == API_OK && api_set_status(&api, "snes", rom, "") == API_OK);

    Details d;
    CHECK(api_details(&api, "snes", rom, &d) == API_OK);
    api_free_details(&d);
    CHECK(api_details(&api, "snes", "nope.sfc", &d) != API_OK && api.error[0]);

    /* a disc game: the playlist and its track */
    GameFiles files;
    CHECK(api_game_files(&api, "psx", "Disc Game.cue", &files) == API_OK && files.playable && files.count == 2);
    char root[600], dest[900], part[1000];
    snprintf(root, sizeof root, "%s/roms", argv[2]);
    CHECK(fetch_count_present(root, "psx", &files) == 0);

    /* stop it part way: the part stays, and the next go carries on from there */
    int limit = 1;
    FetchOpts stop_early = { progress, &limit };
    FetchReport rep;
    CHECK(fetch_game(&api, root, "psx", &files, &stop_early, &rep) == FETCH_CANCELLED);
    FetchOpts normal = { progress, NULL };
    FetchResult second = fetch_game(&api, root, "psx", &files, &normal, &rep);
    if (second != FETCH_OK) printf("fetch said %d: %s\n", second, rep.message);
    CHECK(second == FETCH_OK && rep.fetched == 2);
    CHECK(last_done == last_total && last_total == files.files[0].size + files.files[1].size);
    for (int i = 0; i < files.count; i++) { CHECK(!fetch_dest(dest, sizeof dest, root, "psx", files.files[i].path)); CHECK(size_of(dest) == files.files[i].size); }
    CHECK(fetch_count_present(root, "psx", &files) == 2);
    CHECK(fetch_game(&api, root, "psx", &files, &normal, &rep) == FETCH_OK && rep.fetched == 0 && rep.skipped == 2);

    /* a half-arrived file from an earlier try is carried on, byte for byte */
    GameFiles gba;
    CHECK(api_game_files(&api, "gba", "Pocket Game.gba", &gba) == API_OK && gba.count == 1);
    CHECK(!fetch_dest(dest, sizeof dest, root, "gba", gba.files[0].path));
    snprintf(part, sizeof part, "%s/roms/gba", argv[2]);
    mkdir(part, 0777);
    snprintf(part, sizeof part, "%s/roms/gba/.syncthing.%s.tmp", argv[2], gba.files[0].path);
    FILE *f = fopen(part, "wb");
    CHECK(f);
    for (int i = 0; i < 1000; i++) fputc(3, f);
    fclose(f);
    CHECK(fetch_game(&api, root, "gba", &gba, &normal, &rep) == FETCH_OK && rep.fetched == 1);
    f = fopen(dest, "rb");
    CHECK(f);
    int wrong_bytes = 0;
    long long got = 0;
    for (int c; (c = fgetc(f)) != EOF; got++) if (c != 3) wrong_bytes++;
    fclose(f);
    CHECK(got == 4096 && !wrong_bytes);
    CHECK(size_of(part) < 0);   /* the temporary file is gone */

    /* a different file with the same name is never overwritten */
    f = fopen(dest, "wb");
    fputs("mine", f);
    fclose(f);
    CHECK(fetch_game(&api, root, "gba", &gba, &normal, &rep) == FETCH_CONFLICT && size_of(dest) == 4);

    /* a server naming a path outside the folder is refused */
    GameFiles evil = { .count = 1 };
    evil.files = calloc(1, sizeof *evil.files);
    strcpy(evil.files[0].path, "../../escape.bin");
    evil.files[0].size = 1;
    CHECK(fetch_game(&api, root, "gba", &evil, &normal, &rep) == FETCH_UNSAFE);
    free(evil.files);
    api_free_files(&gba);
    api_free_files(&files);

    /* a game the server can't hand over says why */
    GameFiles none;
    CHECK(api_game_files(&api, "snes", "missing.sfc", &none) == API_OK && !none.playable && none.error[0]);
    api_free_files(&none);

    char url[400];
    CHECK(api_art_url(&api, "box2d/a b.png", url, sizeof url) == 0 && strstr(url, "/api/thumb/160/box2d/a%20b.png?fmt=jpg"));
    unsigned char *data;
    size_t len;
    CHECK(api_fetch(&api, "http://127.0.0.1:1/x", &data, &len, 100) == API_FAILED);

    /* updates: the server's /app/3ds/ (the test put a good .cia and a .3dsx whose checksum is wrong there) */
    {
        Sha256 sh;
        char hex[65];
        sha256_init(&sh);
        sha256_add(&sh, "abc", 3);
        sha256_hex(&sh, hex);
        CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        CHECK(update_wanted("2.11.0", "2.10.0") && !update_wanted("2.10.0", "2.10.0") && !update_wanted("2.11.0", "dev") && !update_wanted("", "2.10.0"));
        UpdateInfo info;
        char dest[600];
        snprintf(dest, sizeof dest, "%s/update.tmp", argv[2]);
        if (argc > 3) {   /* the test put builds on the server */
            CHECK(update_check(&api, &info) == API_OK && !strcmp(info.name, "9.9.9") && info.size_cia > 0);
            CHECK(update_download(&api, &info, "cia", dest, NULL, NULL) == API_OK);
            FILE *f = fopen(dest, "rb");
            CHECK(f != NULL);
            char head[8] = { 0 };
            if (f) { CHECK(fread(head, 1, 7, f) == 7); fclose(f); }
            CHECK(!strcmp(head, "CIADATA"));
            CHECK(update_download(&api, &info, "3dsx", dest, NULL, NULL) == API_FAILED && strstr(api.error, "doesn't match") && access(dest, F_OK) != 0);
        } else {
            CHECK(update_check(&api, &info) == API_FAILED && strstr(api.error, "no 3DS update"));
        }
    }
    printf("OK %d checks\n", checks);
    return 0;
}
