/* The screens: a list on the bottom (touch or buttons), the picture and details of what's picked on the top. */
#include "ui.h"

#include <3ds.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "core/api.h"
#include "core/config.h"
#include "core/fetch.h"
#include "core/fs.h"
#include "core/sysinfo.h"
#include "core/update.h"
#include "core/util.h"
#include "platform/gfx.h"
#include "platform/update_3ds.h"

#ifndef APP_VERSION
#define APP_VERSION "dev"
#endif
#define CONFIG_DIR "sdmc:/3ds/retromanager"
#define CONFIG_PATH CONFIG_DIR "/config.ini"

#define COL(r, g, b) C2D_Color32(r, g, b, 0xff)
#define C_TEXT COL(0xe8, 0xea, 0xf0)
#define C_DIM COL(0x8a, 0x90, 0xa4)
#define C_ACCENT COL(0x6a, 0xa5, 0xff)
#define C_BAR COL(0x1f, 0x24, 0x30)
#define C_ROW COL(0x1d, 0x22, 0x2d)
#define C_SEL COL(0x2f, 0x4a, 0x7a)
#define C_BAD COL(0xff, 0x8a, 0x6a)
#define C_GOOD COL(0x7a, 0xd9, 0x9a)

static Config cfg;
static Api api;
static char who[48];     /* who's signed in, when the server has login on */

/* ================= input ================= */

typedef struct {
    u32 down, repeat;
    int tap, tap_x, tap_y;       /* a touch that began and ended without moving much */
    int touching, drag_dx, drag_dy;   /* finger down; how far it moved since the last frame */
    int start_x, start_y, last_x, last_y, moved;
} Input;

static Input in;

static void input_update(void) {
    hidScanInput();
    in.down = hidKeysDown();
    in.repeat = hidKeysDownRepeat();
    in.tap = 0;
    in.drag_dx = 0;
    in.drag_dy = 0;
    touchPosition t;
    if (hidKeysHeld() & KEY_TOUCH) {
        hidTouchRead(&t);
        if (in.down & KEY_TOUCH) { in.start_x = t.px; in.start_y = t.py; in.last_x = t.px; in.last_y = t.py; in.moved = 0; }
        in.drag_dx = t.px - in.last_x;
        in.drag_dy = t.py - in.last_y;
        in.last_x = t.px;
        in.last_y = t.py;
        if (abs(t.py - in.start_y) > 8 || abs(t.px - in.start_x) > 8) in.moved = 1;
        in.touching = 1;
    } else if (in.touching) {
        in.touching = 0;
        if (!in.moved) { in.tap = 1; in.tap_x = in.start_x; in.tap_y = in.start_y; }
    }
}

/* ================= small drawing helpers ================= */

static void header(const char *title, const char *right) {
    gfx_depth(0.3f);
    gfx_rect(-16, 0, TOP_W + 32, 24, C_BAR);   /* wider than the screen: it moves sideways a little in 3D */
    gfx_depth(0.6f);
    gfx_text(8, 3, 0.6f, C_ACCENT, title, 280);
    if (right) gfx_text(TOP_W - 8 - gfx_text_width(right, 0.5f), 5, 0.5f, C_DIM, right, 130);
    gfx_depth(0.4f);   /* for what is drawn after the header, until it says otherwise */
}

static void bottom_hint(const char *hint) {
    gfx_rect(0, SCREEN_H - 22, BOT_W, 22, C_BAR);
    gfx_text(6, SCREEN_H - 19, 0.45f, C_DIM, hint, BOT_W - 12);
}

static void frame_message(const char *top_title, const char *line1, const char *line2) {
    if (!gfx_begin()) return;
    FOR_TOP_EYES {
        header(top_title, NULL);
        gfx_text(20, 90, 0.7f, C_TEXT, line1, TOP_W - 40);
        if (line2) gfx_text(20, 120, 0.5f, C_DIM, line2, TOP_W - 40);
    }
    gfx_bottom();
    gfx_end();
}

static void busy(const char *what) { frame_message("RetroManager", what, NULL); }

/* Shows a message until A, B or a tap. Returns 1 for A/tap, 0 for B. */
static int message_box(const char *title, const char *text, u32 colour) {
    for (;;) {
        input_update();
        if (!gfx_begin()) return 0;
        FOR_TOP_EYES {
            header(title, NULL);
            gfx_paragraph(16, 40, TOP_W - 32, 0.6f, colour, text, 8);
        }
        gfx_bottom();
        bottom_hint("A: OK");
        gfx_end();
        if (in.down & KEY_A || in.tap) return 1;
        if (in.down & KEY_B) return 0;
    }
}

/* ================= the keyboard ================= */

static int ask_text(const char *hint, const char *initial, char *out, size_t size, int numeric_secret) {
    SwkbdState kb;
    swkbdInit(&kb, numeric_secret ? SWKBD_TYPE_NUMPAD : SWKBD_TYPE_NORMAL, 2, (int)size - 1);
    swkbdSetHintText(&kb, hint);
    if (initial && *initial) swkbdSetInitialText(&kb, initial);
    if (numeric_secret) swkbdSetPasswordMode(&kb, SWKBD_PASSWORD_HIDE_DELAY);
    swkbdSetFeatures(&kb, SWKBD_ALLOW_HOME | SWKBD_ALLOW_RESET | SWKBD_ALLOW_POWER);
    out[0] = 0;
    SwkbdButton b = swkbdInputText(&kb, out, size);
    return b == SWKBD_BUTTON_RIGHT || (numeric_secret && b == SWKBD_BUTTON_CONFIRM);
}

/* ================= a list on the bottom screen ================= */

static int quit_requested;   /* set after a .3dsx update: every screen unwinds so the app can quit and the new one start */

enum { LIST_CHOSEN, LIST_BACK, LIST_KEY, LIST_QUIT /* the system is closing the app (HOME menu) */ };

#define ROW_H 26
#define LIST_Y 28
#define ROWS_VISIBLE 7

typedef struct {
    const char *title;
    int count;
    /* the row's text and a short note on its right */
    void (*row)(void *ctx, int i, char *label, size_t ls, char *note, size_t ns);
    /* draws the top screen for the highlighted row (or for nothing: i = -1) */
    void (*top)(void *ctx, int i);
    void *ctx;
    const char *hint;
    u32 keys;               /* buttons the caller wants to hear about (X, Y, START...) */
} ListView;

typedef struct { int sel, top; float drag; } ListPos;

static void list_clamp(ListView *v, ListPos *p) {
    if (p->sel >= v->count) p->sel = v->count - 1;
    if (p->sel < 0) p->sel = 0;
    if (p->top > p->sel) p->top = p->sel;
    if (p->top < p->sel - ROWS_VISIBLE + 1) p->top = p->sel - ROWS_VISIBLE + 1;
    int max_top = v->count - ROWS_VISIBLE;
    if (p->top > max_top) p->top = max_top;
    if (p->top < 0) p->top = 0;
}

