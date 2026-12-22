"""
Saves and save states in every folder layout RetroArch can be set to.

RetroArch itself isn't run: `retroarch_folder` below is its own rule for where a
save goes (runloop_path_set_redirect in runloop.c), written out again. Each
layout is a retroarch.cfg; the tests put saves where RetroArch would with it,
have RetroManager read the same file, and check that it finds them and puts new
ones in the same place.
"""

import itertools
import os
import shutil
import unicodedata
from pathlib import Path

import pytest

from backend import retroarch_cfg

ROMS = {
    "snes": ["Loose Quest (USA).sfc", "Folder Game/Folder Game (USA).sfc", "RPG/Pokémon & Co. – Édition/Pokémon & Co. – Édition (France) [!].sfc", "Same Name.sfc", "Twins/Twin.sfc"],
    "megadrive": ["Same Name.md", "Twins Too/Twin.md"],
    "gba": ["ポケット ゲーム/ポケット ゲーム (Japan).gba"],
    "psx": ["Two Discs (USA)/Two Discs (USA).m3u"],
}
CORES = {"snes": "Snes9x", "megadrive": "Genesis Plus GX", "gba": "mGBA", "psx": "PCSX-ReARMed"}
GAMES = [(system, rom) for system, roms in ROMS.items() for rom in roms]
SWITCHES = list(itertools.product((False, True), repeat=3))   # beside the games, by game folder, by core


def cfg_text(beside, by_content, by_core, states=None):
    """states: (by game folder, by core) for save states, if not as saves are."""
    states_by_content, states_by_core = states or (by_content, by_core)
    def on(value):
        return '"true"' if value else '"false"'
    return "\n".join([
        'savefile_directory = "~/.config/retroarch/saves"', 'savestate_directory = "~/.config/retroarch/states"',
        f"savefiles_in_content_dir = {on(beside)}", f"savestates_in_content_dir = {on(beside)}",
        f"sort_savefiles_by_content_enable = {on(by_content)}", f"sort_savestates_by_content_enable = {on(states_by_content)}",
        f"sort_savefiles_enable = {on(by_core)}", f"sort_savestates_enable = {on(states_by_core)}", 'video_driver = "gl"', ""])


def retroarch_folder(base, rom_file, core, beside, by_content, by_core):
    folder = rom_file.parent if beside else base
    if by_content:
        folder = folder / rom_file.parent.name
    return folder / core if by_core else folder


@pytest.fixture
def library(client, root):
    """The games above, with empty saves folders; everything as it was afterwards."""
    before = {p for base in ("roms", "saves", "savestates") for p in (root / base).rglob("*")}
    kept = root / "kept-aside"
    for base in ("saves", "savestates"):
        shutil.copytree(root / base, kept / base)
        shutil.rmtree(root / base)
        (root / base).mkdir()
    for system, rom in GAMES:
        path = root / "roms" / system / rom
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(f"{system} {rom}".encode() * 100)
    discs = root / "roms/psx/Two Discs (USA)"
    for n in (1, 2):
        (discs / f"Two Discs (USA) (Disc {n}).chd").write_bytes(b"disc %d" % n)
    (discs / "Two Discs (USA).m3u").write_text("Two Discs (USA) (Disc 1).chd\nTwo Discs (USA) (Disc 2).chd\n")
    yield root
    client.put("/api/settings", json={"values": {"save_location": "folders", "save_sorting": "system", "state_sorting": "same"}})
    for base in ("saves", "savestates"):
        shutil.rmtree(root / base)
        shutil.copytree(kept / base, root / base)
    shutil.rmtree(kept)
    for path in sorted((root / "roms").rglob("*"), reverse=True):
        if path not in before:
            path.rmdir() if path.is_dir() else path.unlink()


def write(path, data=b"saved"):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def found(client, system, rom):
    d = client.get(f"/api/systems/{system}/saves", query_string={"rom": rom}).get_json()
    assert d["success"]
    return d["saves"]


def use(client, text):
    d = client.post("/api/setup/retroarch-cfg", json={"text": text, "apply": True}).get_json()
    assert d["success"] and d["found"]
    return d


