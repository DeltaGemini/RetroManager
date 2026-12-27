"""
A game's ROM file replaced by an updated one (a fixed dump, a hack's new
version), and the version noted beside it (backend/rom_versions.py).

The new file takes the old one's name, so saves, save states and pictures (all
named after it) keep working; if it's a different kind of file (.zip for .nds)
it keeps the old name with its own extension, and the gamelist follows. The old
file is kept in DATA_PATH/replaced-roms/<date-time>/<system>/ (Tools > Storage).

/api/systems/<system>/rom-version   GET ?rom=: the version noted; PUT {rom, version}: note it
/api/systems/<system>/replace-rom   POST {rom, upload (an /api/uploads id), version?}
/api/systems/<system>/patch-rom     POST {rom, upload (an IPS, UPS, BPS or xdelta patch), as: replace | new, name?, version?, track?}

A .cue disc game takes a patch on one of its track files (track: its name, as /rom-files lists it;
the first, the data track, when none is given): in place (the old track kept, as a replaced ROM),
or as a new disc game, the whole disc copied under the new name with the patched track and a .cue
naming the new files.
"""

import hashlib
import os
import re
import shutil
import time
import zlib
from pathlib import Path

from flask import jsonify, request

from backend.core import (
    _game_moved_hooks, _hasheous_lookup, _invalidate_caches, _ra_identify, _request_json, _system_path_or_none, app, DATA_DIR,
    game_moved, gamelist_mgr, logger, ra_game_ids, ra_scraper, ROMS_BASE,
)
from backend.systems import retroachievements_console_id
from backend.importer import safe_name
from backend.models import Game
from backend.rom_patch import PatchError, apply_patch
from backend.media_index import strip_dot_slash
from backend.rom_versions import RomVersions
from backend.routes.importing import importer

REPLACED_ROMS = Path(DATA_DIR) / 'replaced-roms'
rom_versions = RomVersions(DATA_DIR)
_game_moved_hooks.append(rom_versions.game_moved)
# A game made of several files: replacing one here would leave the others behind
_SEVERAL_FILES = {'.cue', '.m3u', '.gdi', '.ccd', '.toc', '.mds'}


def _rom(system_name, rom):
    system_path = _system_path_or_none(system_name)
    rom = strip_dot_slash(rom)
    if not system_path or not rom:
        return None, None
    path = (system_path / rom).resolve()
    if not str(path).startswith(str(system_path.resolve()) + '/') or not path.is_file():
        return None, None
    return path, rom


@app.route("/api/systems/<system_name>/rom-version", methods=["GET"])
def get_rom_version(system_name):
    """?rom=: {version, at, history: [{version, file, at}]} (empty when none is noted)."""
    path, rom = _rom(system_name, request.args.get("rom"))
    if not path:
        return jsonify(success=False, error="Unknown system or ROM"), 404
    return jsonify(success=True, **rom_versions.get(f"{system_name}/{rom}"))


@app.route("/api/systems/<system_name>/rom-version", methods=["PUT"])
def set_rom_version(system_name):
    data = _request_json()
    path, rom = _rom(system_name, data.get("rom"))
    if not path:
        return jsonify(success=False, error="Unknown system or ROM"), 404
    rom_versions.set_version(f"{system_name}/{rom}", data.get("version"))
    return jsonify(success=True, **rom_versions.get(f"{system_name}/{rom}"))


# --- RetroAchievements: whether the new file still earns achievements ---
# RetroAchievements knows a game by its ROM's checksum, so a file replaced or patched may not be
# the game it was to it any more (or, a known hack's, may be one it lists).

def _ra_game(system_name, path):
    """{id, title, achievements} of the game RetroAchievements knows this file as, else None."""
    game = _ra_identify(system_name, path, _hasheous_lookup(system_name, path))
    return {'id': game['id'], 'title': game.get('title') or '', 'achievements': game.get('achievements') or 0} if game else None


def _ra_checked(system_name):
    return ra_scraper.configured and bool(retroachievements_console_id(system_name))