static int list_run(ListView *v, ListPos *p, u32 *key) {
    for (;;) {
        input_update();
        list_clamp(v, p);
        if (in.repeat & KEY_DOWN) p->sel++;
        if (in.repeat & KEY_UP) p->sel--;
        if (in.repeat & (KEY_RIGHT | KEY_R)) p->sel += ROWS_VISIBLE;
        if (in.repeat & (KEY_LEFT | KEY_L)) p->sel -= ROWS_VISIBLE;
        if (v->count && (in.repeat & (KEY_RIGHT | KEY_LEFT | KEY_R | KEY_L)) && p->sel >= v->count) p->sel = v->count - 1;
        /* drag to scroll */
        if (in.touching && in.moved) {
            p->drag -= (float)in.drag_dy / ROW_H;
            int whole = (int)p->drag;
            if (whole) { p->top += whole; p->drag -= (float)whole; int max_top = v->count - ROWS_VISIBLE; if (p->top > max_top) p->top = max_top; if (p->top < 0) p->top = 0; if (p->sel < p->top) p->sel = p->top; if (p->sel > p->top + ROWS_VISIBLE - 1) p->sel = p->top + ROWS_VISIBLE - 1; }
        } else p->drag = 0;
        int chosen = -1;
        if (in.tap && in.tap_y >= LIST_Y && in.tap_y < LIST_Y + ROWS_VISIBLE * ROW_H) {
            int i = p->top + (in.tap_y - LIST_Y) / ROW_H;
            if (i < v->count) { if (i == p->sel) chosen = i; else p->sel = i; }
        }
        list_clamp(v, p);
        if (in.down & KEY_A && v->count) chosen = p->sel;

        if (quit_requested || !gfx_begin()) return LIST_QUIT;
        FOR_TOP_EYES {
            if (v->top) v->top(v->ctx, v->count ? p->sel : -1);
        }
        gfx_bottom();
        gfx_rect(0, 0, BOT_W, 24, C_BAR);
        gfx_text(8, 3, 0.55f, C_TEXT, v->title, BOT_W - 90);
        char counter[24];
        snprintf(counter, sizeof counter, "%d/%d", v->count ? p->sel + 1 : 0, v->count);
        gfx_text(BOT_W - 8 - gfx_text_width(counter, 0.45f), 6, 0.45f, C_DIM, counter, 80);
        for (int r = 0; r < ROWS_VISIBLE; r++) {
            int i = p->top + r;
            if (i >= v->count) break;
            float y = LIST_Y + r * ROW_H;
            gfx_rect(0, y, BOT_W, ROW_H - 2, i == p->sel ? C_SEL : C_ROW);
            char label[160] = "", note[48] = "";
            v->row(v->ctx, i, label, sizeof label, note, sizeof note);
            float note_w = note[0] ? gfx_text_width(note, 0.45f) + 8 : 0;
            gfx_text(8, y + 4, 0.55f, C_TEXT, label, BOT_W - 16 - note_w);
            if (note[0]) gfx_text(BOT_W - 8 - gfx_text_width(note, 0.45f), y + 6, 0.45f, i == p->sel ? C_TEXT : C_DIM, note, 90);
        }
        if (!v->count) gfx_text(12, 60, 0.55f, C_DIM, "Nothing here.", BOT_W - 24);
        bottom_hint(v->hint);
        gfx_end();

        if (chosen >= 0) { p->sel = chosen; return LIST_CHOSEN; }
        if (in.down & KEY_B) return LIST_BACK;
        if (in.down & v->keys) { *key = in.down & v->keys; return LIST_KEY; }
    }
}

/* ================= covers ================= */

#define COVER_SLOTS 24   /* covers, and the pictures on system tiles ("tile:<folder>") */

typedef struct {
    char art[256];
    Pic pic;
    int state;           /* 0 empty, 1 loaded, 2 failed */
    unsigned stamp;
} Cover;

static Cover covers[COVER_SLOTS];
static unsigned cover_clock;

static const Pic *cover_get(const char *art, int may_load) {
    if (!art || !*art) return NULL;
    Cover *oldest = &covers[0];
    for (int i = 0; i < COVER_SLOTS; i++) {
        Cover *c = &covers[i];
        if (c->state && !strcmp(c->art, art)) { c->stamp = ++cover_clock; return c->state == 1 ? &c->pic : NULL; }
        if (!c->state || c->stamp < oldest->stamp) oldest = c;
        if (!c->state) { oldest = c; break; }
    }
    if (!may_load) return NULL;
    if (oldest->state == 1) pic_free(&oldest->pic);
    memset(oldest, 0, sizeof *oldest);
    str_copy(oldest->art, sizeof oldest->art, art);
    oldest->stamp = ++cover_clock;
    oldest->state = 2;
    char url[1024];
    unsigned char *data;
    size_t len;
    int have_url = 0;
    if (!strncmp(art, "tile:", 5)) have_url = snprintf(url, sizeof url, "%s/tiles3ds/%.100s.jpg", api.server, art + 5) < (int)sizeof url;   /* the server's drawn tiles, as small JPEGs (tools/make_3ds_tiles.py) */
    else have_url = !api_art_url(&api, art, url, sizeof url);
    if (have_url && api_fetch(&api, url, &data, &len, 2 * 1024 * 1024) == API_OK) {
        if (!pic_load_jpeg(&oldest->pic, data, len)) oldest->state = 1;
        free(data);
    }
    return oldest->state == 1 ? &oldest->pic : NULL;
}

/* ================= a game's picture and facts on the top screen ================= */

static const char *status_label(const char *s) {
    if (!strcmp(s, "playing")) return "Playing";
    if (!strcmp(s, "backlog")) return "Backlog";
    if (!strcmp(s, "finished")) return "Finished";
    return "";
}

static void draw_game_top(const Game *g, const Details *d, int may_load, const char *extra) {
    header(g->system_label[0] ? g->system_label : "RetroManager", who[0] ? who : NULL);
    const Pic *pic = cover_get(g->art, may_load);
    gfx_depth(1.0f);   /* the box art stands out the most */
    gfx_rect(8, 32, 160, 200, COL(0x0c, 0x0e, 0x13));
    if (pic) pic_draw_fit(pic, 8, 32, 160, 200);
    else gfx_text(24, 120, 0.5f, C_DIM, g->art[0] ? (may_load ? "No picture" : "...") : "No picture", 130);
    gfx_depth(0.5f);
    gfx_paragraph(180, 32, 212, 0.6f, C_TEXT, g->name, 2);
    char line[160];
    float y = 76;
    snprintf(line, sizeof line, "%s%s%s", g->favorite ? "\xE2\x98\x85 Favourite  " : "", status_label(g->status), g->rom_exists ? "" : "  (file missing)");
    if (line[0]) { gfx_text(180, y, 0.5f, C_ACCENT, line, 212); y += 20; }
    if (extra) { gfx_text(180, y, 0.5f, C_DIM, extra, 212); y += 20; }
    if (d) {
        line[0] = 0;
        if (d->released && d->released[0]) str_cat(line, sizeof line, d->released);
        if (d->developer && d->developer[0]) { if (line[0]) str_cat(line, sizeof line, " \xC2\xB7 "); str_cat(line, sizeof line, d->developer); }
        if (line[0]) { gfx_text(180, y, 0.5f, C_DIM, line, 212); y += 18; }
        line[0] = 0;
        if (d->genre && d->genre[0]) str_cat(line, sizeof line, d->genre);
        if (d->players && d->players[0]) { if (line[0]) str_cat(line, sizeof line, " \xC2\xB7 "); str_cat(line, sizeof line, d->players); str_cat(line, sizeof line, strcmp(d->players, "1") ? " players" : " player"); }
        if (line[0]) { gfx_text(180, y, 0.5f, C_DIM, line, 212); y += 18; }
        if (d->desc && d->desc[0]) gfx_paragraph(180, y + 4, 212, 0.45f, C_TEXT, d->desc, (int)((232 - y - 4) / 15));
    }
}

