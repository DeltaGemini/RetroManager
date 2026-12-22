"""
Find a game's in-game saves and save states.

Layout on the NAS (RetroArch-style names: the ROM file name plus a suffix):
    saves/<system>/<rom>.srm                    shared (not per person)
    savestates/<person>/<system>/<rom>.state3   per person
    savestates/<person>/<system>/<rom>.state.auto(.png)
Emulator-named folders (e.g. mGBA/, Nestopia/) and loose files in a person's
folder are searched too. Anything else in these folders is ignored.

Or, where RetroArch keeps them beside the games (RetroPie's way, and its
"write saves to the content directory"): roms/<system>/<rom>.srm and
roms/<system>/<rom>.state3, the "roms" root, which is everyone's (people's
own saves need the folders above).

RetroArch can also sort either place into folders: by the folder the game is
in ("sort by content directory"), by emulator ("sort by core", which is on
unless turned off), or both, in that order: saves/<game folder>/<core>/<rom>.srm.
With neither, saves lie loose in saves/. All of these are looked in. A folder
of another system's emulator, or of a game of the same name on another system,
isn't this game's.
"""

import os
import re
import unicodedata
from datetime import datetime, timezone
from pathlib import Path
from typing import Dict, List, Optional

from backend.media_index import title_key
from backend.systems import core_folder_plays, same_system

# In-game (battery / memory card) save extensions -> label
SAVE_EXTENSIONS = {
    '.srm': 'In-game save',
    '.sav': 'In-game save',
    '.dsv': 'In-game save',
    '.esv': 'In-game save',
    '.eep': 'In-game save',
    '.fla': 'In-game save',
    '.sra': 'In-game save',
    '.mpk': 'Controller pak',
    '.mcr': 'Memory card',
    '.rtc': 'Real-time clock',
}

# "<base>[.sync-conflict-…](.srm|.state|.state3|.state.auto|.auto)[.png]"
_NAME_RE = re.compile(
    r'^(?P<base>.+?)'
    r'(?P<conflict>\.sync-conflict-[^.]+)?'
    r'(?P<kind>\.state(?P<slot>\d+)?(?P<auto>\.auto)?|\.auto|' + '|'.join(re.escape(e) for e in SAVE_EXTENSIONS) + r')'
    r'(?P<png>\.png)?$',
    re.IGNORECASE,
)

SHARED = 'shared'


def _never_written(path: Path, size: int) -> bool:
    """Whether a battery save is nothing but empty cells: the file an emulator
    makes for a game that was never saved in (played with save states only, say)."""
    if size > 8 * 1024 * 1024:
        return False
    try:
        return not path.read_bytes().strip(b'\x00').strip(b'\xff')
    except OSError:
        return False


def same_name(text: str) -> str:
    """A file name as it's compared: whatever its capitals, and however its
    accents are written (a Mac writes the letter and its accent apart)."""
    return unicodedata.normalize('NFC', text).lower()


def is_save_file(name: str) -> bool:
    """An in-game save, a save state, or a state's screenshot (by file name)."""
    return _NAME_RE.match(name) is not None


def _parse(name: str) -> Optional[dict]:
    m = _NAME_RE.match(name)
    if not m:
        return None
    kind_text = m.group('kind').lower()
    if kind_text.startswith('.state') or kind_text == '.auto':
        if m.group('auto') or kind_text == '.auto':
            kind, label, slot = 'auto', 'Auto save state', None
        else:
            slot = int(m.group('slot')) if m.group('slot') else 0
            kind, label = 'state', f'Save state, slot {slot}'
    else:
        kind, label, slot = 'save', SAVE_EXTENSIONS[kind_text], None
    return {
        'base': m.group('base'),
        'kind': kind,
        'label': label,
        'slot': slot,
        'conflict': bool(m.group('conflict')),
        'is_screenshot': bool(m.group('png')),
    }