def _achievements(system_name, before, rom):
    """{before, now}: the game RetroAchievements knew the old file as, and knows the new one as
    (noted for the game's Achievements section); None where it isn't asked (no key, no console)."""
    if not _ra_checked(system_name):
        return None
    path = Path(ROMS_BASE) / system_name / rom
    now = _ra_game(system_name, path)
    ra_game_ids.put(f"{system_name}/{rom}", path, now['id'] if now else None)
    return {'before': before, 'now': now}


@app.route("/api/systems/<system_name>/replace-rom", methods=["POST"])
def replace_rom(system_name):
    data = _request_json()
    path, rom = _rom(system_name, data.get("rom"))
    if not path:
        return jsonify(success=False, error="Unknown system or ROM"), 404
    if path.suffix.lower() in _SEVERAL_FILES:
        return jsonify(success=False, error="This game is several files (a disc and its tracks): replace them in the ROMs folder instead"), 400
    upload = importer.resolve(f"upload:{data.get('upload') or ''}")
    if not upload:
        return jsonify(success=False, error="The new file hasn't finished uploading"), 400
    new_ext = Path(upload['name']).suffix.lower() or path.suffix
    if new_ext in _SEVERAL_FILES:
        importer.discard_upload(data.get('upload'))
        return jsonify(success=False, error="That's a disc list: it needs its track files too, so add it on the Add games page"), 400
    before = _ra_game(system_name, path) if _ra_checked(system_name) else None
    result, status = _swap(system_name, rom, path, Path(upload['path']), new_ext, upload['name'], data.get("version"))
    # (the uploaded file goes once it's in place, or refused; kept only when the server failed
    # partway, so a large ROM needn't be uploaded again to try once more)
    if result.get('success') or status < 500:
        importer.discard_upload(data.get('upload'))
    if result.get('success'):
        result['achievements'] = _achievements(system_name, before, result['rom'])
    return jsonify(**result), status


def _swap(system_name, rom, path, new_file, new_ext, what, version, patch=None, game=None):
    """Put new_file in place of the game's ROM, under its name (its own extension if it's another
    kind of file), the old one kept in replaced-roms/: ({success, rom, kept, version...}, HTTP status).
    game: the game the file is a part of (a disc's .cue, for a track), whose version record it is."""
    # The old name, so its saves, states and pictures still go with it
    target = path.with_suffix(path.suffix if new_ext == path.suffix.lower() else new_ext)
    new_rom = str(Path(rom).with_suffix(target.suffix)) if target != path else rom
    if target != path and target.exists():
        return {'success': False, 'error': f"There's already a {target.name} beside it"}, 409

    kept = REPLACED_ROMS / time.strftime('%Y%m%d-%H%M%S') / system_name / rom
    try:
        kept.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(str(path), str(kept))
    except OSError as e:
        logger.exception("Couldn't set the old ROM aside")
        return {'success': False, 'error': f"The old file couldn't be set aside, so nothing was changed ({e})"}, 500
    try:
        part = target.with_name(f".{target.name}.part")
        shutil.move(str(new_file), str(part))
        part.replace(target)
    except OSError as e:
        logger.exception("Couldn't put the new ROM in place")
        try:
            shutil.move(str(kept), str(path))   # the old one back
        except OSError:
            logger.exception("Couldn't put the old ROM back either")
        return {'success': False, 'error': f"The new file couldn't be put in place; the old one is back ({e})"}, 500

    kept_rel = str(kept.relative_to(DATA_DIR))
    # (before the move below, whose hooks would otherwise carry the old record over first)
    if game:
        rom_versions.replaced(f"{system_name}/{game}", f"{system_name}/{game}", kept_rel, version, patch=patch)
        logger.info(f"Replaced {system_name}/{rom}, a track of {game}, with {what}; the old one is in {kept_rel}")
        return {'success': True, 'rom': game, 'kept': kept_rel, **rom_versions.get(f"{system_name}/{game}")}, 200
    rom_versions.replaced(f"{system_name}/{rom}", f"{system_name}/{new_rom}", kept_rel, version, patch=patch)
    if new_rom != rom:
        try:
            gamelist_mgr.relink_paths(system_name, ROMS_BASE, {rom: new_rom})
        except Exception:
            logger.exception("Couldn't point the gamelist at the new file")
        game_moved(system_name, rom, new_rom)
    logger.info(f"Replaced {system_name}/{rom} with {what} (as {target.name}); the old one is in {kept_rel}")
    return {'success': True, 'rom': new_rom, 'kept': kept_rel, **rom_versions.get(f"{system_name}/{new_rom}")}, 200