/* ================= signing in ================= */

typedef struct { Accounts acc; } ProfileCtx;

static void profile_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    ProfileCtx *c = ctx;
    str_copy(label, ls, c->acc.profiles[i].name);
    str_copy(note, ns, c->acc.profiles[i].admin ? "admin" : c->acc.profiles[i].has_pin ? "PIN" : "");
}

static void save_config(void) {
    mkdir("sdmc:/3ds", 0777);
    mkdir(CONFIG_DIR, 0777);
    config_save(&cfg, CONFIG_PATH);
}

/* The server wants to know who's using the 3DS. Returns 1 when signed in. */
/* 1 when signed in; 0 when the person backs out. A failure is shown once and the profile list comes back to try again. */
static int sign_in_flow(void) {
    for (;;) {
        ProfileCtx pc;
        busy("Looking up the profiles...");
        int rc = api_accounts(&api, &pc.acc);
        if (rc || !pc.acc.login || !pc.acc.profile_count) {
            message_box("Sign in", rc ? api.error : "This server doesn't have profiles switched on.", rc ? C_BAD : C_TEXT);
            api.error[0] = 0;
            return 0;
        }
        ListView v = { .title = "Who's playing?", .count = pc.acc.profile_count, .row = profile_row, .ctx = &pc, .hint = "A: choose   B: cancel" };
        ListPos pos = { 0 };
        u32 key;
        if (list_run(&v, &pos, &key) != LIST_CHOSEN) { api.error[0] = 0; return 0; }
        const AccountProfile *p = &pc.acc.profiles[pos.sel];
        char pin[16] = "";
        if (p->has_pin && !ask_text("PIN", "", pin, sizeof pin, 1)) continue;
        busy("Signing in...");
        if (api_login(&api, p->name, pin)) {
            char why[320];
            snprintf(why, sizeof why, "%s\n\n(app %s)", api.error, APP_VERSION);
            message_box("Sign in", why, C_BAD);
            api.error[0] = 0;
            continue;
        }
        str_copy(cfg.cookie, sizeof cfg.cookie, api.cookie);
        str_copy(who, sizeof who, p->name);
        save_config();
        return 1;
    }
}

#define WITH_SIGN_IN(rc, call) do { rc = (call); } while (rc == API_SIGN_IN && sign_in_flow())

/* ================= one game ================= */

typedef struct { Game *g; Details d; GameFiles files; int have_details, have_files; } GameView;

static int fetch_progress(void *user, long long done, long long total, const char *file) {
    static u64 last;
    (void)user;
    u64 now = osGetTime();
    input_update();
    if (hidKeysHeld() & KEY_B) return 1;
    if (now - last < 120) return 0;
    last = now;
    if (!gfx_begin()) return 1;
    char a[32], b[32], line[96];
    format_size(a, sizeof a, done);
    format_size(b, sizeof b, total);
    snprintf(line, sizeof line, "%s of %s", a, b);
    FOR_TOP_EYES {
        header("Fetching", NULL);
        gfx_text(20, 70, 0.6f, C_TEXT, file, TOP_W - 40);
        gfx_depth(0.8f);
        gfx_rect(20, 110, TOP_W - 40, 18, C_ROW);
        gfx_rect(20, 110, total > 0 ? (float)(TOP_W - 40) * (float)done / (float)total : 0, 18, C_ACCENT);
        gfx_depth(0.4f);
        gfx_text(20, 136, 0.55f, C_DIM, line, TOP_W - 40);
    }
    gfx_bottom();
    bottom_hint("Hold B to stop. What arrived is kept.");
    gfx_end();
    return 0;
}

static void do_fetch(GameView *gv) {
    FetchOpts opts = { fetch_progress, NULL };
    FetchReport rep;
    FetchResult r = fetch_game(&api, cfg.roms_root, gv->g->system, &gv->files, &opts, &rep);
    message_box(r == FETCH_OK ? "Done" : "Not finished", rep.message, r == FETCH_OK ? C_GOOD : C_BAD);
}

static void game_top(void *ctx, int i) {
    GameView *gv = ctx;
    (void)i;
    char extra[96] = "";
    if (gv->have_files && gv->files.playable) {
        long long total = 0;
        for (int k = 0; k < gv->files.count; k++) total += gv->files.files[k].size;
        char sz[32];
        format_size(sz, sizeof sz, total);
        int here = fetch_count_present(cfg.roms_root, gv->g->system, &gv->files);
        if (here == gv->files.count && here) snprintf(extra, sizeof extra, "On the SD card (%s)", sz);
        else snprintf(extra, sizeof extra, "%s to fetch", sz);
    }
    draw_game_top(gv->g, gv->have_details ? &gv->d : NULL, 1, extra[0] ? extra : NULL);
}

static void game_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    GameView *gv = ctx;
    note[0] = 0;
    (void)ns;
    switch (i) {
    case 0:
        if (!gv->have_files) str_copy(label, ls, "Fetch to the SD card");
        else if (!gv->files.playable) { str_copy(label, ls, "Can't fetch this one"); str_copy(note, ns, "?"); }
        else if (fetch_count_present(cfg.roms_root, gv->g->system, &gv->files) == gv->files.count) str_copy(label, ls, "On the SD card already");
        else str_copy(label, ls, "Fetch to the SD card");
        break;
    case 1: str_copy(label, ls, gv->g->favorite ? "Remove from favourites" : "Add to favourites"); break;
    case 2: snprintf(label, ls, "Status: %s", gv->g->status[0] ? status_label(gv->g->status) : "none"); str_copy(note, ns, "A: next"); break;
    default: str_copy(label, ls, "Back"); break;
    }
}

static void game_screen(Game *g) {
    GameView gv = { .g = g };
    busy("Loading the game...");
    int rc;
    WITH_SIGN_IN(rc, api_details(&api, g->system, g->path, &gv.d));
    gv.have_details = rc == API_OK;
    WITH_SIGN_IN(rc, api_game_files(&api, g->system, g->path, &gv.files));
    gv.have_files = rc == API_OK;
    ListView v = { .title = g->name, .count = 4, .row = game_row, .top = game_top, .ctx = &gv, .hint = "A: choose   B: back" };
    ListPos pos = { 0 };
    u32 key;
    while (list_run(&v, &pos, &key) == LIST_CHOSEN) {
        if (pos.sel == 0) {
            if (!gv.have_files) message_box("Fetch", api.error, C_BAD);
            else if (!gv.files.playable) message_box("Can't fetch this", gv.files.error[0] ? gv.files.error : "The server can't hand this game over.", C_BAD);
            else do_fetch(&gv);
        } else if (pos.sel == 1) {
            busy("Saving...");
            if (api_set_favorite(&api, g->system, g->path, !g->favorite)) message_box("Favourite", api.error, C_BAD);
            else g->favorite = !g->favorite;
        } else if (pos.sel == 2) {
            const char *next = !g->status[0] ? "playing" : !strcmp(g->status, "playing") ? "backlog" : !strcmp(g->status, "backlog") ? "finished" : "";
            busy("Saving...");
            if (api_set_status(&api, g->system, g->path, next)) message_box("Status", api.error, C_BAD);
            else str_copy(g->status, sizeof g->status, next);
        } else break;
    }
    api_free_details(&gv.d);
    api_free_files(&gv.files);
}

