"""
Reading a retroarch.cfg to say how RetroManager's save settings should be.

retroarch.cfg is lines of `key = "value"`. Only the few that decide where
saves go are looked at, and what comes back is plain sentences, not RetroArch's
own words. It's read the way RetroArch does (libretro-common's config_file.c):
the first of two lines for the same key counts, a value ends at its closing
quote (or, without quotes, at a space), and on is "true" or "1" exactly.
"""

import os
import re
from pathlib import Path

from backend.systems import is_known_system

_FLAGS = (
    'savefiles_in_content_dir', 'savestates_in_content_dir',
    'sort_savefiles_enable', 'sort_savestates_enable',
    'sort_savefiles_by_content_enable', 'sort_savestates_by_content_enable',
)
_FOLDERS = ('savefile_directory', 'savestate_directory', 'system_directory')
_LINE_RE = re.compile(r'^\s*([^\s=#"]+)\s*=\s*(?:"([^"]*)"?|([^\s"#]*))')


def parse(text: str) -> dict:
    """The keys above from the text of a retroarch.cfg, as written."""
    found = {}
    for line in (text or '').lstrip('\ufeff').splitlines():
        m = _LINE_RE.match(line)
        if m and m.group(1) in _FLAGS + _FOLDERS:
            found.setdefault(m.group(1), m.group(2) if m.group(2) is not None else m.group(3))
    return found


# A retroarch.cfg is around 150 KB; and how much of a folder is looked through for one
MAX_BYTES = 1_000_000
MAX_DEPTH, MAX_FOLDERS, MAX_FILES = 5, 2000, 60


def find_files(base: Path) -> list:
    """The retroarch.cfg files in a folder that say anything about saves, as paths inside it: the
    main one first (the least deep; RetroPie's all/ before those of single systems). Hidden folders
    are looked in (.config/retroarch), links that lead out of the folder aren't followed."""
    base = Path(base)
    level, looked, found = [base], 0, []
    for _ in range(MAX_DEPTH):
        below = []
        for folder in level:
            looked += 1
            if looked > MAX_FOLDERS or len(found) >= MAX_FILES:
                below = []
                break
            try:
                entries = sorted(os.scandir(folder), key=lambda e: e.name)
            except OSError:
                continue
            for entry in entries:
                if entry.is_dir(follow_symlinks=False):
                    below.append(Path(entry.path))
                elif entry.name.lower() == 'retroarch.cfg' and parse(read_file(base, Path(entry.path).relative_to(base).as_posix()) or ''):
                    found.append(Path(entry.path).relative_to(base))
        level = below
    return [f.as_posix() for f in sorted(found, key=lambda f: (is_known_system(f.parent.name), len(f.parts), f.parent.name != 'all', f.as_posix()))]


def read_file(base: Path, rel: str):
    """The text of a retroarch.cfg inside a folder; None if it isn't one, or isn't in there."""
    try:
        path = (Path(base) / rel).resolve()
    except (OSError, ValueError, RuntimeError):   # (not a path at all, or links in a circle)
        return None
    if Path(rel).name.lower() != 'retroarch.cfg' or not path.is_relative_to(Path(base).resolve()):
        return None
    try:
        with open(path, 'rb') as f:
            return f.read(MAX_BYTES).decode('utf-8', 'replace')
    except OSError:
        return None


def _flag(cfg: dict, key: str):
    """Whether a switch is on; None if the file doesn't say."""
    return {'true': True, '1': True, 'false': False, '0': False}.get(cfg.get(key))


def _sorting(cfg: dict, kind: str):
    """The Settings > Saves value for how "savefiles" or "savestates" are sorted into
    folders; None if the file doesn't say."""
    content, core = _flag(cfg, f'sort_{kind}_by_content_enable'), _flag(cfg, f'sort_{kind}_enable')
    if content is None and core is None:
        return None
    return ('content_core' if core else 'content') if content else ('core' if core else 'none')


def _custom(cfg: dict, key: str) -> str:
    value = cfg.get(key, '')
    return '' if value in ('', 'default') else value


def _last_folder(path: str) -> str:
    return re.split(r'[\\/]', path.rstrip('\\/'))[-1]


def _one_system(cfg: dict, key: str) -> bool:
    """Whether the folder given is one system's (".../saves/snes"): a retroarch.cfg for that system alone."""
    return is_known_system(_last_folder(_custom(cfg, key)))


def _in_words(path: str) -> str:
    """A folder as RetroArch writes it, with its two shorthands said."""
    if path[:1] in (':', '~') and path[1:2] in ('', '/', '\\'):
        inside = path[2:].strip('\\/')
        home = "RetroArch's own folder" if path[0] == ':' else 'the home folder'
        return f'{inside}, in {home} ({path}),' if inside else f'{home} ({path})'
    return path