# The largest patch taken (a translation of a big disc can be tens of MB)
PATCH_LIMIT = 256 * 1024 * 1024
# The largest ROM (or disc track) patched: it's read whole, so a CD's (up to 900 MB) and not a DVD's
PATCH_ROM_LIMIT = 1024 * 1024 * 1024
_CUE_FILE = re.compile(r'^(\s*FILE\s+)(?:"[^"]+"|\S+)', re.IGNORECASE | re.MULTILINE)


@app.route("/api/systems/<system_name>/patch-rom", methods=["POST"])
def patch_rom(system_name):
    data = _request_json()
    try:
        return _patch_rom(system_name, data)
    finally:
        # The uploaded patch is no use once it's been tried, applied or refused (only its name is kept,
        # in the game's version record): it doesn't wait among the Add games page's uploads
        if importer.resolve(f"upload:{data.get('upload') or ''}"):
            importer.discard_upload(data.get('upload'))


def _patch_rom(system_name, data):
    """Body: {rom, upload (the patch, an /api/uploads id), as: "replace" | "new", name? (the new
    game's, for "new"), version?, track? (a .cue disc's: the track file patched)}. The patch applied
    to the game's ROM: in its place (as Replace, the old one kept), or as a new game beside it.
    -> {success, rom, notes, crc32, sha1 (the patched file's), track (a disc's), ...}"""
    path, rom = _rom(system_name, data.get("rom"))
    if not path:
        return jsonify(success=False, error="Unknown system or ROM"), 404
    tracks, patched_file = None, path
    if path.suffix.lower() == '.cue':
        from backend.routes.play import _disc_files
        tracks = [f for f in _disc_files(system_name, rom) if f.suffix.lower() != '.cue']
        if not tracks:
            return jsonify(success=False, error="This disc's track files aren't there"), 400
        root = _system_path_or_none(system_name).resolve()
        # (a .cue can name any path: only files inside the system's folder are patched)
        tracks = [f for f in tracks if f.resolve().is_relative_to(root)]
        patched_file = next((f for f in tracks if f.name == (data.get("track") or (tracks[0].name if tracks else None))), None)
        if not patched_file:
            return jsonify(success=False, error="That isn't one of this disc's track files"), 400
    elif path.suffix.lower() in _SEVERAL_FILES or path.suffix.lower() in ('.zip', '.7z'):
        return jsonify(success=False, error="A patch goes on a ROM, or a .cue disc's track: this game is a list of discs, "
                                            "a disc of another kind or an archive"), 400
    upload = importer.resolve(f"upload:{data.get('upload') or ''}")
    if not upload:
        return jsonify(success=False, error="The patch hasn't finished uploading"), 400
    if upload['size'] > PATCH_LIMIT or patched_file.stat().st_size > PATCH_ROM_LIMIT:
        return jsonify(success=False, error="Too large to patch here"), 400
    try:
        original = patched_file.read_bytes()
        patched, notes = apply_patch(original, Path(upload['path']).read_bytes())
        if patched == original:
            # (an IPS patch writes bytes as they are, so one may write what's there already)
            raise PatchError("The patch changes nothing in this ROM: the patched file would be the same as it")
    except PatchError as e:
        return jsonify(success=False, error=str(e)), 400
    except OSError as e:
        return jsonify(success=False, error=f"The ROM or the patch couldn't be read ({e})"), 500
    patch_name = upload['name']
    before = _ra_game(system_name, path) if _ra_checked(system_name) else None
    sums = {'crc32': f"{zlib.crc32(patched) & 0xFFFFFFFF:08x}", 'sha1': hashlib.sha1(patched).hexdigest()}
    if tracks:
        sums['track'] = patched_file.name
    version = data.get("version")

    if data.get("as") == "new":
        name = safe_name((data.get("name") or Path(patch_name).stem).strip())
        if not name:
            return jsonify(success=False, error="The new game needs a name"), 400
        target = path.with_name(name + path.suffix)
        if target.exists():
            return jsonify(success=False, error=f"There's already a {target.name}: choose another name"), 409
        new_rom = str(Path(rom).with_name(target.name))
        try:
            if tracks:
                conflict = _new_disc(path, tracks, patched_file, patched, name)
                if conflict:
                    return jsonify(success=False, error=f"There's already a {conflict}: choose another name"), 409
            else:
                part = target.with_name(f".{target.name}.part")
                part.write_bytes(patched)
                part.replace(target)
        except OSError as e:
            return jsonify(success=False, error=f"The patched game couldn't be written ({e})"), 500
        try:
            gamelist_mgr.save_game(system_name, Game(path=f"./{new_rom}", name=name), ROMS_BASE)
        except Exception:
            logger.exception("Couldn't add the patched game to the gamelist")
        rom_versions.set_version(f"{system_name}/{new_rom}", version, patched_from={'rom': rom, 'patch': patch_name})
        _invalidate_caches()
        logger.info(f"Patched {system_name}/{rom} with {patch_name} as a new game, {target.name}")
        return jsonify(success=True, rom=new_rom, notes=notes, achievements=_achievements(system_name, before, new_rom),
                       **sums, **rom_versions.get(f"{system_name}/{new_rom}"))

    try:
        tmp = REPLACED_ROMS / f".patched-{os.getpid()}-{time.time_ns()}"
        tmp.parent.mkdir(parents=True, exist_ok=True)
        tmp.write_bytes(patched)
    except OSError as e:
        return jsonify(success=False, error=f"The patched ROM couldn't be written ({e})"), 500
    if tracks:
        track_rom = patched_file.relative_to(_system_path_or_none(system_name)).as_posix()
        result, status = _swap(system_name, track_rom, patched_file, tmp, patched_file.suffix.lower(),
                               f"itself patched with {patch_name}", version, patch=patch_name, game=rom)
    else:
        result, status = _swap(system_name, rom, path, tmp, path.suffix.lower(), f"itself patched with {patch_name}", version, patch=patch_name)
    if result.get('success'):
        _invalidate_caches()
        result['achievements'] = _achievements(system_name, before, result['rom'])
    else:
        tmp.unlink(missing_ok=True)
    return jsonify(**result, notes=notes, **sums), status


