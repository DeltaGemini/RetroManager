# RetroManager

A self-hosted web app for a retro game library kept in the EmulationStation layout: it manages `gamelist.xml` metadata and media, plays games in the browser, and has an Android app that plays them in RetroArch. It runs as a single Docker container on your own network.

> **No games or media included.** RetroManager is a tool for organising a library you already have. This project does not supply, link to or help obtain ROMs, BIOS files, disc images, or game artwork, screenshots or videos. Only use games you own and are legally allowed to copy where you live. Metadata and artwork downloaded through the scrapers come from the sources named in [CREDITS.md](CREDITS.md), under their own terms.
>
> **Games shown are for illustration only.** The game titles, box art, logos and screenshots that appear in this README's screenshots, and in any other picture of RetroManager here, are there only to show what the app does with a library. They belong to their publishers and owners, are not part of RetroManager, and are not included in, distributed with or obtainable through this project.

## AI Disclosure
This entire project has been created with Claude Code based on my own design and iterative feedback. If you are against AI coding...  I hate that I use it but it has enabled me to make tools that otherwise I wouldn't have the time to learn to build myself, so I'll live with my hypocrisy. AI for art is just bad though - don't do that.

## Quick start

```bash
git clone https://github.com/DeltaGemini/RetroManager.git
cd RetroManager
docker compose up -d
```