@pytest.mark.parametrize("person", [None, "family"])
@pytest.mark.parametrize("switches", SWITCHES, ids=lambda s: "-".join(n for n, on in zip(("beside", "by_content", "by_core"), s) if on) or "flat")
def test_saves_and_states_are_found_where_retroarch_puts_them(client, library, switches, person):
    if person and switches[0]:
        pytest.skip("beside the games they're everyone's")
    use(client, cfg_text(*switches))
    made = {}
    for system, rom in GAMES:
        rom_file = library / "roms" / system / rom
        files = made[(system, rom)] = set()
        for base, names in (("saves", [".srm"]), ("savestates", [".state", ".state1", ".state12", ".state.auto"])):
            folder = retroarch_folder(library / base / (person or ""), rom_file, CORES[system], *switches)
            for ending in names:
                files.add(write(folder / (rom_file.stem + ending)))
            if base == "savestates":
                write(folder / (rom_file.stem + ".state1.png"), b"png")
    for (system, rom), files in made.items():
        records = found(client, system, rom)
        paths = {library / r["root"] / r["path"] for r in records}
        assert files <= paths, (system, rom)
        assert {r["profile"] for r in records} == {person or "shared"}
        assert [r["slot"] for r in records if r["screenshot"]] == [1]
        if switches != (False, False, False):   # (loose in one folder, RetroArch itself has one file for two games of a name)
            assert files == paths, (system, rom)
    # Every one of them is in the play history, under its own game
    history = {(g["system"], g["rom_path"]): g["files"] for g in client.get("/api/play-history").get_json()["games"]}
    for game in GAMES:
        ambiguous = switches[0] is False and not switches[2] and Path(game[1]).stem in ("Same Name", "Twin") and not switches[1]
        assert ambiguous or history.get(game) == 5, game


@pytest.mark.parametrize("person", ["shared", "family"])
@pytest.mark.parametrize("switches", SWITCHES, ids=lambda s: "-".join(n for n, on in zip(("beside", "by_content", "by_core"), s) if on) or "flat")
def test_new_saves_and_states_go_where_retroarch_looks(client, library, switches, person):
    from backend.routes.play import _states_folder
    use(client, cfg_text(*switches))
    for system, rom in GAMES:
        rom_file = library / "roms" / system / rom
        whose = "" if person == "shared" else person
        where = {"system": system, "rom": rom, "profile": person}
        body = f"{system} {rom} progress".encode()
        assert client.put("/api/play/save", query_string=where, data=body).get_json()["success"]
        save = retroarch_folder(library / "saves" / whose, rom_file, CORES[system], *switches) / f"{rom_file.stem}.srm"
        assert save.read_bytes() == body
        assert client.get("/api/play/save", query_string=where).data == body
        assert Path(_states_folder(system, rom, person)) == retroarch_folder(library / "savestates" / whose, rom_file, CORES[system], *switches)
        name = f"{rom_file.stem}.state3"
        assert client.put("/api/play/phone-state", query_string={**where, "name": name}, data=b"#!s9xsnp" + body).get_json()["success"]
        if system == "snes":
            state = retroarch_folder(library / "savestates" / whose, rom_file, "Snes9x", *switches) / name
            assert state.read_bytes().endswith(body)
        if not any(switches):   # one folder for everything: the next game may share this one's file name
            shutil.rmtree(library / "saves")
            (library / "saves").mkdir()


MIXED = [(saves, states) for saves in itertools.product((False, True), repeat=2) for states in itertools.product((False, True), repeat=2) if saves != states]


