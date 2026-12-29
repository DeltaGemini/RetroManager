/* The screens: a list on the bottom (touch or buttons), the picture and details of what's picked on the top. */
#include "ui.h"

#include <3ds.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "core/api.h"
#include "core/config.h"
#include "core/fetch.h"
#include "core/fs.h"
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
    int touching, drag_dy;       /* finger down; how far it moved since the last frame */
    int start_x, start_y, last_y, moved;
} Input;

static Input in;

static void input_update(void) {
    hidScanInput();
    in.down = hidKeysDown();
    in.repeat = hidKeysDownRepeat();
    in.tap = 0;
    in.drag_dy = 0;
    touchPosition t;
    if (hidKeysHeld() & KEY_TOUCH) {
        hidTouchRead(&t);
        if (in.down & KEY_TOUCH) { in.start_x = t.px; in.start_y = t.py; in.last_y = t.py; in.moved = 0; }
        in.drag_dy = t.py - in.last_y;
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

#define COVER_SLOTS 12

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
    if (!api_art_url(&api, art, url, sizeof url) && api_fetch(&api, url, &data, &len, 2 * 1024 * 1024) == API_OK) {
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

/* ================= a list of games ================= */

typedef struct {
    GameList *list;
    int *shown;          /* indexes into list->games after the search */
    int count;
    char search[64];
    int last_sel, stable;
} GamesCtx;

static void games_filter(GamesCtx *c) {
    c->count = 0;
    for (int i = 0; i < c->list->count; i++)
        if (!c->search[0] || contains_nocase(c->list->games[i].name, c->search)) c->shown[c->count++] = i;
}

static void games_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    GamesCtx *c = ctx;
    const Game *g = &c->list->games[c->shown[i]];
    snprintf(label, ls, "%s%s", g->favorite ? "\xE2\x98\x85 " : "", g->name);
    if (g->status[0]) str_copy(note, ns, status_label(g->status));
    else if (g->system_label[0] && strcmp(g->system, g->system_label)) str_copy(note, ns, g->system_label);
    else if (g->system[0]) str_copy(note, ns, g->system);
}

static void games_top(void *ctx, int i) {
    GamesCtx *c = ctx;
    if (i < 0) { header("RetroManager", who[0] ? who : NULL); gfx_text(20, 90, 0.6f, C_DIM, c->search[0] ? "Nothing matches that search." : "No games.", TOP_W - 40); return; }
    if (i == c->last_sel) c->stable++;
    else { c->last_sel = i; c->stable = 0; }
    /* load a cover once the highlight has rested a moment, not on every step of a fast scroll */
    draw_game_top(&c->list->games[c->shown[i]], NULL, c->stable > 10, NULL);
}

static void games_screen(const char *title, GameList *list) {
    GamesCtx c = { .list = list, .last_sel = -1 };
    c.shown = malloc(sizeof(int) * ((size_t)list->count + 1));
    if (!c.shown) return;
    games_filter(&c);
    ListPos pos = { 0 };
    char heading[96];
    for (;;) {
        if (c.search[0]) snprintf(heading, sizeof heading, "%s: \"%s\"", title, c.search);
        else str_copy(heading, sizeof heading, title);
        ListView v = { .title = heading, .count = c.count, .row = games_row, .top = games_top, .ctx = &c,
                       .hint = "A: open  X: search  Y: favourite  B: back", .keys = KEY_X | KEY_Y };
        u32 key = 0;
        int r = list_run(&v, &pos, &key);
        if (r == LIST_BACK || r == LIST_QUIT) break;
        if (r == LIST_CHOSEN) { game_screen(&list->games[c.shown[pos.sel]]); continue; }
        if (key & KEY_X) {
            char text[64];
            if (ask_text("Search these games", c.search, text, sizeof text, 0)) { str_copy(c.search, sizeof c.search, text); games_filter(&c); pos.sel = pos.top = 0; c.last_sel = -1; }
        } else if ((key & KEY_Y) && c.count) {
            Game *g = &list->games[c.shown[pos.sel]];
            busy("Saving...");
            if (api_set_favorite(&api, g->system, g->path, !g->favorite)) message_box("Favourite", api.error, C_BAD);
            else g->favorite = !g->favorite;
        }
    }
    free(c.shown);
}

/* ================= systems ================= */

typedef struct { System *systems; int count; } SystemsCtx;

static void systems_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    SystemsCtx *c = ctx;
    str_copy(label, ls, c->systems[i].label);
    snprintf(note, ns, "%d", c->systems[i].games);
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

static void systems_screen(void) {
    SystemsCtx c = { 0 };
    busy("Loading the systems...");
    int rc;
    WITH_SIGN_IN(rc, api_systems(&api, &c.systems, &c.count));
    if (rc) { message_box("Systems", api.error, C_BAD); return; }
    ListView v = { .title = "Systems", .count = c.count, .row = systems_row, .top = plain_top, .ctx = &c, .hint = "A: open   B: back" };
    ListPos pos = { 0 };
    u32 key;
    while (list_run(&v, &pos, &key) == LIST_CHOSEN) {
        GameList games;
        busy("Loading the games...");
        WITH_SIGN_IN(rc, api_games(&api, c.systems[pos.sel].name, &games));
        if (rc) { message_box("Games", api.error, C_BAD); continue; }
        games_screen(c.systems[pos.sel].label, &games);
        api_free_gamelist(&games);
    }
    api_free_systems(c.systems);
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
    ListView v = { .title = "Settings", .count = 6, .row = settings_row, .top = plain_top, .hint = "A: change   B: back" };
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
        } else {
            message_box("About", "Browses a RetroManager library over your network and fetches games to the SD card. Saves are never touched for now: leave those to Syncthing (Cargo Shuttle).", C_TEXT);
        }
    }
}