# What each kind of sorting means, said of saves, save states or both ({who}), with an example in {place}
_SORTED_NOTES = {
    'content': '{who} are sorted by game folder, so a game in roms/snes/Game One/ keeps its own in {place}Game One/.',
    'core': "{who} are sorted by emulator (core), so a Super Nintendo game's are in {place}Snes9x/ if Snes9x plays it. New ones go in the folder your others for the system are in.",
    'content_core': '{who} are sorted by game folder and then by emulator (core): {place}Game One/Snes9x/.',
    'system': '{who} have a folder for each system, named in that system\'s own retroarch.cfg: {place}snes/.',
    'none': '{who} are not sorted into folders. (If each of your systems has a retroarch.cfg of its own that names a folder for it, choose a folder for each system.)',
}


def suggest(text: str, others=()) -> dict:
    """{found, save_location, save_sorting, state_sorting, notes}: what the text says
    about where saves are kept, as the three Settings > Saves values and a list of
    plain sentences saying why (and what can't be set from here). `others`: the texts of
    the other retroarch.cfg files there, which on RetroPie can name a folder for each system."""
    cfg = parse(text)
    if not cfg:
        return {'found': False, 'notes': ["That doesn't look like a retroarch.cfg: none of the lines about saves are in it."]}
    notes = []
    saves_beside, states_beside = bool(_flag(cfg, 'savefiles_in_content_dir')), bool(_flag(cfg, 'savestates_in_content_dir'))
    if saves_beside or states_beside:
        location = 'roms'
        notes.append('Your RetroArch keeps saves beside the games, so they are shared by everyone.')
        if saves_beside != states_beside:
            notes.append(f'Only the {"saves" if saves_beside else "save states"} are beside the games; the {"save states" if saves_beside else "saves"} are in their own folder. '
                         'Both are found, but RetroManager has one setting for the two places: a new one it makes for a game that has none yet goes beside the game.')
    else:
        location = 'folders'
        notes.append('Your RetroArch keeps saves in folders of their own.')
    sorting, state_sorting = _sorting(cfg, 'savefiles'), _sorting(cfg, 'savestates')
    cfgs = [cfg, *map(parse, others)]
    saves_by_system, states_by_system = (any(_one_system(c, key) for c in cfgs) for key in ('savefile_directory', 'savestate_directory'))
    if sorting is None and state_sorting is None and location == 'folders' and not (saves_by_system or states_by_system):
        notes.append("The file doesn't say whether they are sorted into folders. RetroArch sorts them by emulator (core) unless told otherwise: if yours are in folders like saves/Snes9x/, choose that.")
    else:
        if location == 'roms':   # (loose beside the games is "system": no folders)
            sorting, state_sorting = ('system' if s == 'none' else s for s in (sorting, state_sorting))
        else:                    # (a file for one system names its folder: that does the sorting)
            sorting = 'system' if sorting in (None, 'none') and saves_by_system else sorting
            state_sorting = 'system' if state_sorting in (None, 'none') and states_by_system else state_sorting
        sorting = sorting or state_sorting   # (said of one only: both)
        state_sorting = state_sorting or sorting
        said = [('Saves and save states', 'saves/', sorting)] if sorting == state_sorting else [('Saves', 'saves/', sorting), ('Save states', 'savestates/', state_sorting)]
        for who, place, kind in said:
            if location == 'roms':
                place = "the game's folder, in "
            if kind and not (location == 'roms' and kind == 'system'):
                notes.append(_SORTED_NOTES[kind].format(who=who, place=place))
            elif kind and len(said) > 1:
                notes.append(f"{who} are not sorted into folders there.")
    for key, label, variable in (('savefile_directory', 'Saves', 'SAVES_PATH'), ('savestate_directory', 'Save states', 'SAVESTATES_PATH'),
                                 ('system_directory', 'BIOS files', 'BIOS_PATH')):
        where = _custom(cfg, key)
        if where and not (key == 'savefile_directory' and saves_beside or key == 'savestate_directory' and states_beside):
            folder = 'the folder that one is in' if key != 'system_directory' and is_known_system(_last_folder(where)) else 'that folder'
            notes.append(f'{label} are in {_in_words(where)} on that machine. RetroManager sees folders by what is mounted in docker-compose.yml: mount {folder} as {variable}.')
    return {'found': True, 'save_location': location, 'save_sorting': sorting or 'system', 'state_sorting': state_sorting or 'same', 'notes': notes}
