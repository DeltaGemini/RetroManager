#include "sysinfo.h"

#include <string.h>
#include <strings.h>

typedef struct { const char *ids; SysInfo info; } Entry;   /* ids: folder names separated by spaces */

/* runs_well: 3DS, DS/DSi, GBA (native or by open_agb_firm), and the 8/16-bit systems and handhelds that emulate fully on a New 3DS, plus PS1 game by game.
   Not: N64 (few games), Mega CD, 32X, arcade, Neo Geo, and anything from Saturn/Dreamcast/PSP/GameCube on. */
static const Entry table[] = {
    { "3ds n3ds",                       { "Nintendo", 2011, FAM_NINTENDO, 1 } },
    { "nds",                            { "Nintendo", 2004, FAM_NINTENDO, 1 } },
    { "dsi",                            { "Nintendo", 2008, FAM_NINTENDO, 1 } },
    { "gba",                            { "Nintendo", 2001, FAM_NINTENDO, 1 } },
    { "gb",                             { "Nintendo", 1989, FAM_NINTENDO, 1 } },
    { "gbc",                            { "Nintendo", 1998, FAM_NINTENDO, 1 } },
    { "nes famicom",                    { "Nintendo", 1983, FAM_NINTENDO, 1 } },
    { "fds",                            { "Nintendo", 1986, FAM_NINTENDO, 1 } },
    { "snes sfc",                       { "Nintendo", 1990, FAM_NINTENDO, 1 } },
    { "megadrive genesis",              { "Sega", 1988, FAM_SEGA, 1 } },
    { "mastersystem sms",               { "Sega", 1985, FAM_SEGA, 1 } },
    { "gamegear",                       { "Sega", 1990, FAM_SEGA, 1 } },
    { "pcengine tg16 supergrafx",       { "NEC", 1987, FAM_NEC, 1 } },
    { "ngp ngpc",                       { "SNK", 1998, FAM_SNK, 1 } },
    { "wonderswan wonderswancolor",     { "Bandai", 1999, FAM_OTHER, 1 } },
    { "psx ps1",                        { "Sony", 1994, FAM_SONY, 1 } },
    { "n64",                            { "Nintendo", 1996, FAM_NINTENDO, 0 } },
    { "nvb virtualboy",                 { "Nintendo", 1995, FAM_NINTENDO, 0 } },
    { "pokemini",                       { "Nintendo", 2001, FAM_NINTENDO, 0 } },
    { "gc ngc gamecube",                { "Nintendo", 2001, FAM_NINTENDO, 0 } },
    { "wii",                            { "Nintendo", 2006, FAM_NINTENDO, 0 } },
    { "wiiu",                           { "Nintendo", 2012, FAM_NINTENDO, 0 } },
    { "nsw switch",                     { "Nintendo", 2017, FAM_NINTENDO, 0 } },
    { "segacd",                         { "Sega", 1991, FAM_SEGA, 0 } },
    { "sega32x",                        { "Sega", 1994, FAM_SEGA, 0 } },
    { "sg-1000 sg1000",                 { "Sega", 1983, FAM_SEGA, 0 } },
    { "saturn",                         { "Sega", 1994, FAM_SEGA, 0 } },
    { "dreamcast",                      { "Sega", 1998, FAM_SEGA, 0 } },
    { "ps2",                            { "Sony", 2000, FAM_SONY, 0 } },
    { "psp",                            { "Sony", 2004, FAM_SONY, 0 } },
    { "ps3",                            { "Sony", 2006, FAM_SONY, 0 } },
    { "psvita",                         { "Sony", 2011, FAM_SONY, 0 } },
    { "pcenginecd tg-cd",               { "NEC", 1988, FAM_NEC, 0 } },
    { "neogeo",                         { "SNK", 1990, FAM_SNK, 0 } },
    { "neogeocd",                       { "SNK", 1994, FAM_SNK, 0 } },
    { "atari2600",                      { "Atari", 1977, FAM_ATARI, 0 } },
    { "atari5200",                      { "Atari", 1982, FAM_ATARI, 0 } },
    { "atari7800",                      { "Atari", 1986, FAM_ATARI, 0 } },
    { "atarilynx lynx",                 { "Atari", 1989, FAM_ATARI, 0 } },
    { "atarijaguar jaguar",             { "Atari", 1993, FAM_ATARI, 0 } },
    { "arcade mame mame-libretro fba fbneo cps1 cps2 cps3 naomi daphne", { "", 0, FAM_ARCADE, 0 } },
    { "dos pc amiga c64 msx zxspectrum amstradcpc x68000 scummvm atarist atari800", { "", 0, FAM_COMPUTER, 0 } },
};

static const SysInfo other = { "", 0, FAM_OTHER, 0 };

const SysInfo *sysinfo_for(const char *folder) {
    size_t n = folder ? strlen(folder) : 0;
    if (!n) return &other;
    for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
        const char *p = table[i].ids;
        while (*p) {
            const char *end = strchr(p, ' ');
            size_t len = end ? (size_t)(end - p) : strlen(p);
            if (len == n && !strncasecmp(p, folder, n)) return &table[i].info;
            p += len;
            while (*p == ' ') p++;
        }
    }
    return &other;
}
