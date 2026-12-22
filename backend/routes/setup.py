"""
The first time RetroManager is opened: a few steps (/setup) that show where
the library is and whether it can be written to, and where RetroArch keeps its
saves (in folders of their own, or beside the games), and ask for a ScreenScraper
account, with how to get one, or to go on without. Nothing has to be put in a
file first: docker-compose.yml has a place for everything unless told otherwise.

It's wanted until it has been gone through (or skipped) once, on a copy that
looks new: no ScreenScraper credentials, no profiles and no login. An
installation from before there was one is never asked.
"""

import json
import os
import time
from pathlib import Path

from flask import jsonify

from backend.core import (
    app,
    apply_settings,
    _request_json,
    BIOS_BASE,
    DATA_DIR,
    INBOX_BASE,
    logger,
    MEDIA_BASE,
    RETROARCH_BASE,
    ROMS_BASE,
    SAVE_BACKUP_BASE,
    SAVE_PROFILES,
    SAVES_BASE,
    SAVESTATES_BASE,
    save_finder,
    scraper,
    settings,
)
from backend import retroarch_cfg
from backend.saves import is_save_file
from backend.routes.accounts import accounts, is_admin

DONE = Path(DATA_DIR) / 'setup.json'
# (key, what it's called, where it is, whether RetroManager writes there)
FOLDERS = [
    ('roms', 'Games', ROMS_BASE, True, 'a folder per system (snes, gba, psx...), with each system\'s games inside'),
    ('media', 'Pictures and videos', MEDIA_BASE, True, 'box art, screenshots and the rest, fetched for your games'),
    ('saves', 'Saves', SAVES_BASE, True, 'in-game saves, shared with RetroArch'),
    ('savestates', 'Save states', SAVESTATES_BASE, True, 'RetroArch\'s save states'),
    ('bios', 'BIOS files', BIOS_BASE, False, 'for the systems that need one to play in the browser or on a phone'),
    ('inbox', 'New games', INBOX_BASE, True, 'files dropped here are added from the Add games page'),
    ('data', 'RetroManager\'s own files', DATA_DIR, True, 'settings, backups and what it remembers'),
    ('save-backups', 'Save backups', SAVE_BACKUP_BASE, True, 'copies of saves it replaces'),
]


def needed():
    """Whether the first-run steps are still to be gone through here."""
    return not DONE.is_file() and not scraper.configured and not accounts.enabled and not SAVE_PROFILES


def _folder(key, label, path, written, holds):
    path = Path(path)
    there = path.is_dir()
    return {'key': key, 'label': label, 'holds': holds, 'path': str(path), 'exists': there,
            'writable': there and os.access(path, os.W_OK), 'written': written}


def _library():
    """{systems, games}: the system folders with anything in them, and a count of their files (top level only: quick)."""
    systems = games = 0
    found = []
    try:
        for folder in sorted(Path(ROMS_BASE).iterdir()):
            if not folder.is_dir() or folder.name.startswith('.') or folder.name == 'media':
                continue
            files = _games_in(folder)
            if files:
                systems += 1
                games += files
                found.append({'name': folder.name, 'games': files, 'gamelist': (folder / 'gamelist.xml').is_file()})
    except OSError:
        pass
    return {'systems': systems, 'games': games, 'list': found}


def _games_in(folder):
    """How many files in a folder are games (top level only: quick)."""
    try:
        return sum(1 for f in folder.iterdir() if f.is_file() and not f.name.startswith('.') and f.suffix.lower() not in ('.xml', '.txt', '.cfg'))
    except OSError:
        return 0


def _count(files, most=500):
    count = 0
    for _ in files:
        count += 1
        if count >= most:
            break
    return count


def _saves():
    """{location: 'folders' | 'roms', beside_roms, in_folders, sorting: 'system' | 'core' | 'content' | 'content_core' | 'none', state_sorting: one of those or 'same'}: where saves are
    kept (Settings > Saves), and how many save files are found each way
    (counting stops at 500), to suggest which way RetroArch keeps them here."""
    def in_folders():
        for base in (SAVES_BASE, SAVESTATES_BASE):
            for path in Path(base).rglob('*'):
                if path.is_file() and is_save_file(path.name) and '.stversions' not in path.parts:
                    yield path
    try:
        beside = _count(save_finder._roms_files(Path(ROMS_BASE), save_finder.system_folders()))
    except OSError:
        beside = 0
    try:
        separate = _count(in_folders())
    except OSError:
        separate = 0
    return {'location': settings.get('save_location') or 'folders', 'beside_roms': beside, 'in_folders': separate, 'sorting': settings.get('save_sorting') or 'system',
            'state_sorting': settings.get('state_sorting') or 'same'}