@pytest.mark.parametrize("beside", [False, True], ids=["folders", "beside"])
@pytest.mark.parametrize("saves, states", MIXED)
def test_saves_and_states_sorted_differently_each_go_where_retroarch_looks(client, library, beside, saves, states):
    use(client, cfg_text(beside, *saves, states=states))
    person = "" if beside else "family"
    for system, rom in [("snes", "Loose Quest (USA).sfc"), ("snes", "Folder Game/Folder Game (USA).sfc")]:
        rom_file = library / "roms" / system / rom
        where = {"system": system, "rom": rom, "profile": person or "shared"}
        save = retroarch_folder(library / "saves" / person, rom_file, "Snes9x", beside, *saves) / f"{rom_file.stem}.srm"
        state = retroarch_folder(library / "savestates" / person, rom_file, "Snes9x", beside, *states) / f"{rom_file.stem}.state3"
        assert client.put("/api/play/save", query_string=where, data=b"in-game").get_json()["success"]
        assert client.put("/api/play/phone-state", query_string={**where, "name": state.name}, data=b"#!s9xsnp state").get_json()["success"]
        assert save.read_bytes() == b"in-game" and state.read_bytes() == b"#!s9xsnp state"
        assert {library / r["root"] / r["path"] for r in found(client, system, rom)} == {save, state}


def test_an_install_from_before_the_two_were_apart_keeps_states_as_saves(client, library):
    from backend.core import states_sorted_by
    assert client.get("/api/setup").get_json()["saves"]["state_sorting"] == "same"
    for sorting in ("system", "core", "content", "content_core", "none"):
        client.put("/api/settings", json={"values": {"save_sorting": sorting}})
        assert states_sorted_by() == sorting
    client.put("/api/settings", json={"values": {"state_sorting": "core"}})
    assert states_sorted_by() == "core"


def test_a_save_another_core_made_is_carried_on_and_new_ones_join_it(client, library):
    use(client, cfg_text(False, False, True))
    theirs = write(library / "saves/family/Snes9x 2010/Loose Quest (USA).srm")
    where = {"system": "snes", "rom": "Loose Quest (USA).sfc", "profile": "family"}
    assert client.get("/api/play/save", query_string=where).data == b"saved"
    assert client.put("/api/play/save", query_string=where, data=b"further on").get_json()["success"]
    assert theirs.read_bytes() == b"further on"
    # Another game's first save goes with that core's, not in the likeliest core's folder
    (library / "saves/family/Snes9x").mkdir()
    client.put("/api/play/save", query_string={**where, "rom": "Same Name.sfc"}, data=b"new")
    assert (library / "saves/family/Snes9x 2010/Same Name.srm").read_bytes() == b"new"


def test_a_loose_save_is_shown_but_only_played_where_they_are_all_loose(client, library):
    write(library / "saves/family/Same Name.srm", b"whose?")
    where = {"system": "megadrive", "rom": "Same Name.md", "profile": "family"}
    assert len(found(client, "megadrive", "Same Name.md")) == 1
    assert client.get("/api/play/save", query_string=where).status_code == 404
    use(client, cfg_text(False, False, False))
    assert client.get("/api/play/save", query_string=where).data == b"whose?"


def test_an_empty_save_does_not_hide_one_that_was_saved_in(client, library):
    write(library / "saves/family/snes/Loose Quest (USA).srm", b"real")
    os.utime(library / "saves/family/snes/Loose Quest (USA).srm", (1_000_000, 1_000_000))
    write(library / "saves/family/Snes9x/Loose Quest (USA).srm", b"\xff" * 2048)
    assert client.get("/api/play/save", query_string={"system": "snes", "rom": "Loose Quest (USA).sfc", "profile": "family"}).data == b"real"


def test_a_game_of_the_same_name_on_another_system_keeps_its_own_saves(client, library):
    use(client, cfg_text(False, False, True))
    snes = write(library / "saves/Snes9x/Same Name.srm", b"snes progress")
    assert found(client, "megadrive", "Same Name.md") == []
    assert client.put("/api/play/save", query_string={"system": "megadrive", "rom": "Same Name.md", "profile": "shared"}, data=b"md progress").get_json()["success"]
    assert snes.read_bytes() == b"snes progress"
    assert (library / "saves/Genesis Plus GX/Same Name.srm").read_bytes() == b"md progress"


def test_folder_names_with_other_capitals_or_accents_written_apart(client, library):
    pokemon = ROMS["snes"][2]
    stem = unicodedata.normalize("NFD", Path(pokemon).stem)
    write(library / "saves/SNES" / f"{stem}.srm")
    write(library / "saves/Super Nintendo/Same Name.srm")
    assert [s["exact_name"] for s in found(client, "snes", pokemon)] == [True]
    assert len(found(client, "snes", "Same Name.sfc")) == 1
    assert found(client, "megadrive", "Same Name.md") == []