Then open `http://<this machine>:5000` from your own network (don't open the port to the internet: see [Keeping it safe](docs/setup.md#keeping-it-safe)). The first time, RetroManager takes you through five short steps: how you play (RetroArch, or just a folder; it can read your `retroarch.cfg`), where your games are, optional ScreenScraper and RetroAchievements sign-ins, and whether several people share it. Everything after the first step can be skipped. Nothing has to be edited first: the library is a folder called `RetroGames` beside `docker-compose.yml` until you [point it at folders you already have](docs/setup.md#1-paths).

**Using the published image** (no build, and it suits a NAS or a compose manager): [`docker-compose.yml`](docker-compose.yml) is the template. Swap `build: .` for the `image:` line in it, copy [`.env.example`](.env.example) to `.env` and set `RETRO_DIR` (or the per-folder settings) to your folders. Images are published for PCs and 64-bit Raspberry Pis when a version is released, and `docker compose pull && docker compose up -d` updates.

**The Android app** is attached to each [release](https://github.com/DeltaGemini/RetroManager/releases), and RetroManager offers it to phones itself (see [The Android app](docs/phone.md)). The repository carries the current signed build in `frontend/app/`, so the image serves it to phones and installs it from there; you can also download it from the release. To serve a build of your own (signed with your own key, so it won't update over this one), put `RetroManager.apk` and `version.json` (what `android/build.sh` makes) in a folder and mount it over the app folder, with the optional line in `docker-compose.yml`.

## Will it work with my setup?

RetroManager reads and manages a library laid out as `roms/<system>/`, with pictures and videos in `media/` (or beside the games). Two kinds of library work:

- **EmulationStation** (Batocera, RetroPie, EmuDeck), with each system's `gamelist.xml` kept in its ROM folder: it is read and written back (backed up first), and media named in it is shown, including `./images` and `./videos` kept beside the games.
- **Plain folders with no gamelist**: games are found by file extension, scraped and shown with a Missing Metadata badge, and a `gamelist.xml` is written when you save.

**RetroArch playlists (`.lpl`) are not read.** If RetroArch is where your games are listed, point RetroManager at the folders the games are in. RetroArch's save layouts are understood: saves and states per system, per emulator (RetroArch's default), per game folder, loose or beside the games, and **Tools > Set up** can match them from your `retroarch.cfg`. `.zip` and `.7z` archives are not treated as games, and a few systems need a BIOS you supply.

## What it does

- **Library**: every system and game in an EmulationStation-style library, with each game's details, pictures, videos and manual. Edit them and they're written back to `gamelist.xml`, with a backup first. [More](docs/library.md)
- **Scraping**: fills in details and pictures from ScreenScraper, IGDB, RetroAchievements, TheGamesDB, SteamGridDB, LaunchBox, GameTDB, libretro and Steam, one game at a time or the whole library, recognising games by checksum. [More](docs/scraping.md)
- **Library health**: finds what's wrong (duplicates, missing entries, unlinked pictures, multi-disc games without a playlist, badly styled names) and fixes it. [More](docs/library.md#library-health)
- **Add games**: from a phone or PC, or a folder you've copied them to; it works out the system and files them. [More](docs/library.md#adding-games)
- **Console, Bookcase, Timeline**: the collection as a games console's home screen, a shelf of boxes, or one long timeline. [More](docs/console.md)
- **Play in the browser**: many systems play straight from the page, with your saves. [More](docs/console.md#playing-in-the-browser)
- **The Android app**: the Console on a phone, playing in the RetroArch already there, with saves and save states kept in step with the server, and offline play. [More](docs/phone.md)
- **Saves**: each game's saves and save states, Syncthing conflicts resolved, zipped backups, and a profile per person if you want one. [More](docs/library.md#saves-tool) · [Profiles](docs/profiles.md)
- **Achievements, play history, stats**: RetroAchievements progress, what's been played and when, and a dashboard tile. [More](docs/library.md)

## The API

Everything the pages and the Android app do goes through a JSON HTTP API on the same port (`http://<host>:5000/api/...`), so you can script a library the same way: [GameManager](https://github.com/DeltaGemini/GameManager) reads it to show RetroManager games. What you can do with it:

- **Browse**: list systems, a system's games and one game's details, the missing-media report, library stats, the Bookcase and Timeline data, and thumbnails scaled to a few sizes.
- **Edit the library**: create, update and remove game entries (a preview shows the XML a save would write), upload media, set favourites, play status and collections.
- **Add games**: resumable uploads, then analyse, identify and commit to file them into the right system.
- **Scrape**: look up a game on each source, apply the pictures and fields you pick, run the background scrape, generate 3D boxes and Mix pictures, and match series on IGDB.
- **Library health**: scan every system, then fix what it finds (relink, rename, merge discs, move duplicates, empty ROMs and orphaned media aside), run the ROM check, and restore or prune gamelist backups.
- **Play**: serve ROMs, BIOS and EmulatorJS files to the browser, and read and write battery saves and save states for a person, including RetroArch's own states.
- **Phone app**: what the app needs to start a game in RetroArch, played notices, and RetroArch setup shared between phones.
- **Saves and backups**: list a game's saves, resolve Syncthing conflicts, renumber or thin save states, zip save backups, back up RetroManager's own data.
- **Achievements and stats**: RetroAchievements progress and unlocks, play history, and the Console's home data.
- **Settings and people**: read and change settings (keys are never sent back), first-run setup, and profiles, PINs and sign-in.

**There are no API keys.** With login off, which is how it starts, anyone who can reach the port can use every route above, including ones that edit settings and delete games and ROM files (`DELETE /api/systems/<system>/games/<rom path>?delete_rom=1`, `POST /api/storage/delete`). Turn on login before sharing the network, and read [Keeping it safe](docs/setup.md#keeping-it-safe). With login on, every request needs a signed-in device and players can only read and keep their own lists and saves. Browsers are stopped from changing anything from another site's page; curl and apps are not.

Every route, with its body and what it returns, is in [API](docs/api.md).

## Documentation

| Page | What's in it |
|---|---|
| [Setting up](docs/setup.md) | Where the library goes, settings, running and updating, the folder layout, troubleshooting |
| [The Library and its tools](docs/library.md) | Browsing, editing and adding games; every tool under 🧰 Tools |
| [Scraping](docs/scraping.md) | The sources, what each gives, Fill the gaps and the Background scrape, matching |
| [Console, Bookcase, Timeline and playing](docs/console.md) | The pages for looking through the collection, and playing in the browser |
| [The Android app](docs/phone.md) | Installing it, playing in RetroArch, saves, offline, controllers, shortcuts |
| [Profiles](docs/profiles.md) | A profile per person, sign-in, and telling RetroArch about them |
| [API](docs/api.md) | The HTTP API the pages use |
| [Developing and releasing](docs/development.md) | How it's built, where things are in the code, making a release |

## Screenshots

*These show a demo library of made-up games: every name, description and picture in them was invented and drawn by `tools/make_demo_library.py`, so they show no one else's games. No games of any kind are included with RetroManager.*

**Library**: systems, games and a game's details.

![Library page with a demo library's Game Boy Advance games and one made-up game open](docs/screenshots/library.webp)

**Bookcase**: one shelf per system, each game's box spine out.

![Bookcase with made-up games on the Atari 2600 and Nintendo 64 shelves](docs/screenshots/bookcase.webp)

Click a box to take it off the shelf:

![A made-up game's box taken off the shelf, with its details card](docs/screenshots/bookcase-open.webp)

**Timeline**: every game by release year, or grouped by decade. Pick series to join their games with a line.

![Timeline of the demo library by year](docs/screenshots/timeline.webp)

![Timeline grouped by decade](docs/screenshots/timeline-decades.webp)

**Library health**: every system's scan in one table.

![Library health table](docs/screenshots/library-health.webp)

## How the parts fit together

RetroManager is the hub: one server, with the library's folders, that a browser, the Android app and RetroArch on your other devices all work from. Nothing talks to anything else directly; everything goes through the server or the folders it shares.

```mermaid
flowchart LR
    ra_phone["RetroArch on the phone<br/>(or Azahar, Dolphin)"]
    rmapp["RetroManager app<br/>(Android)"]
    server[("RetroManager server<br/>with the library folders:<br/>roms · media · saves · savestates · BIOS")]
    browser["Web browser"]
    ra_pi["RetroArch / EmulationStation<br/>on a Pi or another device"]
    internet["Scraping sources, EmulatorJS<br/>(the internet)"]

    ra_phone <-- "starts games ·<br/>its saves and states" --> rmapp
    rmapp <-- "games · saves · states · setup" --> server
    server <-- "pages · edits · playing" --> browser
    server <-- "the same files:<br/>shared or Syncthing" --> ra_pi
    server -- "game details, pictures" --> internet
```

What moves, and when:

| Between | What | Which way | When |
|---|---|---|---|
| Browser and server | The pages, the library, your edits, pictures | Both | As you use it |
| | A game's file and BIOS, to play it in the browser | Server → browser | When you press Play |
| | Battery saves; the browser's own save states | Both | As you play |
| | RetroArch's save states, to carry on a Pi game in the browser, or the other way | Both | When you load one, or send one to the Pi |
| Phone app and server | The pages and game lists, kept on the phone | Server → phone | As they're opened; used when the server can't be reached |
| | Game files, BIOS, pictures and manuals (not videos) | Server → phone | When a game is fetched or played |
| | Battery saves and RetroArch save states, per person | Both | Before a game starts and when you come back from it, and every half hour or so in the background |
| | That a game was played (for Continue playing) | Phone → server | When it starts |
| | RetroArch's setup: core overrides, options, overlays | One phone → server → another | When you save or apply it |
| | The app itself, when there's a newer one | Server → phone | When the app opens |
| Phone app and RetroArch | Which game to start and with which core | App → RetroArch | When you press Play |
| | Which core ran a game, whether it started; save folders in a core's override (if you turn that on) | Both | Around each game |
| RetroArch elsewhere and the folders | Games, gamelists and pictures read; saves and states written | Both | Directly, as those devices play: the same files, shared or synced |
| Server and the internet | Game details, pictures, manuals and videos; a ROM's checksum to recognise it (Hasheous, can be turned off); EmulatorJS the first time a system is played in the browser | Mostly in | When you scrape, or play in the browser |

The phone never talks to RetroArch on another device, and games played in an emulator of their own (Azahar, Dolphin) keep their saves to themselves. Nothing leaves your network except what the scraping sources are asked, and the files fetched from them.

## Licence and credits

RetroManager is under the MIT licence ([LICENSE](LICENSE)). The artwork, fonts and layouts that come with it from other people, what it fetches when it's used, and the services it can ask are listed with their terms in [CREDITS.md](CREDITS.md). No games, BIOS files or media are supplied.