class SaveFinder:
    def __init__(self, roots: Dict[str, str], profiles: List[str], system_folders, roms_root=None, beside_roms=None):
        """roots: {'saves': path, 'savestates': path}; profiles: person folder names;
        system_folders: callable returning the set of ROM system folder names.
        roms_root and beside_roms (a callable): the ROM folder, looked in as the
        "roms" root while beside_roms() says saves are kept beside the games."""
        self._roots = {name: Path(path) for name, path in roots.items() if path}
        self.profiles = profiles
        self.system_folders = system_folders
        self.roms_root = Path(roms_root) if roms_root else None
        self.beside_roms = beside_roms or (lambda: False)

    @property
    def roots(self) -> Dict[str, Path]:
        if self.roms_root and self.beside_roms():
            return {**self._roots, 'roms': self.roms_root}
        return self._roots

    def available(self) -> Dict[str, bool]:
        return {name: root.is_dir() for name, root in self.roots.items()}

    # How far below a person's (or the shared) folder a save may sit: saves/<core>/<game folder>/<rom>.srm
    # is two folders down, so this leaves room for odd layouts.
    MAX_DEPTH = 4

    def _search_dirs(self, owner: Path, system: str, game_folder: str, is_person: bool):
        """Folders under one owner (a person, or the shared root) that can hold this system's saves:
        its own folder, the owner's folder itself (saves that aren't sorted), and every folder below
        that isn't another system's: emulator-named ones (mGBA/, "sort by core"), a game's own folder
        ("sort by content directory"), and those inside each other, down to MAX_DEPTH."""
        systems = self.system_folders()
        own, found = [], []

        def walk(folder: Path, depth: int, into: list):
            try:
                children = sorted(c for c in folder.iterdir() if c.is_dir())
            except OSError:
                return
            for child in children:
                name = child.name
                if name.startswith('.') or name == 'Browser':
                    continue
                goes_to = into
                if depth == 1:
                    if not is_person and (name in self.profiles or name == 'users'):
                        continue
                    if name.lower() == system.lower():
                        goes_to = own
                    elif same_name(name) != same_name(game_folder) and self._another_system(name, system, systems):
                        continue
                goes_to.append(child)
                if depth < self.MAX_DEPTH:
                    walk(child, depth + 1, goes_to)

        walk(owner, 1, found)
        return own + found + [owner]

    @staticmethod
    def _another_system(folder: str, system: str, systems) -> bool:
        """Whether a folder is named after a system of the library that isn't this one,
        however it's written ("SNES", "Super Nintendo")."""
        if folder not in systems and core_folder_plays(folder, system):
            return False   # ("MAME" is an emulator's name too)
        return not same_system(folder, system) and any(same_system(folder, s) for s in systems)

    def _beside_dirs(self, system: str, rom_path: str):
        """The folder a game is in, and those RetroArch's sorting makes inside it for the saves:
        <the folder's own name>/, <core>/, or a <core>/ in the first."""
        home = self.roms_root / system / Path(rom_path).parent

        def cores(folder):
            try:
                return sorted(c for c in folder.iterdir() if c.is_dir() and core_folder_plays(c.name, system))
            except OSError:
                return []
        again = home / home.name
        return [home, *cores(home), again, *cores(again)]

    def may_hold(self, folders, system: str, rom_path: str) -> bool:
        """Whether a save in these folders (the ones between saves/ and the file) can be this
        game's, going by what they're named: not in one of an emulator for other systems, nor in one
        that has a game of the same name in it on another system (sorted by game folder)."""
        rom = Path(rom_path.replace('\\', '/'))
        near = {same_name(rom.parent.name), same_name(system)}
        if folders and same_name(folders[0]) == same_name(system):
            return True
        for folder in folders:
            if same_name(folder) in near or same_system(folder, system):
                continue
            plays = core_folder_plays(folder, system)
            if plays is False or (plays is None and self._has_game_elsewhere(folder, system, rom.stem)):
                return False
        return True

    def _has_game_elsewhere(self, folder: str, system: str, stem: str) -> bool:
        if not self.roms_root:
            return False
        for other in self.system_folders():
            if other == system:
                continue
            try:
                if any(same_name(f.stem) == same_name(stem) and not is_save_file(f.name) for f in (self.roms_root / other / folder).iterdir()):
                    return True
            except OSError:
                continue
        return False

    def find(self, system: str, rom_path: str) -> List[dict]:
        rom_path = rom_path.replace('\\', '/')
        rom_stem, game_folder = Path(rom_path).stem, Path(rom_path).parent.name
        stem_lower, stem_key = same_name(rom_stem), title_key(rom_stem)
        results = {}

        for root_name, root in self.roots.items():
            if not root.is_dir():
                continue
            owners = [(SHARED, root, False)]
            if root_name != 'roms':
                owners += [(p, root / p, True) for p in self.profiles if (root / p).is_dir()]
            for owner_name, owner_dir, is_person in owners:
                # (beside the games: the folder the game itself is in)
                folders = (self._beside_dirs(system, rom_path) if root_name == 'roms'
                           else self._search_dirs(owner_dir, system, game_folder, is_person))
                for folder in folders:
                    try:
                        files = [f for f in folder.iterdir() if f.is_file()]
                    except OSError:
                        continue
                    fits = None   # (whether this folder can be the game's: only worked out if a name matches)
                    for f in files:
                        info = _parse(f.name)
                        if not info:
                            continue
                        base = info['base']
                        if same_name(base) != stem_lower and (not stem_key or title_key(base) != stem_key):
                            continue
                        if fits is None:
                            fits = root_name == 'roms' or self.may_hold(folder.relative_to(owner_dir).parts, system, rom_path)
                        if not fits:
                            break
                        rel = f.relative_to(root).as_posix()
                        # A state's .png screenshot attaches to the state itself
                        key = (root_name, rel[:-4] if info['is_screenshot'] else rel)
                        entry = results.setdefault(key, {})
                        if info['is_screenshot']:
                            entry['screenshot'] = rel
                            continue
                        stat = f.stat()
                        entry.update({
                            'root': root_name,
                            'profile': owner_name,
                            'path': rel,
                            'file': f.name,
                            'folder': folder.name if folder != owner_dir else '',
                            'kind': info['kind'],
                            'label': info['label'],
                            'slot': info['slot'],
                            'conflict': info['conflict'],
                            'size': stat.st_size,
                            'modified': datetime.fromtimestamp(stat.st_mtime, tz=timezone.utc).isoformat(),
                            'exact_name': same_name(base) == stem_lower,
                            'empty': info['kind'] == 'save' and _never_written(f, stat.st_size),
                        })

        # Drop screenshots whose state file wasn't found
        found = [e for e in results.values() if 'path' in e]
        for e in found:
            e.setdefault('screenshot', None)
        found.sort(key=lambda e: e['modified'], reverse=True)
        return found

    def screenshot_path(self, root_name: str, rel: str) -> Optional[Path]:
        """Resolve a state screenshot for serving; None unless it's a .png inside that root."""
        root = self.roots.get(root_name)
        if not root or not rel.lower().endswith('.png'):
            return None
        path = (root / rel).resolve()
        if not str(path).startswith(str(root.resolve()) + '/') or not path.is_file():
            return None
        return path

    # ------------------------------------------------------------------
    # Whole library: play history, sync conflicts, backups
    # ------------------------------------------------------------------

    def scan_all(self) -> List[dict]:
        """Every save and state file (screenshots attached), with who it belongs to
        and which system folder it's in (None for emulator-named or loose files)."""
        systems = self.system_folders()
        spelling = {s.lower(): s for s in systems}   # ("SNES" in saves/ is "snes" in roms/)
        records = {}
        for root_name, root in self.roots.items():
            if not root.is_dir():
                continue
            for f in (self._roms_files(root, systems) if root_name == 'roms' else root.rglob('*')):
                if not f.is_file():
                    continue
                info = _parse(f.name)
                if not info:
                    continue
                rel_parts = f.relative_to(root).parts
                if rel_parts[0] == 'users' or '.stversions' in rel_parts:
                    continue  # Syncthing's archive of old versions isn't live saves
                if rel_parts[0] in self.profiles and root_name != 'roms':
                    profile, inner = rel_parts[0], rel_parts[1:]
                else:
                    profile, inner = SHARED, rel_parts
                folder = inner[0] if len(inner) > 1 else ''
                rel = f.relative_to(root).as_posix()
                key = (root_name, rel[:-4] if info['is_screenshot'] else rel)
                entry = records.setdefault(key, {})
                if info['is_screenshot']:
                    entry['screenshot'] = rel
                    continue
                stat = f.stat()
                entry.update({
                    'root': root_name, 'profile': profile, 'path': rel, 'file': f.name,
                    'folder': folder, 'system': folder if folder in systems else spelling.get(folder.lower()),
                    'folders': inner[:-1],
                    'base': info['base'], 'kind': info['kind'], 'label': info['label'],
                    'slot': info['slot'], 'conflict': info['conflict'], 'size': stat.st_size,
                    'mtime': stat.st_mtime,
                    'modified': datetime.fromtimestamp(stat.st_mtime, tz=timezone.utc).isoformat(),
                })
        found = [e for e in records.values() if 'path' in e]
        for e in found:
            e.setdefault('screenshot', None)
        return found

    @staticmethod
    def _roms_files(root: Path, systems):
        """The files in the system folders of the ROM folder (not its media/ or
        any hidden folder), for the saves among them."""
        for system in sorted(systems):
            for dirpath, dirnames, filenames in os.walk(root / system):
                dirnames[:] = [d for d in dirnames if not d.startswith('.') and d != 'media']
                for name in filenames:
                    if _NAME_RE.match(name):
                        yield Path(dirpath) / name

    def conflicts(self, records: Optional[List[dict]] = None) -> List[dict]:
        """Files Syncthing kept two versions of: [{id, root, path (the original), versions:
        [the original if present, then each conflict copy], newest first}]."""
        records = records if records is not None else self.scan_all()
        by_path = {(r['root'], r['path']): r for r in records}
        groups = {}
        for r in records:
            if not r['conflict']:
                continue
            original = re.sub(r'\.sync-conflict-[^.]+', '', r['path'], count=1)
            groups.setdefault((r['root'], original), []).append(r)
        result = []
        for (root, original), copies in groups.items():
            versions = list(copies)
            if (root, original) in by_path:
                versions.append(by_path[(root, original)])
            versions.sort(key=lambda v: v['mtime'], reverse=True)
            result.append({'id': f"{root}/{original}", 'root': root, 'path': original,
                           'base': versions[0]['base'], 'profile': versions[0]['profile'],
                           'system': versions[0]['system'], 'folder': versions[0]['folder'],
                           'has_original': (root, original) in by_path, 'versions': versions})
        result.sort(key=lambda g: g['versions'][0]['mtime'], reverse=True)
        return result

    def resolve_path(self, root_name: str, rel: str) -> Optional[Path]:
        """A file inside one of the roots (None if it escapes the root or is missing)."""
        root = self.roots.get(root_name)
        if not root:
            return None
        path = (root / rel).resolve()
        if not str(path).startswith(str(root.resolve()) + '/'):
            return None
        return path