def test_tidying_states_leaves_the_browsers_own_and_other_cores_alone(client, library):
    base = library / "savestates/family/snes"
    for n, folder in enumerate(("", "Browser", "Snes9x", "bsnes")):
        for slot in (1, 2):
            path = write(base / folder / f"Loose Quest (USA).state{slot}", f"{folder}{slot}".encode())
            os.utime(path, (1_000_000 + n * 10 + slot,) * 2)
    assert client.get("/api/save-states/thin?keep=2").get_json()["files"] == 0
    assert client.get("/api/save-states/renumber").get_json()["states"] == 0
    assert client.get("/api/save-states/thin?keep=1").get_json()["files"] == 3   # one of each core's, none of the browser's


# --- Reading retroarch.cfg ---

def test_cfg_lines_are_read_the_way_retroarch_reads_them():
    text = ('\ufeff# sort_savefiles_enable = "false"\r\n'
            'sort_savefiles_enable="true" # by core\r\n'
            '  sort_savefiles_by_content_enable   =   1\r\n'
            'savefile_directory = "D:\\My Games\\Saves #1 é"\r\n'
            'savestate_directory = /storage/emulated/0/RetroArch/states\r\n'
            'sort_savefiles_enable = "false"\r\n'
            'SORT_SAVESTATES_ENABLE = "true"\r\n')
    assert retroarch_cfg.parse(text) == {
        "sort_savefiles_enable": "true", "sort_savefiles_by_content_enable": "1",
        "savefile_directory": "D:\\My Games\\Saves #1 é", "savestate_directory": "/storage/emulated/0/RetroArch/states"}
    assert retroarch_cfg.suggest(text)["save_sorting"] == "content_core"
    assert retroarch_cfg.suggest("")["found"] is False


@pytest.mark.parametrize("folder, said", [
    ("D:\\Emulators\\RetroArch\\saves", "D:\\Emulators\\RetroArch\\saves"),
    (":\\saves", "saves, in RetroArch's own folder"), (":/saves", "saves, in RetroArch's own folder"),
    ("~/.config/retroarch/saves", ".config/retroarch/saves, in the home folder"), ("~", "the home folder"),
    ("/storage/emulated/0/RetroArch/saves", "/storage/emulated/0/RetroArch/saves"), ("/mnt/My Saves é", "/mnt/My Saves é"),
])
def test_cfg_folders_are_said_in_plain_words(folder, said):
    notes = retroarch_cfg.suggest(f'savefile_directory = "{folder}"\nsort_savefiles_enable = "true"\n')["notes"]
    assert any(n.startswith(f"Saves are in {said}") and "SAVES_PATH" in n for n in notes)


def test_cfg_with_things_missing_or_mixed():
    def read(text):
        d = retroarch_cfg.suggest(text)
        return d["save_location"], d["save_sorting"], " ".join(d["notes"])
    # Nothing about sorting: nothing is guessed, and it says so
    location, sorting, notes = read('savefile_directory = "default"\n')
    assert (location, sorting) == ("folders", "system") and "doesn't say" in notes and "SAVES_PATH" not in notes
    # One system's own retroarch.cfg
    location, sorting, notes = read('savefile_directory = "/home/pi/saves/snes"\nsort_savefiles_enable = "false"\n')
    assert (location, sorting) == ("folders", "system") and "the folder that one is in" in notes
    # Saves beside the games, states not
    location, sorting, notes = read('savefiles_in_content_dir = "true"\nsavestates_in_content_dir = "false"\nsort_savefiles_enable = "true"\n')
    assert (location, sorting) == ("roms", "core") and "Only the saves are beside" in notes
    # The two sorted differently: each as it is
    d = retroarch_cfg.suggest('sort_savefiles_enable = "false"\nsort_savefiles_by_content_enable = "true"\nsort_savestates_enable = "true"\n')
    assert (d["save_sorting"], d["state_sorting"]) == ("content", "core")
    assert any("Save states are sorted by emulator" in n and "savestates/Snes9x/" in n for n in d["notes"])
    # Only saves in one system's folder, states loose
    d = retroarch_cfg.suggest('savefile_directory = "/saves/snes"\nsort_savefiles_enable = "false"\nsort_savestates_enable = "false"\n')
    assert (d["save_sorting"], d["state_sorting"]) == ("system", "none")
    # Said of one only: taken for both
    d = retroarch_cfg.suggest('sort_savefiles_enable = "true"\n')
    assert (d["save_sorting"], d["state_sorting"]) == ("core", "core")
    # Saying nothing leaves states following saves
    assert retroarch_cfg.suggest('savefile_directory = "default"\n')["state_sorting"] == "same"


