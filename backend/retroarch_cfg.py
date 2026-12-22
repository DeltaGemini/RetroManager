"""
Reading a retroarch.cfg to say how RetroManager's save settings should be.

retroarch.cfg is lines of `key = "value"`. Only the few that decide where
saves go are looked at, and what comes back is plain sentences, not RetroArch's
own words.
"""

_KEYS = (
    'savefiles_in_content_dir', 'savestates_in_content_dir',
    'sort_savefiles_enable', 'sort_savestates_enable',
    'sort_savefiles_by_content_enable', 'sort_savestates_by_content_enable',
    'savefile_directory', 'savestate_directory', 'system_directory',
)


def parse(text: str) -> dict:
    """The keys above from the text of a retroarch.cfg, as written."""
    found = {}
    for line in (text or '').splitlines():
        line = line.strip()
        if not line or line.startswith('#') or '=' not in line:
            continue
        key, _, value = line.partition('=')
        key = key.strip()
        if key in _KEYS:
            found[key] = value.strip().strip('"').strip()
    return found


def _on(cfg: dict, key: str) -> bool:
    return cfg.get(key, '').lower() == 'true'


def _custom(cfg: dict, key: str) -> str:
    value = cfg.get(key, '')
    return '' if value in ('', 'default') else value


def suggest(text: str) -> dict:
    """{found, save_location, save_sorting, notes}: what the text says about
    where saves are kept, as the two Settings > Saves values and a list of
    plain sentences saying why (and what can't be set from here)."""
    cfg = parse(text)
    if not any(k in cfg for k in _KEYS):
        return {'found': False, 'notes': ["That doesn't look like a retroarch.cfg: none of the lines about saves are in it."]}
    notes = []
    saves_beside, states_beside = _on(cfg, 'savefiles_in_content_dir'), _on(cfg, 'savestates_in_content_dir')
    if saves_beside or states_beside:
        location, sorting = 'roms', 'system'
        notes.append('Your RetroArch keeps saves beside the games, so they are shared by everyone.')
        if saves_beside != states_beside:
            notes.append('Only one of saves and save states is beside the games; the other is in its own folder, which is looked in too.')
    else:
        location = 'folders'
        notes.append('Your RetroArch keeps saves in folders of their own.')
        sorting = 'content' if _on(cfg, 'sort_savefiles_by_content_enable') or _on(cfg, 'sort_savestates_by_content_enable') else 'system'
        if sorting == 'content':
            notes.append('They are sorted by game folder, so a game in roms/snes/Game One/ keeps its save in saves/Game One/.')
        if _on(cfg, 'sort_savefiles_enable') or _on(cfg, 'sort_savestates_enable'):
            notes.append('They are also sorted by emulator (core). Nothing to set: those folders are found by themselves.')
    for key, label, variable in (('savefile_directory', 'Saves', 'SAVES_PATH'), ('savestate_directory', 'Save states', 'SAVESTATES_PATH'),
                                 ('system_directory', 'BIOS files', 'BIOS_PATH')):
        where = _custom(cfg, key)
        if where:
            notes.append(f'{label} are in {where} on that machine. RetroManager sees folders by what is mounted in docker-compose.yml: mount that folder as {variable}.')
    return {'found': True, 'save_location': location, 'save_sorting': sorting, 'notes': notes}