static void plain_top(void *ctx, int i) {
    (void)ctx; (void)i;
    header("RetroManager", who[0] ? who : NULL);
    gfx_text(20, 70, 0.7f, C_TEXT, "Your library", TOP_W - 40);
    char line[200];
    snprintf(line, sizeof line, "%s", cfg.server);
    gfx_text(20, 104, 0.5f, C_DIM, line, TOP_W - 40);
    long long free_bytes = fs_free_space(cfg.roms_root);
    if (free_bytes >= 0) {
        char sz[32];
        format_size(sz, sizeof sz, free_bytes);
        snprintf(line, sizeof line, "SD card: %s free", sz);
        gfx_text(20, 128, 0.5f, C_DIM, line, TOP_W - 40);
    }
}


/* ================= choosing a folder on the SD card ================= */

#define MAX_DIRS 512

typedef struct {
    char path[256];
    char *names[MAX_DIRS];   /* [0] is ".." */
    int count;
} Browser;

static int cmp_names(const void *a, const void *b) { return compare_nocase(*(char *const *)a, *(char *const *)b); }

static void browser_load(Browser *b, const char *path) {
    for (int i = 0; i < b->count; i++) free(b->names[i]);
    b->count = 0;
    str_copy(b->path, sizeof b->path, path);
    b->names[b->count++] = strdup("..");
    DIR *d = opendir(b->path);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && b->count < MAX_DIRS) {
        if (e->d_name[0] == '.') continue;
        char full[512];
        struct stat st;
        path_join(full, sizeof full, b->path, e->d_name);
        if (stat(full, &st) || !S_ISDIR(st.st_mode)) continue;
        b->names[b->count++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(b->names + 1, (size_t)b->count - 1, sizeof *b->names, cmp_names);
}

static void browser_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    Browser *b = ctx;
    if (i == 0) { str_copy(label, ls, ".. (up)"); note[0] = 0; return; }
    snprintf(label, ls, "%s/", b->names[i]);
    note[0] = 0;
    (void)ns;
}

static void browser_top(void *ctx, int i) {
    Browser *b = ctx;
    (void)i;
    header("Choose a folder", NULL);
    gfx_text(16, 40, 0.5f, C_DIM, "You are in", TOP_W - 32);
    gfx_paragraph(16, 62, TOP_W - 32, 0.6f, C_TEXT, b->path, 3);
    gfx_text(16, 130, 0.5f, C_DIM, "A: open a folder   X: use this folder", TOP_W - 32);
    gfx_text(16, 152, 0.5f, C_DIM, "B: cancel (no change)", TOP_W - 32);
}

/* Browse the SD card from `start`. Returns 1 and the folder in `out` when one is chosen with X. */
static int browse_folder(const char *title, const char *start, char *out, size_t out_size) {
    Browser b = { 0 };
    char path[256];
    struct stat st;
    str_copy(path, sizeof path, start);
    while (path[0] && (stat(path, &st) || !S_ISDIR(st.st_mode))) {   /* a folder that isn't there yet: the nearest one that is */
        char up[256];
        path_parent(up, sizeof up, path);
        if (!strcmp(up, path)) break;
        str_copy(path, sizeof path, up);
    }
    if (!path[0]) str_copy(path, sizeof path, "sdmc:/");
    browser_load(&b, path);
    ListPos pos = { 0 };
    int chosen = 0;
    for (;;) {
        ListView v = { .title = title, .count = b.count, .row = browser_row, .top = browser_top, .ctx = &b, .hint = "A: open  X: use this folder  B: cancel", .keys = KEY_X };
        u32 key = 0;
        int r = list_run(&v, &pos, &key);
        if (r == LIST_BACK || r == LIST_QUIT) break;
        if (r == LIST_KEY) { str_copy(out, out_size, b.path); chosen = 1; break; }
        char next[512];
        if (pos.sel == 0) path_parent(next, sizeof next, b.path);
        else path_join(next, sizeof next, b.path, b.names[pos.sel]);
        browser_load(&b, next);
        pos.sel = pos.top = 0;
    }
    for (int i = 0; i < b.count; i++) free(b.names[i]);
    return chosen;
}

/* ================= updates ================= */

static char self_path[256];

static void download_progress(void *user, long long got, long long total) {
    static long long last;
    (void)user;
    if (got - last < 32 * 1024 && got < total) return;
    last = got;
    char line[64];
    snprintf(line, sizeof line, "%lld of %lld KB", got / 1024, total / 1024);
    frame_message("Updating", "Downloading the update...", line);
}

/* Looks on the server for a newer build and offers it. `manual`: say so when there's nothing (or nothing to be had). */
static void check_for_update(int manual) {
    UpdateInfo info;
    if (!manual && !strncmp(APP_VERSION, "dev", 3)) return;
    busy("Looking for an update...");
    if (update_check(&api, &info)) {
        if (manual) message_box("Update", api.error, C_BAD);
        return;
    }
    if (!update_wanted(info.name, APP_VERSION)) {
        if (manual) {
            char line[120];
            snprintf(line, sizeof line, "You have %s, and the server has %s: nothing newer.", APP_VERSION, info.name);
            message_box("Update", line, C_TEXT);
        }
        return;
    }
    int as_title = update_running_as_title();
    char text[300];
    snprintf(text, sizeof text, "Version %s is on your server (this is %s). Update now? A: update   B: later\n\nThe app is replaced only after the whole file has arrived and checked out.", info.name, APP_VERSION);
    if (!message_box("Update available", text, C_TEXT)) return;

    char tmp[] = CONFIG_DIR "/update.tmp";
    mkdir(CONFIG_DIR, 0777);
    frame_message("Updating", "Downloading the update...", NULL);
    if (update_download(&api, &info, as_title ? "cia" : "3dsx", tmp, download_progress, NULL)) {
        message_box("Update", api.error, C_BAD);
        return;
    }
    char err[160] = "";
    frame_message("Updating", as_title ? "Installing..." : "Replacing the app...", "Don't switch the console off.");
    int rc = as_title ? update_install_cia(tmp, err, sizeof err) : update_install_3dsx(tmp, self_path, err, sizeof err);
    remove(tmp);
    if (rc) {
        char why[240];
        snprintf(why, sizeof why, "%s\n\nNothing was changed: the app you have still works.", err);
        message_box("Update", why, C_BAD);
        return;
    }
    if (as_title) {
        message_box("Updated", "Installed. Close this app and open it again from the HOME menu to use the new version.", C_GOOD);
    } else if (update_restart_self() == 0) {
        message_box("Updated", "Done. The new version starts when you press A.", C_GOOD);
        quit_requested = 1;
    } else {
        message_box("Updated", "Done. Close this app and start it again to use the new version.", C_GOOD);
    }
}

/* ================= settings ================= */

static void settings_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    (void)ctx;
    note[0] = 0;
    (void)ns;
    switch (i) {
    case 0: snprintf(label, ls, "Server: %s", cfg.server); break;
    case 1: snprintf(label, ls, "Signed in: %s", who[0] ? who : (cfg.cookie[0] ? "yes" : "no")); break;
    case 2: snprintf(label, ls, "Games folder: %s", cfg.roms_root); break;
    case 3: snprintf(label, ls, "Saves folder: %s", cfg.saves_root[0] ? cfg.saves_root : "beside the games (saves/)"); break;
    case 5: snprintf(label, ls, "Systems shown: %s", cfg.all_systems ? "all of them" : "only ones that run well"); break;
    case 4: snprintf(label, ls, "Check for an update"); snprintf(note, ns, "%s", APP_VERSION); break;
    default: snprintf(label, ls, "About RetroManager 3DS %s", APP_VERSION); break;
    }
}