def _new_disc(cue, tracks, patched_file, patched, name):
    """A copy of the disc beside it, named `name`: its tracks (the patched one with `patched`) and a .cue
    naming them. None once it's there, else the name of a file already there (nothing written)."""
    stem = cue.stem
    def renamed(track, number):
        if len(tracks) == 1:
            return name + track.suffix
        if track.name.lower().startswith(stem.lower()):     # "Game (Track 2).bin": "New Name (Track 2).bin"
            return name + track.name[len(stem):]
        return f"{name} (Track {number:02d}){track.suffix}"
    names = {t: renamed(t, i) for i, t in enumerate(tracks, 1)}
    if len({n.lower() for n in names.values()}) < len(tracks):
        names = {t: f"{name} (Track {i:02d}){t.suffix}" for i, t in enumerate(tracks, 1)}
    new_cue = cue.with_name(name + cue.suffix)
    for f in [new_cue] + [cue.with_name(n) for n in names.values()]:
        if f.exists():
            return f.name
    by_name = {t.name.lower(): n for t, n in names.items()}
    def refile(m):
        named = m.group(0)[len(m.group(1)):].strip('"').replace('\\', '/').rsplit('/', 1)[-1]
        return f'{m.group(1)}"{by_name[named.lower()]}"' if named.lower() in by_name else m.group(0)
    sheet = _CUE_FILE.sub(refile, cue.read_bytes().decode('utf-8', 'surrogateescape'))
    written = []
    try:
        for t, n in names.items():
            part = cue.with_name(f".{n}.part")
            written.append(part)
            if t == patched_file:
                part.write_bytes(patched)
            else:
                shutil.copyfile(t, part)
        part = cue.with_name(f".{new_cue.name}.part")
        written.append(part)
        part.write_bytes(sheet.encode('utf-8', 'surrogateescape'))
        # (the tracks first, the .cue last: until it's there, there's no new game to find)
        for t, n in names.items():
            cue.with_name(f".{n}.part").replace(cue.with_name(n))
            written.append(cue.with_name(n))
        part.replace(new_cue)
    except OSError:
        for f in written:
            f.unlink(missing_ok=True)
        raise
    return None
