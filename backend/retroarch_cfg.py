"""
Reading a retroarch.cfg to say how RetroManager's save settings should be.

retroarch.cfg is lines of `key = "value"`. Only the few that decide where
saves go are looked at, and what comes back is plain sentences, not RetroArch's
own words. It's read the way RetroArch does (libretro-common's config_file.c):
the first of two lines for the same key counts, a value ends at its closing
quote (or, without quotes, at a space), and on is "true" or "1" exactly.
"""

import re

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


def _in_words(path: str) -> str:
    """A folder as RetroArch writes it, with its two shorthands said."""
    if path[:1] in (':', '~') and path[1:2] in ('', '/', '\\'):
        inside = path[2:].strip('\\/')
        home = "RetroArch's own folder" if path[0] == ':' else 'the home folder'
        return f'{inside}, in {home} ({path}),' if inside else f'{home} ({path})'
    return path


_SORTED_NOTES = {
    'content': 'They are sorted by game folder, so a game in roms/snes/Game One/ keeps its save in {place}Game One/.',
    'core': 'They are sorted by emulator (core), so a Super Nintendo save is in {place}Snes9x/ if Snes9x plays it. New ones go in the folder your other saves for the system are in.',
    'content_core': 'They are sorted by game folder and then by emulator (core): {place}Game One/Snes9x/.',
}


def suggest(text: str) -> dict:
    """{found, save_location, save_sorting, notes}: what the text says about
    where saves are kept, as the two Settings > Saves values and a list of
    plain sentences saying why (and what can't be set from here)."""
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
                         'Both are found, but RetroManager has one setting for the two: a new one it makes for a game that has none yet goes beside the game.')
    else:
        location = 'folders'
        notes.append('Your RetroArch keeps saves in folders of their own.')
    of_saves, of_states = _sorting(cfg, 'savefiles'), _sorting(cfg, 'savestates')
    sorting = of_saves or of_states
    per_system = location == 'folders' and is_known_system(_last_folder(_custom(cfg, 'savefile_directory') or _custom(cfg, 'savestate_directory')))
    if sorting is None:
        sorting = 'system'
        if location == 'folders' and not per_system:
            notes.append("The file doesn't say whether they are sorted into folders. RetroArch sorts them by emulator (core) unless told otherwise: if yours are in folders like saves/Snes9x/, choose that.")
    elif sorting == 'none' and (location == 'roms' or per_system):
        sorting = 'system'
    if per_system and sorting == 'system':
        notes.append('This file has a folder for one system, so each system has its own: saves/snes/.')
    elif sorting == 'none':
        notes.append('They are not sorted into folders. (If each of your systems has a retroarch.cfg of its own that names a folder for it, choose a folder for each system.)')
    elif sorting in _SORTED_NOTES:
        notes.append(_SORTED_NOTES[sorting].format(place="the game's folder, in " if location == 'roms' else 'saves/'))
    if of_saves and of_states and of_saves != of_states:
        notes.append('Saves and save states are sorted differently. Both are found, but RetroManager has one setting for the two, set to how the saves are: '
                     'a new save state for a game that has none yet may go in a folder RetroArch does not look in.')
    for key, label, variable in (('savefile_directory', 'Saves', 'SAVES_PATH'), ('savestate_directory', 'Save states', 'SAVESTATES_PATH'),
                                 ('system_directory', 'BIOS files', 'BIOS_PATH')):
        where = _custom(cfg, key)
        if where and not (key == 'savefile_directory' and saves_beside or key == 'savestate_directory' and states_beside):
            folder = 'the folder that one is in' if key != 'system_directory' and is_known_system(_last_folder(where)) else 'that folder'
            notes.append(f'{label} are in {_in_words(where)} on that machine. RetroManager sees folders by what is mounted in docker-compose.yml: mount {folder} as {variable}.')
    return {'found': True, 'save_location': location, 'save_sorting': sorting, 'notes': notes}