# --- Finding it in RetroArch's own folder (the optional RETROARCH_PATH mount) ---

URL = "/api/setup/retroarch-cfg"


@pytest.fixture
def config_folder(library):
    folder = library / "retroarch"
    folder.mkdir()
    yield folder
    shutil.rmtree(folder)


def test_no_retroarch_folder_is_no_trouble(client, library):
    d = client.get(URL).get_json()
    assert d["success"] and d["folder"] is False and d["files"] == []


def test_the_main_retroarch_cfg_is_found_first_read_and_only_set_when_told(client, config_folder):
    text = 'cheevos_password = "secret"\n' + cfg_text(False, False, True, states=(False, False))
    write(config_folder / ".config/retroarch/RetroArch.cfg", text.encode())
    write(config_folder / "backup/older/copies/retroarch.cfg", cfg_text(True, False, False).encode())
    write(config_folder / "config/Snes9x/Snes9x.cfg", b'sort_savefiles_enable = "false"')
    write(config_folder / "empty/retroarch.cfg", b'video_driver = "gl"')
    files = client.get(URL).get_json()["files"]
    assert files == [".config/retroarch/RetroArch.cfg", "backup/older/copies/retroarch.cfg"]
    response = client.post(URL, json={"file": files[0]})
    d = response.get_json()
    assert (d["save_location"], d["save_sorting"], d["state_sorting"]) == ("folders", "core", "none")
    assert b"secret" not in response.data
    assert client.get("/api/setup").get_json()["saves"]["sorting"] == "system"
    client.post(URL, json={"file": files[0], "apply": True})
    now = client.get("/api/setup").get_json()["saves"]
    assert (now["sorting"], now["state_sorting"]) == ("core", "none")


def test_retropies_file_for_each_system_is_taken_into_account(client, config_folder):
    write(config_folder / "all/retroarch.cfg", cfg_text(False, False, False).encode())
    write(config_folder / "gba/retroarch.cfg", b'#include "/opt/retropie/configs/all/retroarch.cfg"\n')
    for system in ("snes", "megadrive"):
        write(config_folder / system / "retroarch.cfg", f'savefile_directory = "/home/pi/saves/alice/{system}"\nsavestate_directory = "/home/pi/states/alice/{system}"\n'.encode())
    files = client.get(URL).get_json()["files"]
    assert files == ["all/retroarch.cfg", "megadrive/retroarch.cfg", "snes/retroarch.cfg"]
    d = client.post(URL, json={"file": files[0]}).get_json()
    assert (d["save_sorting"], d["state_sorting"]) == ("system", "system")
    assert any("a folder for each system" in n for n in d["notes"])


def test_only_a_retroarch_cfg_inside_the_folder_is_read(client, config_folder, library):
    outside = write(library / "retroarch.cfg", cfg_text(True, False, False).encode())
    write(config_folder / "other.cfg", cfg_text(True, False, False).encode())
    (config_folder / "linked").mkdir()
    (config_folder / "linked/retroarch.cfg").symlink_to(outside)
    try:
        assert client.get(URL).get_json()["files"] == []
        for file in ("../retroarch.cfg", str(outside), "linked/retroarch.cfg", "other.cfg", "gone/retroarch.cfg", "linked/../../retroarch.cfg", "a\0/retroarch.cfg"):
            assert client.post(URL, json={"file": file}).status_code == 404, file
    finally:
        outside.unlink()