static int choose_server(void) {
    char text[200], server[200];
    if (!ask_text("RetroManager's address, e.g. 192.168.1.10:5000", cfg.server, text, sizeof text, 0)) return 0;
    if (!normalise_server(server, sizeof server, text)) {
        message_box("Address", "That doesn't look like an address I can use. The 3DS can only reach a server over plain http, like http://192.168.1.10:5000.", C_BAD);
        return 0;
    }
    Api probe;
    api_init(&probe, server, "");
    busy("Looking for RetroManager...");
    if (api_health(&probe)) {
        char why[480];
        snprintf(why, sizeof why, "%.200s\n\nAsked: %.100s/api/health\n(app %.20s)\nAn error answer usually comes from another program or a proxy on that address: check the port (RetroManager's is 5000).", probe.error, server, APP_VERSION);
        message_box("Can't reach it", why, C_BAD);
        return 0;
    }
    str_copy(cfg.server, sizeof cfg.server, server);
    cfg.cookie[0] = 0;
    who[0] = 0;
    api_init(&api, cfg.server, "");
    save_config();
    return 1;
}

static void settings_screen(void) {
    ListView v = { .title = "Settings", .count = 7, .row = settings_row, .top = plain_top, .hint = "A: change   B: back" };
    ListPos pos = { 0 };
    u32 key;
    while (list_run(&v, &pos, &key) == LIST_CHOSEN) {
        if (pos.sel == 0) choose_server();
        else if (pos.sel == 1) sign_in_flow();
        else if (pos.sel == 2) {
            char chosen[200];
            if (browse_folder("Games folder", cfg.roms_root, chosen, sizeof chosen)) {
                str_copy(cfg.roms_root, sizeof cfg.roms_root, chosen);
                save_config();
                message_box("Games folder", "Games are fetched into a folder per system inside it, e.g. nds/ and gba/, the way the server names them.", C_TEXT);
            }
        } else if (pos.sel == 3) {
            char chosen[200];
            if (browse_folder("Saves folder", cfg.saves_root[0] ? cfg.saves_root : cfg.roms_root, chosen, sizeof chosen)) {
                str_copy(cfg.saves_root, sizeof cfg.saves_root, chosen);
                save_config();
                message_box("Saves folder", "Only remembered for now: this app doesn't read or write saves yet. Press X in the folder list to pick one. TWiLight Menu++ keeps DS saves in a saves/ folder beside the games, which is what 'beside the games' means.", C_TEXT);
            }
        } else if (pos.sel == 4) {
            check_for_update(1);
        } else if (pos.sel == 5) {
            cfg.all_systems = !cfg.all_systems;
            save_config();
        } else {
            message_box("About", "Browses a RetroManager library over your network and fetches games to the SD card. Saves are never touched for now: leave those to Syncthing (Cargo Shuttle).", C_TEXT);
        }
    }
}

/* ================= tiles: the Console view ================= */

/* The web app's Console page, for two small screens: rows of square tiles on the touch screen (left and right along a row, up
   and down between rows, A opens, B goes back, L and R page), and what the chosen tile is, large, on the top screen. */

#define MAX_ROWS 24
#define BAR_TOP 28   /* below the title bar, with room for the choice outline */
#define HINT_H 22
#define LABEL_H 16
#define TGAP 6

typedef struct {
    const char *title;
    int rows;                                              /* rows mode: this many rows of different tiles */
    int cols, count;                                       /* grid mode (cols > 0): count tiles, cols to a row, no labels */
    int (*row_count)(void *ctx, int row);
    const char *(*row_label)(void *ctx, int row);
    void (*tile)(void *ctx, int row, int i, float x, float y, float size, int selected);   /* grid mode: row is 0, i the tile */
    void (*top)(void *ctx, int row, int i);                /* row -1: nothing to show */
    void *ctx;
    const char *hint;
    u32 keys;
} TileView;

typedef struct {
    int row, col;
    int cols[MAX_ROWS];      /* rows mode: the column last chosen in each row */
    int left[MAX_ROWS];      /* rows mode: the first column shown in each row */
    int first;               /* the first row shown */
    float drag_x, drag_y;
} TilePos;

enum { TILE_CHOSEN, TILE_BACK, TILE_KEY, TILE_QUIT };

static int tiles_stable;        /* frames the same tile has been chosen: covers load once it has rested */
static int tiles_budget;        /* covers that may be fetched this frame (a fetch takes a moment) */

static int tv_rows(const TileView *v) { return v->cols ? (v->count + v->cols - 1) / v->cols : v->rows; }
static int tv_in_row(const TileView *v, int r) {
    if (!v->cols) return v->row_count(v->ctx, r);
    int n = v->count - r * v->cols;
    return n > v->cols ? v->cols : n < 0 ? 0 : n;
}
static float tv_size(const TileView *v) { return v->cols ? (float)(BOT_W - 16 - (v->cols - 1) * TGAP) / (float)v->cols : 76.0f; }
static float tv_pitch(const TileView *v) { return tv_size(v) + TGAP + (v->cols ? 0 : LABEL_H); }
static int tv_visible_rows(const TileView *v) { return (int)((float)(SCREEN_H - BAR_TOP - HINT_H) / tv_pitch(v)); }
static int tv_visible_cols(const TileView *v) { return v->cols ? v->cols : (int)((float)(BOT_W - 8) / (tv_size(v) + TGAP)); }

static void tv_clamp(const TileView *v, TilePos *p) {
    int rows = tv_rows(v);
    if (p->row >= rows) p->row = rows - 1;
    if (p->row < 0) p->row = 0;
    int n = tv_in_row(v, p->row);
    if (p->col >= n) p->col = n - 1;
    if (p->col < 0) p->col = 0;
    int vis = tv_visible_rows(v);
    if (vis < 1) vis = 1;
    if (p->first > p->row) p->first = p->row;
    if (p->first < p->row - vis + 1) p->first = p->row - vis + 1;
    int max_first = rows - vis;
    if (p->first > max_first) p->first = max_first;
    if (p->first < 0) p->first = 0;
    if (!v->cols) {
        int r = p->row < MAX_ROWS ? p->row : MAX_ROWS - 1;
        int vc = tv_visible_cols(v);
        if (p->left[r] > p->col) p->left[r] = p->col;
        if (p->left[r] < p->col - vc + 1) p->left[r] = p->col - vc + 1;
        if (p->left[r] < 0) p->left[r] = 0;
    }
}

/* Moves to another row, keeping the column the person last had there (rows mode) or the same one (grid) */
static void tv_to_row(const TileView *v, TilePos *p, int row) {
    if (!v->cols) {
        int from = p->row < MAX_ROWS ? p->row : MAX_ROWS - 1;
        p->cols[from] = p->col;
        int to = row < MAX_ROWS ? row : MAX_ROWS - 1;
        p->col = p->cols[to];
    }
    p->row = row;
}