@app.route("/api/setup", methods=["GET"])
def setup_state():
    """{needed, folders: [{key, label, holds, path, exists, writable, written}],
    library: {systems, games}, saves: {location, beside_roms, in_folders},
    on_host (where the library is on the machine running it, if
    docker-compose said), screenscraper (whether it's set up)}."""
    return jsonify(success=True, needed=needed(), folders=[_folder(*f) for f in FOLDERS], library=_library(), saves=_saves(),
                   on_host=os.environ.get('LIBRARY_ON_HOST') or None, screenscraper=scraper.configured)


@app.route("/api/setup/browse", methods=["GET"])
def setup_browse():
    """?root=roms|media&path=: the folders inside one of the library's folders (path is
    relative to it), for the setup page to look at what RetroManager can see:
    {root, path, parent, folders: [{name, path, games, folders}]}. Read-only, and nothing
    outside the two library folders can be asked for. Admins only."""
    from flask import request
    if not is_admin():
        return jsonify(success=False, error="Only an admin can do that."), 403
    bases = {'roms': Path(ROMS_BASE), 'media': Path(MEDIA_BASE)}
    root = request.args.get('root', 'roms')
    if root not in bases:
        return jsonify(success=False, error="Unknown folder."), 400
    base = bases[root].resolve()
    wanted = (base / request.args.get('path', '').strip('/')).resolve()
    if wanted != base and base not in wanted.parents:
        return jsonify(success=False, error="That is outside the library."), 400
    if not wanted.is_dir():
        return jsonify(success=False, error="That folder isn't there."), 404
    folders = []
    try:
        for child in sorted(wanted.iterdir(), key=lambda p: p.name.lower()):
            if child.is_dir() and not child.name.startswith('.'):
                folders.append({'name': child.name, 'path': child.relative_to(base).as_posix(), 'games': _games_in(child),
                                'folders': any(c.is_dir() and not c.name.startswith('.') for c in child.iterdir())})
    except OSError as e:
        return jsonify(success=False, error=f"Couldn't look inside: {e}"), 500
    here = wanted.relative_to(base).as_posix()
    return jsonify(success=True, root=root, path='' if here == '.' else here,
                   parent=None if wanted == base else ('' if wanted.parent == base else wanted.parent.relative_to(base).as_posix()), folders=folders)


@app.route("/api/setup/done", methods=["POST"])
def setup_done():
    """The steps have been gone through (or skipped): not shown again."""
    if not is_admin():
        return jsonify(success=False, error="Only an admin can do that."), 403
    try:
        DONE.parent.mkdir(parents=True, exist_ok=True)
        DONE.write_text(json.dumps({'done': True, 'at': int(time.time())}))
    except OSError as e:
        logger.warning(f"Couldn't note that setup is done: {e}")
        return jsonify(success=False, error=f"RetroManager can't write to its own folder ({DONE.parent}): {e}"), 500
    return jsonify(success=True)


@app.route("/api/setup/retroarch-cfg", methods=["GET"])
def setup_retroarch_files():
    """{folder: whether RetroArch's config folder is mounted (RETROARCH_PATH), files: the
    retroarch.cfg files in it, the main one first, as paths inside it}. Admins only."""
    if not is_admin():
        return jsonify(success=False, error="Only an admin can do that."), 403
    there = RETROARCH_BASE.is_dir()
    return jsonify(success=True, folder=there, files=retroarch_cfg.find_files(RETROARCH_BASE) if there else [])


@app.route("/api/setup/retroarch-cfg", methods=["POST"])
def setup_retroarch_cfg():
    """Body: {text: the contents of a retroarch.cfg, or file: one of those GET lists; apply?: true}.
    What it says about where saves are kept, as {found, save_location, save_sorting, state_sorting,
    notes}; with apply, the three Settings > Saves values are set to it. A file of the mounted
    folder, and apply, are for admins only. The file's own text is never sent back (it can hold
    passwords)."""
    body = _request_json()
    if (body.get("apply") or body.get("file")) and not is_admin():
        return jsonify(success=False, error="Only an admin can do that."), 403
    if body.get("file"):
        chosen = str(body["file"])
        text = retroarch_cfg.read_file(RETROARCH_BASE, chosen)
        if text is None:
            return jsonify(success=False, error="That file isn't there any more, or can't be read."), 404
        others = [retroarch_cfg.read_file(RETROARCH_BASE, f) or "" for f in retroarch_cfg.find_files(RETROARCH_BASE) if f != chosen]
    else:
        text, others = str(body.get("text") or "")[:retroarch_cfg.MAX_BYTES], []
    result = retroarch_cfg.suggest(text, others)
    if body.get("apply") and result["found"]:
        settings.update({key: result[key] for key in ("save_location", "save_sorting", "state_sorting")})
        apply_settings()
    return jsonify(success=True, **result)
