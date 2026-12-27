"""A game whose ROM was renamed outside RetroManager is pointed at the new file from its own entry."""
import xml.etree.ElementTree as ET


def _gamelist(root, system, games):
    body = "".join(f"<game><path>./{p}</path><name>{n}</name>{extra}</game>" for p, n, extra in games)
    (root / "roms" / system / "gamelist.xml").write_text(f"<gameList>{body}</gameList>")


def _entries(root, system):
    tree = ET.parse(root / "roms" / system / "gamelist.xml")
    return {g.findtext("path"): g for g in tree.findall("game")}


def test_a_renamed_rom_is_found_and_the_game_keeps_its_details_and_saves(client, root):
    (root / "roms/gba/Moved Quest (Europe).gba").write_bytes(b"m" * 64)
    (root / "roms/gba/Unrelated.gba").write_bytes(b"u" * 64)
    _gamelist(root, "gba", [("Moved Quest.gba", "Moved Quest", "<desc>Kept</desc>")])
    saves = root / "saves" / "gba"
    saves.mkdir(parents=True, exist_ok=True)
    (saves / "Moved Quest.srm").write_bytes(b"save")

    found = client.get("/api/systems/gba/relink-candidates?rom=Moved%20Quest.gba").get_json()
    assert found["candidates"][0]["path"] == "Moved Quest (Europe).gba"
    assert [c["path"] for c in client.get("/api/systems/gba/relink-candidates?rom=Moved%20Quest.gba&q=unrel").get_json()["candidates"]] == ["Unrelated.gba"]

    done = client.post("/api/systems/gba/relink-game", json={"from": "./Moved Quest.gba", "to": "Moved Quest (Europe).gba"}).get_json()
    assert done["success"] and not done["merged"] and done["renamed_saves"] == 1
    entries = _entries(root, "gba")
    assert list(entries) == ["./Moved Quest (Europe).gba"] and entries["./Moved Quest (Europe).gba"].findtext("desc") == "Kept"
    assert (saves / "Moved Quest (Europe).srm").read_bytes() == b"save" and not (saves / "Moved Quest.srm").exists()


def test_an_existing_save_under_the_new_name_is_not_overwritten(client, root):
    (root / "roms/gba/Clash Two.gba").write_bytes(b"c" * 64)
    _gamelist(root, "gba", [("Clash.gba", "Clash", "")])
    saves = root / "saves" / "gba"
    saves.mkdir(parents=True, exist_ok=True)
    (saves / "Clash.srm").write_bytes(b"old")
    (saves / "Clash Two.srm").write_bytes(b"other")
    done = client.post("/api/systems/gba/relink-game", json={"from": "Clash.gba", "to": "Clash Two.gba"}).get_json()
    assert done["success"] and done["renamed_saves"] == 0 and "already exists" in done["errors"][0]
    assert (saves / "Clash Two.srm").read_bytes() == b"other" and (saves / "Clash.srm").read_bytes() == b"old"


def test_another_entry_for_the_new_file_is_folded_in_unless_it_has_different_details(client, root):
    (root / "roms/gba/Twin B.gba").write_bytes(b"t" * 64)
    _gamelist(root, "gba", [("Twin A.gba", "Twin A", "<developer>Mine</developer>"),
                            ("Twin B.gba", "Twin B", "<desc>From the scan</desc><developer>Theirs</developer><image>./x.png</image>")])
    body = {"from": "Twin A.gba", "to": "Twin B.gba"}
    refused = client.post("/api/systems/gba/relink-game", json=body)
    assert refused.status_code == 409
    assert refused.get_json()["conflicts"] == [{"field": "developer", "keep": "Mine", "other": "Theirs"}]
    assert set(_entries(root, "gba")) == {"./Twin A.gba", "./Twin B.gba"}      # nothing changed

    done = client.post("/api/systems/gba/relink-game", json={**body, "confirm": True}).get_json()
    assert done["success"] and done["merged"]
    entry = _entries(root, "gba")["./Twin B.gba"]
    assert list(_entries(root, "gba")) == ["./Twin B.gba"]
    assert entry.findtext("developer") == "Mine" and entry.findtext("desc") == "From the scan"   # blanks filled in


def test_a_bare_entry_for_the_new_file_is_folded_in_without_asking(client, root):
    (root / "roms/gba/Bare New.gba").write_bytes(b"b" * 64)
    _gamelist(root, "gba", [("Bare Old.gba", "Bare Old", "<desc>Real</desc>"), ("Bare New.gba", "Bare New", "")])
    done = client.post("/api/systems/gba/relink-game", json={"from": "Bare Old.gba", "to": "Bare New.gba"}).get_json()
    assert done["success"] and done["merged"] and list(_entries(root, "gba")) == ["./Bare New.gba"]


def test_relinking_refuses_what_isnt_a_missing_game_or_a_game_file(client, root):
    (root / "roms/gba/Here.gba").write_bytes(b"h" * 64)
    (root / "roms/gba/There.gba").write_bytes(b"t" * 64)
    _gamelist(root, "gba", [("Here.gba", "Here", ""), ("Gone.gba", "Gone", "")])
    post = lambda **b: client.post("/api/systems/gba/relink-game", json=b)
    assert post(**{"from": "Here.gba", "to": "There.gba"}).status_code == 400            # its file is still there
    assert post(**{"from": "Gone.gba", "to": "Nope.gba"}).status_code == 400
    assert post(**{"from": "Nothing.gba", "to": "There.gba"}).status_code == 404         # no entry
    disc = client.post("/api/systems/psx/relink-game", json={"from": "Old Disc.cue", "to": "Disc Game (Track 1).bin"})
    assert disc.status_code == 400                                                       # a track, not a game
    assert client.post("/api/systems/gba/relink-game", json={"from": "Gone.gba", "to": "There.gba"}).get_json()["success"]


def test_the_scan_panel_relink_moves_saves_too(client, root):
    (root / "roms/gba/Scanned Name.gba").write_bytes(b"s" * 64)
    _gamelist(root, "gba", [("canned Name.gba", "Scanned", "")])
    saves = root / "saves" / "gba"
    saves.mkdir(parents=True, exist_ok=True)
    (saves / "canned Name.srm").write_bytes(b"s")
    done = client.post("/api/systems/gba/relink", json={"pairs": [{"from": "canned Name.gba", "to": "Scanned Name.gba"}]}).get_json()
    assert done["success"] and done["renamed_saves"] == 1 and (saves / "Scanned Name.srm").exists()