static int tiles_run(TileView *v, TilePos *p, u32 *key) {
    int last_row = -1, last_col = -1;
    for (;;) {
        input_update();
        tv_clamp(v, p);
        int rows = tv_rows(v), vis = tv_visible_rows(v);
        int vc = tv_visible_cols(v);
        if (in.repeat & KEY_RIGHT) p->col++;
        if (in.repeat & KEY_LEFT) p->col--;
        if (in.repeat & KEY_R) { if (v->cols) { p->row += vis; } else p->col += vc; }
        if (in.repeat & KEY_L) { if (v->cols) { p->row -= vis; } else p->col -= vc; }
        if (in.repeat & KEY_DOWN) tv_to_row(v, p, p->row + 1 < rows ? p->row + 1 : p->row);
        if (in.repeat & KEY_UP) tv_to_row(v, p, p->row > 0 ? p->row - 1 : 0);
        if (p->col < 0) {   /* grid mode: left from the first tile goes to the end of the row above */
            if (v->cols && p->row > 0) { p->row--; p->col = v->cols - 1; } else p->col = 0;
        }
        if (v->cols && p->row >= rows) p->row = rows - 1;
        if (v->cols && p->row < 0) p->row = 0;
        {
            int n = tv_in_row(v, p->row);
            if (p->col >= n) { if (v->cols && (in.repeat & KEY_RIGHT) && p->row + 1 < rows) { p->row++; p->col = 0; } else p->col = n > 0 ? n - 1 : 0; }
        }
        tv_clamp(v, p);

        int chosen = 0;
        float size = tv_size(v), pitch = tv_pitch(v);
        /* touch: drag along a row or up and down; a tap chooses, a second tap opens */
        if (in.touching && in.moved) {
            p->drag_x -= (float)in.drag_dx;
            p->drag_y -= (float)in.drag_dy;
            if (!v->cols && fabsf(p->drag_x) > fabsf(p->drag_y) && p->drag_x * p->drag_x > 100) {
                int r = p->first + (int)((float)(in.start_y - BAR_TOP) / pitch);
                if (r >= 0 && r < rows && r < MAX_ROWS) {
                    int whole = (int)(p->drag_x / (size + TGAP));
                    if (whole) {
                        int max_left = tv_in_row(v, r) - vc;
                        p->left[r] += whole;
                        if (p->left[r] > max_left) p->left[r] = max_left;
                        if (p->left[r] < 0) p->left[r] = 0;
                        p->drag_x -= (float)whole * (size + TGAP);
                        if (r == p->row) { if (p->col < p->left[r]) p->col = p->left[r]; if (p->col > p->left[r] + vc - 1) p->col = p->left[r] + vc - 1; }
                    }
                }
            } else if (fabsf(p->drag_y) >= pitch / 2) {
                int whole = (int)(p->drag_y / pitch);
                if (whole) {
                    int max_first = rows - vis;
                    p->first += whole;
                    if (p->first > max_first) p->first = max_first;
                    if (p->first < 0) p->first = 0;
                    p->drag_y -= (float)whole * pitch;
                    if (p->row < p->first) tv_to_row(v, p, p->first);
                    if (p->row > p->first + vis - 1) tv_to_row(v, p, p->first + vis - 1);
                }
            }
        } else { p->drag_x = 0; p->drag_y = 0; }
        if (in.tap && in.tap_y >= BAR_TOP && in.tap_y < SCREEN_H - HINT_H) {
            int r = p->first + (int)((float)(in.tap_y - BAR_TOP) / pitch);
            float within = (float)(in.tap_y - BAR_TOP) - (float)(r - p->first) * pitch;
            int c = -1;
            if (r < rows && within >= (v->cols ? 0 : LABEL_H) && within < (v->cols ? 0 : LABEL_H) + size) {
                int base = v->cols ? 0 : p->left[r < MAX_ROWS ? r : MAX_ROWS - 1];
                c = base + (int)((float)(in.tap_x - 8) / (size + TGAP));
                if (in.tap_x < 8 || c >= tv_in_row(v, r)) c = -1;
            }
            if (c >= 0) {
                if (r == p->row && c == p->col) chosen = 1;
                else { tv_to_row(v, p, r); p->col = c; }
            }
        }
        tv_clamp(v, p);
        if (in.down & KEY_A && tv_in_row(v, p->row)) chosen = 1;

        if (p->row == last_row && p->col == last_col) tiles_stable++;
        else { tiles_stable = 0; last_row = p->row; last_col = p->col; }
        tiles_budget = tiles_stable > 3 ? 1 : 0;

        if (quit_requested || !gfx_begin()) return TILE_QUIT;
        int have = tv_in_row(v, p->row) > 0;
        int sel_i = v->cols ? p->row * v->cols + p->col : p->col;
        FOR_TOP_EYES {
            if (v->top) v->top(v->ctx, have ? p->row : -1, sel_i);
        }
        gfx_bottom();
        for (int r = p->first; r < rows && r < p->first + vis + 1; r++) {
            float y = BAR_TOP + (float)(r - p->first) * pitch;
            if (!v->cols) {
                const char *label = v->row_label ? v->row_label(v->ctx, r) : "";
                gfx_text(8, y + 1, 0.42f, C_ACCENT, label, BOT_W - 16);
                y += LABEL_H;
            }
            int slot = r < MAX_ROWS ? r : MAX_ROWS - 1;
            int from = v->cols ? 0 : p->left[slot];
            int n = tv_in_row(v, r);
            for (int c = from; c < n; c++) {
                float x = 8 + (float)(c - from) * (size + TGAP);
                if (x >= BOT_W) break;
                int selected = r == p->row && c == p->col;
                int index = v->cols ? r * v->cols + c : c;
                v->tile(v->ctx, v->cols ? 0 : r, index, x, y, size, selected);
            }
        }
        gfx_rect(0, 0, BOT_W, 24, C_BAR);
        gfx_text(8, 3, 0.55f, C_TEXT, v->title, BOT_W - 90);
        if (v->cols) {
            char counter[24];
            snprintf(counter, sizeof counter, "%d/%d", have ? sel_i + 1 : 0, v->count);
            gfx_text(BOT_W - 8 - gfx_text_width(counter, 0.45f), 6, 0.45f, C_DIM, counter, 80);
        }
        gfx_rect(0, SCREEN_H - HINT_H, BOT_W, HINT_H, C_BAR);
        gfx_text(6, SCREEN_H - 19, 0.4f, C_DIM, v->hint, BOT_W - 12);
        gfx_end();

        if (chosen) return TILE_CHOSEN;
        if (in.down & KEY_B) return TILE_BACK;
        if (in.down & v->keys) { *key = in.down & v->keys; return TILE_KEY; }
    }
}

/* A cover for a tile: one fetch a frame at most, and only once the choice has rested, so moving along a row stays quick */
static const Pic *tile_cover(const char *art) {
    const Pic *pic = cover_get(art, 0);
    if (pic || !art || !*art) return pic;
    if (tiles_budget > 0) { tiles_budget--; return cover_get(art, 1); }
    return NULL;
}

static void draw_tile_frame(float x, float y, float size, int selected, u32 fill) {
    if (selected) gfx_rect(x - 3, y - 3, size + 6, size + 6, C_ACCENT);
    gfx_rect(x, y, size, size, fill);
}

/* What colour a system's tile is: its maker's, as the web page's tiles are */
static u32 family_colour(SysFamily f) {
    switch (f) {
    case FAM_NINTENDO: return COL(0xc2, 0x38, 0x3c);
    case FAM_SEGA: return COL(0x2a, 0x62, 0xc8);
    case FAM_SONY: return COL(0x40, 0x4c, 0xb4);
    case FAM_ATARI: return COL(0xd0, 0x6a, 0x20);
    case FAM_NEC: return COL(0x1f, 0x96, 0x96);
    case FAM_SNK: return COL(0xb8, 0x90, 0x20);
    case FAM_COMPUTER: return COL(0x3a, 0x8a, 0x5a);
    case FAM_ARCADE: return COL(0xa0, 0x30, 0x90);
    default: return COL(0x6a, 0x3a, 0xa0);
    }
}

