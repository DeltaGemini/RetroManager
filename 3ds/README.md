# RetroManager for the Nintendo 3DS

A small native app for a 3DS with custom firmware: browse your RetroManager library on the two screens and fetch games to the SD card. It is a client of the server's API ([docs/api.md](../docs/api.md)), not a web view.

**Top screen:** the game's cover and details. **Bottom screen:** a list you can drive with the D-pad or the touch screen (tap to select, tap again to open, drag to scroll).

## What it does, compared with the Android app

| Android app | 3DS app |
|---|---|
| Console page: Continue playing, Playing/Backlog, Favourites, collections | Yes: the same lists, from `/api/console/home` |
| Systems and game lists, search | Yes (search with **X**, on the list you are in) |
| Game details, cover | Yes (cover as a small JPEG; description, year, developer, genre, players) |
| Favourites, play status | Yes (**Y** on a list; buttons on a game) |
| Profiles and PINs | Yes, when the server has login on (sign-in is kept on the card) |
| Fetch a game to the phone, resuming, disc tracks | Yes, to `sdmc:/roms/<system>/<same path as on the server>` (change it in Settings) |
| Start the game in RetroArch | **No.** A 3DS homebrew app can't start another emulator with a game. Run the fetched game from whatever you use for it (TWiLight Menu++, the Homebrew Launcher, ...) |
| Save and save-state sync | **No, on purpose.** Saves are left to Syncthing (Cargo Shuttle), so two things never fight over the same save folder |
| Add games, scraping, Tools, themes, widgets, offline pages, Tailscale | No: do those in a browser |
| https | No: the 3DS can't check modern certificates, so the app speaks plain `http`, for a server on your own network |

A game can be fetched only if the server has a player for its system (the same list the phone app uses); otherwise the game page says it can't.

Fetching never overwrites: a file already there at the right size is skipped, and a file of the same name but a different size is left alone and reported. A file arrives as `.syncthing.<name>.tmp` and is renamed when whole, so Syncthing doesn't send half a game on, and a cut-off download carries on from where it got to. BIOS files are not fetched.

## Controls

| | |
|---|---|
| D-pad, L/R, touch | Move, page, drag |
| A / tap | Open |
| B | Back |
| X | Search the list (on the home screen: reload) |
| Y | Favourite on/off |
| START | Quit (home screen) |
| Hold B while fetching | Stop (what arrived is kept) |

First start asks for the server's address (`192.168.1.10:5000`); **Settings** on the home screen changes it, signs in as another profile and sets the **games folder** and the **saves folder**. Both are chosen by browsing the SD card (A opens a folder, X uses the one you are in, B cancels). Settings are in `sdmc:/3ds/retromanager/config.ini`.

## Saves folder

TWiLight Menu++ (nds-bootstrap) keeps a DS game's save as `saves/<rom name>.sav` in a `saves` folder beside the `.nds` files (so `sdmc:/roms/nds/saves/`); other systems it launches use `<rom name>.sav` (GBA, GB/GBC, NES) or `<rom name>.srm` (SNES, Genesis). The default, "beside the games", means `<games folder>/<system>/saves`. The setting is only stored for now: **the app doesn't read or write saves**.

## Building

With [devkitPro](https://devkitpro.org) (devkitARM and libctru; `3ds-dev` and `3ds-libjpeg-turbo` packages):

    make -C 3ds          # RetroManager3DS.3dsx, for the Homebrew Launcher: copy to sdmc:/3ds/

or without installing anything: `docker run --rm -v "$PWD/3ds":/src -w /src devkitpro/devkitarm make`. CI builds it on every push and keeps the `.3dsx` with the run (Actions, **RetroManager3DS**).

CI also builds a `.cia` (install it with FBI) with makerom, kept with the run as **RetroManager3DS-cia**; its title settings are in `app.rsf`. Not yet tried on a console.

## Console view

The home screen is the web app's Console page for two screens: rows of tiles on the touch screen (Something to play, your lists as covers, Systems as coloured tiles with maker and year, then Settings), the chosen tile large on top. Left/right choose, up/down change row, A opens, B goes back, L/R page, Y shows all systems or only those that run well; touch works too (tap to choose, tap again to open, drag along a row or up and down). The pictures on system tiles are the web page's own artwork, as small JPEGs the server serves from `/tiles3ds/` (made from `frontend/tiles/` by `tools/make_3ds_tiles.py`; run it again when tiles change). A system opens as a grid of covers (X search, Y favourite). By default only systems a New 3DS runs well are shown (`core/sysinfo.c`): 3DS, DS/DSi, GBA, GB, GBC, NES, SNES, Mega Drive, Master System, Game Gear, PC Engine, Neo Geo Pocket, WonderSwan and PS1.

## 3D

The top screen uses the console's 3D slider: the cover stands out the most, the header and text a little, the background stays in the screen. Slider at zero draws it flat, as before. Depth is a sideways shift per eye (`gfx_depth` in `platform/gfx.c`); covers are still flat pictures.

## Updating

Released builds update themselves from your RetroManager server. A release puts its `.3dsx` and `.cia` (and a `version.json` with their sizes and SHA-256) in the server's `/app/3ds/`; the app looks there when it opens (and under Settings › Check for an update) and offers the newer version. The whole file is downloaded and checked first. Then a `.cia` goes through the console's title installer, and a `.3dsx` replaces the file the app was started from (the old one stays beside it as `.3dsx.old`). If anything fails, the app you have is untouched. Builds from `make` or CI say `dev` and never ask: the version is set by the release (`make APP_VERSION=2.11.0`). The first updating build has to be installed by hand.

## Layout and tests

- `source/core/`: portable C with no 3DS calls: `json`, `api` (the client), `fetch` (downloads with resume, safe paths, free space), `config`, `util`. It talks to the network through `http.h` and to the card through `fs.h`.
- `source/platform/`: the 3DS side: `http_3ds.c` (the HTTP service), `fs_3ds.c`, `gfx.c` (citro2d, text, JPEG covers).
- `source/ui.c`: the screens.
- `tests/`: the core compiled for a desktop with plain sockets and run against the real server by `tests/test_3ds_client.py` (with AddressSanitizer). The screens, the HTTP service and the covers can only be tried on a 3DS.