/* ================= the home screen ================= */

typedef struct {
    Home home;
    int total;           /* lists, then Systems, then Settings */
} HomeCtx;

static void home_row(void *ctx, int i, char *label, size_t ls, char *note, size_t ns) {
    HomeCtx *c = ctx;
    if (i < c->home.count) { str_copy(label, ls, c->home.lists[i].name); snprintf(note, ns, "%d", c->home.lists[i].count); }
    else if (i == c->home.count) str_copy(label, ls, "All systems");
    else str_copy(label, ls, "Settings");
}

static void home_top(void *ctx, int i) {
    HomeCtx *c = ctx;
    if (i >= 0 && i < c->home.count && c->home.lists[i].count) {
        /* the first game of the list, to give the row a face */
        draw_game_top(&c->home.lists[i].games[0], NULL, 0, NULL);
        gfx_text(180, 200, 0.45f, C_DIM, c->home.lists[i].name, 212);
        return;
    }
    plain_top(NULL, i);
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

static void home_screen(void) {
    HomeCtx c = { 0 };
    ListPos pos = { 0 };
    for (;;) {
        int rc = load_home(&c);
        if (rc) {
            /* Still usable without the lists: the systems and settings are there */
            if (rc != API_PENDING && api.error[0]) message_box("Library", api.error, C_BAD);
            memset(&c.home, 0, sizeof c.home);
        }
        c.total = c.home.count + 2;
        ListView v = { .title = "RetroManager", .count = c.total, .row = home_row, .top = home_top, .ctx = &c, .hint = "A: open   X: reload   START: quit", .keys = KEY_START | KEY_X };
        u32 key = 0;
        int reload = 0;
        for (;;) {
            int r = list_run(&v, &pos, &key);
            if (r == LIST_KEY && (key & KEY_START)) { api_free_home(&c.home); return; }
            if (r == LIST_KEY) { reload = 1; break; }
            if (r == LIST_QUIT) { api_free_home(&c.home); return; }
            if (r == LIST_BACK) continue;
            if (pos.sel < c.home.count) games_screen(c.home.lists[pos.sel].name, &c.home.lists[pos.sel]);
            else if (pos.sel == c.home.count) systems_screen();
            else settings_screen();
        }
        if (reload) api_free_home(&c.home);
    }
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