/* "Nintendo Game Boy Advance" on a tile that already says who made it: just "Game Boy Advance" */
static const char *short_label(const System *s, const SysInfo *info) {
    size_t n = strlen(info->maker);
    if (n && !strncmp(s->label, info->maker, n) && s->label[n] == ' ' && s->label[n + 1]) return s->label + n + 1;
    return s->label;
}

static void tile_system(const System *s, float x, float y, float size, int selected) {
    const SysInfo *info = sysinfo_for(s->name);
    u32 base = family_colour(info->family);
    draw_tile_frame(x, y, size, selected, base);
    char art[120];
    snprintf(art, sizeof art, "tile:%s", s->name);
    const Pic *pic = tile_cover(art);
    if (pic) pic_draw_fit(pic, x, y, size, size);
    gfx_rect(x, y + size - 20, size, 20, C_BAR);
    gfx_text(x + 4, y + size - 17, 0.4f, COL(0xff, 0xff, 0xff), short_label(s, info), size - 8);
}

static void tile_game(const Game *g, float x, float y, float size, int selected) {
    draw_tile_frame(x, y, size, selected, COL(0x0c, 0x0e, 0x13));
    const Pic *pic = tile_cover(g->art);
    if (pic) pic_draw_fit(pic, x + 2, y + 2, size - 4, size - 4);
    else gfx_paragraph(x + 4, y + 6, size - 8, 0.42f, C_DIM, g->name, 4);
    if (g->favorite) gfx_text(x + size - 14, y + 1, 0.45f, COL(0xff, 0xd0, 0x40), "\xE2\x98\x85", 0);
}

static void tile_plain(const char *title, const char *sub, float x, float y, float size, int selected, u32 fill) {
    draw_tile_frame(x, y, size, selected, fill);
    gfx_paragraph(x + 4, y + 8, size - 8, 0.5f, COL(0xff, 0xff, 0xff), title, 3);
    if (sub) gfx_paragraph(x + 4, y + size - 26, size - 8, 0.34f, COL(0xe8, 0xea, 0xf0), sub, 2);
}

/* The top screen for a system: its tile large and standing out, and what is known about it */
static void top_system(const System *s) {
    const SysInfo *info = sysinfo_for(s->name);
    header("Systems", who[0] ? who : NULL);
    gfx_depth(1.0f);
    gfx_rect(8, 32, 160, 200, family_colour(info->family));
    char art[120];
    snprintf(art, sizeof art, "tile:%s", s->name);
    const Pic *pic = cover_get(art, tiles_stable > 3);
    if (pic) pic_draw_fit(pic, 8, 32, 160, 160);
    gfx_rect(8, 192, 160, 40, C_BAR);
    gfx_text(16, 196, 0.5f, COL(0xff, 0xff, 0xff), short_label(s, info), 144);
    char line[96] = "";
    if (info->maker[0] && info->year) snprintf(line, sizeof line, "%s \xC2\xB7 %d", info->maker, info->year);
    else if (info->maker[0]) snprintf(line, sizeof line, "%s", info->maker);
    if (line[0]) gfx_text(16, 214, 0.4f, COL(0xe8, 0xea, 0xf0), line, 144);
    gfx_depth(0.5f);
    char games[48];
    snprintf(games, sizeof games, "%d %s", s->games, s->games == 1 ? "game" : "games");
    gfx_text(184, 44, 0.6f, C_TEXT, games, 200);
    if (!info->runs_well) gfx_paragraph(184, 80, 200, 0.45f, C_DIM, "Not one a New 3DS runs well, so it's usually left out. It shows because 'all systems' is on.", 5);
}

/* ================= the home screen ================= */

typedef struct {
    Home home;
    System *systems;
    int system_count;
    int *shown;              /* indexes into systems: the ones to show */
    int shown_count;
    int list_rows[16];       /* which home list each list row is */
    int lists;
    char label[64];
} HomeCtx;

/* rows: 0 Something to play, 1..lists the lists, then Systems, then Tools */
static int home_systems_row(const HomeCtx *c) { return 1 + c->lists; }

static int home_row_count(void *ctx, int r) {
    HomeCtx *c = ctx;
    if (r == 0) return 1;
    if (r <= c->lists) return c->home.lists[c->list_rows[r - 1]].count;
    if (r == home_systems_row(c)) return c->shown_count;
    return 2;
}

static const char *home_row_label(void *ctx, int r) {
    HomeCtx *c = ctx;
    if (r == 0) return "SOMETHING TO PLAY";
    if (r <= c->lists) {
        const char *name = c->home.lists[c->list_rows[r - 1]].name;
        size_t i = 0;
        for (; name[i] && i < sizeof c->label - 1; i++) c->label[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i]);
        c->label[i] = 0;
        return c->label;
    }
    if (r == home_systems_row(c)) return cfg.all_systems ? "SYSTEMS (ALL)" : "SYSTEMS";
    return "RETROMANAGER";
}

static void home_tile(void *ctx, int r, int i, float x, float y, float size, int selected) {
    HomeCtx *c = ctx;
    if (r == 0) tile_plain("Surprise me", "A game picked at random", x, y, size, selected, COL(0x5a, 0x2a, 0x8a));
    else if (r <= c->lists) tile_game(&c->home.lists[c->list_rows[r - 1]].games[i], x, y, size, selected);
    else if (r == home_systems_row(c)) tile_system(&c->systems[c->shown[i]], x, y, size, selected);
    else if (i == 0) tile_plain("Settings", "Server, folders, updates", x, y, size, selected, COL(0x3a, 0x44, 0x5c));
    else tile_plain(cfg.all_systems ? "Hide the rest" : "Show all systems", cfg.all_systems ? "Only ones that run well" : "Including those that don't run well", x, y, size, selected, COL(0x3a, 0x44, 0x5c));
}

static void home_top(void *ctx, int r, int i) {
    HomeCtx *c = ctx;
    if (r < 0) { header("RetroManager", who[0] ? who : NULL); gfx_text(20, 90, 0.6f, C_DIM, "Nothing here.", TOP_W - 40); return; }
    if (r == 0) {
        header("RetroManager", who[0] ? who : NULL);
        gfx_depth(1.0f);
        gfx_rect(8, 32, 160, 200, COL(0x5a, 0x2a, 0x8a));
        gfx_paragraph(16, 100, 144, 0.7f, COL(0xff, 0xff, 0xff), "Surprise me", 2);
        gfx_depth(0.5f);
        gfx_text(184, 44, 0.55f, C_TEXT, "Something to play", 200);
        gfx_text(184, 70, 0.45f, C_DIM, "A game picked at random from your lists.", 200);
        return;
    }
    if (r <= c->lists) { draw_game_top(&c->home.lists[c->list_rows[r - 1]].games[i], NULL, tiles_stable > 3, NULL); return; }
    if (r == home_systems_row(c)) { top_system(&c->systems[c->shown[i]]); return; }
    plain_top(NULL, 0);
}

static int load_home(HomeCtx *c) {
    int rc = API_PENDING;
    for (int tries = 0; tries < 25 && rc == API_PENDING; tries++) {
        busy(tries ? "The server is still working out your lists..." : "Loading your lists...");
        WITH_SIGN_IN(rc, api_home(&api, &c->home));
        if (rc == API_PENDING) svcSleepThread(1000000000LL);
    }
    return rc;
}

static void home_filter_systems(HomeCtx *c) {
    c->shown_count = 0;
    for (int i = 0; i < c->system_count; i++)
        if ((cfg.all_systems || sysinfo_for(c->systems[i].name)->runs_well) && c->systems[i].games > 0) c->shown[c->shown_count++] = i;
}

static void home_free(HomeCtx *c) {
    api_free_home(&c->home);
    api_free_systems(c->systems);
    free(c->shown);
    memset(c, 0, sizeof *c);
}

static void open_game_by_surprise(HomeCtx *c) {
    int total = 0;
    for (int l = 0; l < c->home.count; l++) total += c->home.lists[l].count;
    if (!total) { message_box("Surprise me", "There are no games in your lists yet.", C_TEXT); return; }
    int pick = (int)(osGetTime() % (u64)total);
    for (int l = 0; l < c->home.count; l++) {
        if (pick < c->home.lists[l].count) { game_screen(&c->home.lists[l].games[pick]); return; }
        pick -= c->home.lists[l].count;
    }
}

static void games_grid(const char *title, GameList *list);

static void open_system(HomeCtx *c, int i) {
    System *s = &c->systems[c->shown[i]];
    GameList games;
    int rc;
    busy("Loading the games...");
    WITH_SIGN_IN(rc, api_games(&api, s->name, &games));
    if (rc) { message_box("Games", api.error, C_BAD); return; }
    games_grid(s->label, &games);
    api_free_gamelist(&games);
}

static void home_screen(void) {
    TilePos pos = { 0 };
    for (;;) {
        HomeCtx c = { 0 };
        int rc = load_home(&c);
        if (rc) {
            /* Still usable without the lists: the systems and settings are there */
            if (rc != API_PENDING && api.error[0]) message_box("Library", api.error, C_BAD);
            memset(&c.home, 0, sizeof c.home);
        }
        for (int l = 0; l < c.home.count && c.lists < 16; l++) if (c.home.lists[l].count > 0) c.list_rows[c.lists++] = l;
        busy("Loading the systems...");
        rc = API_FAILED;
        WITH_SIGN_IN(rc, api_systems(&api, &c.systems, &c.system_count));
        if (rc) { c.systems = NULL; c.system_count = 0; if (api.error[0]) message_box("Systems", api.error, C_BAD); }
        c.shown = malloc(sizeof(int) * ((size_t)c.system_count + 1));
        if (!c.shown) { home_free(&c); return; }
        int reload = 0;
        while (!reload) {
            home_filter_systems(&c);
            TileView v = { .title = "RetroManager", .rows = 3 + c.lists, .row_count = home_row_count, .row_label = home_row_label,
                           .tile = home_tile, .top = home_top, .ctx = &c,
                           .hint = "A open  Y all systems  X reload  START quit", .keys = KEY_START | KEY_X | KEY_Y };
            u32 key = 0;
            int r = tiles_run(&v, &pos, &key);
            if (r == TILE_QUIT || (r == TILE_KEY && (key & KEY_START))) { home_free(&c); return; }
            if (r == TILE_BACK) continue;
            if (r == TILE_KEY && (key & KEY_X)) { reload = 1; break; }
            if (r == TILE_KEY && (key & KEY_Y)) { cfg.all_systems = !cfg.all_systems; save_config(); continue; }
            if (pos.row == 0) open_game_by_surprise(&c);
            else if (pos.row <= c.lists) game_screen(&c.home.lists[c.list_rows[pos.row - 1]].games[pos.col]);
            else if (pos.row == home_systems_row(&c)) open_system(&c, pos.col);
            else if (pos.col == 0) settings_screen();
            else { cfg.all_systems = !cfg.all_systems; save_config(); }
        }
        home_free(&c);
    }
}

/* ================= a system's games ================= */

typedef struct {
    GameList *list;
    int *shown;          /* indexes into list->games after the search */
    int count;
    char search[64];
} GamesCtx;

static void games_filter(GamesCtx *c) {
    c->count = 0;
    for (int i = 0; i < c->list->count; i++)
        if (!c->search[0] || contains_nocase(c->list->games[i].name, c->search)) c->shown[c->count++] = i;
}

static void games_tile(void *ctx, int r, int i, float x, float y, float size, int selected) {
    GamesCtx *c = ctx;
    (void)r;
    tile_game(&c->list->games[c->shown[i]], x, y, size, selected);
}

static void games_top(void *ctx, int r, int i) {
    GamesCtx *c = ctx;
    if (r < 0) { header("RetroManager", who[0] ? who : NULL); gfx_text(20, 90, 0.6f, C_DIM, c->search[0] ? "Nothing matches that search." : "No games.", TOP_W - 40); return; }
    draw_game_top(&c->list->games[c->shown[i]], NULL, tiles_stable > 3, NULL);
}

static void games_grid(const char *title, GameList *list) {
    GamesCtx c = { .list = list };
    c.shown = malloc(sizeof(int) * ((size_t)list->count + 1));
    if (!c.shown) return;
    games_filter(&c);
    TilePos pos = { 0 };
    char heading[96];
    for (;;) {
        if (c.search[0]) snprintf(heading, sizeof heading, "%.40s: \"%.40s\"", title, c.search);
        else str_copy(heading, sizeof heading, title);
        TileView v = { .title = heading, .cols = 4, .count = c.count, .tile = games_tile, .top = games_top, .ctx = &c,
                       .hint = "A open  X search  Y favourite  L/R page  B back", .keys = KEY_X | KEY_Y };
        u32 key = 0;
        int r = tiles_run(&v, &pos, &key);
        int sel = pos.row * 4 + pos.col;
        if (r == TILE_BACK || r == TILE_QUIT) break;
        if (r == TILE_CHOSEN) { game_screen(&list->games[c.shown[sel]]); continue; }
        if (key & KEY_X) {
            char text[64];
            if (ask_text("Search these games", c.search, text, sizeof text, 0)) { str_copy(c.search, sizeof c.search, text); games_filter(&c); memset(&pos, 0, sizeof pos); }
        } else if ((key & KEY_Y) && c.count) {
            Game *g = &list->games[c.shown[sel]];
            busy("Saving...");
            if (api_set_favorite(&api, g->system, g->path, !g->favorite)) message_box("Favourite", api.error, C_BAD);
            else g->favorite = !g->favorite;
        }
    }
    free(c.shown);
}

/* ================= start ================= */

void ui_run(const char *self) {
    str_copy(self_path, sizeof self_path, self);
    config_defaults(&cfg);
    config_load(&cfg, CONFIG_PATH);
    hidSetRepeatParameters(20, 5);
    api_init(&api, cfg.server, cfg.cookie);
    while (!cfg.server[0]) {
        if (!message_box("Welcome", "Let's find your RetroManager. Type its address next, like 192.168.1.10:5000, the one you use in a browser. Press B to quit.", C_TEXT)) return;
        choose_server();
    }
    check_for_update(0);
    if (!quit_requested) home_screen();
    for (int i = 0; i < COVER_SLOTS; i++) if (covers[i].state == 1) pic_free(&covers[i].pic);
}
