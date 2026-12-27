"""The newer screens in a browser (see conftest.py): Fill the gaps, the background scrape's review,
a game's ROM replaced or patched, the picture view, and the Console's Playing and Backlog. The
scraping sources are stood in for in the page, so nothing goes out to the internet."""

import re
from urllib.parse import quote

from playwright.sync_api import expect

from test_pages import api, home_rows

STAND_IN = {
    "igdb": {"match": {"confidence": "exact", "id": "igdb:1", "name": "Stand-in", "alternatives": []},
             "candidates": {"media": {}, "fields": {"desc": "Told by IGDB.", "developer": "IGDB Studio"}}},
    "thegamesdb": {"match": {"confidence": "likely", "id": "thegamesdb:2", "name": "Stand-in", "alternatives": []},
                   "candidates": {"media": {}, "fields": {"desc": "Told by TheGamesDB.", "developer": "TGDB Studio"}}},
}


def _stand_in_sources(page):
    """IGDB and TheGamesDB set up, and what they say about any game."""
    page.route("**/api/fill/look", lambda route: route.fulfill(json={"success": True, "sources": STAND_IN}))

    def sources(route):
        listed = route.fetch().json()
        listed["sources"] = [dict(s, available=True) if s["id"] in STAND_IN else s for s in listed["sources"]]
        route.fulfill(json=listed)
    page.route("**/api/scrape-sources", sources)


def _open_tool(page, tool, options):
    # (once the Library is up and listening)
    page.wait_for_selector(".system-item")
    page.evaluate("([tool, options]) => window.dispatchEvent(new CustomEvent('retromanager:open-tool', {detail: {tool, options}}))", [tool, options])


def _games(server, system):
    return sorted((g for g in api(server, f"/api/systems/{system}/games")["games"] if g.get("has_metadata")), key=lambda g: g["path"])


def test_fill_the_gaps_chooses_with_the_keys_and_applies(page, server):
    game = _games(server, "nes")[0]
    _stand_in_sources(page)
    page.goto("/")
    _open_tool(page, "fill", {"games": [{"system": "nes", "path": game["path"]}], "kinds": ["desc", "developer"], "replace": True, "start": True})
    expect(page.locator(".fill-kb-row")).to_have_attribute("data-row", "desc")
    page.keyboard.press("3")                      # Now, IGDB, TheGamesDB: TheGamesDB's description
    page.keyboard.press("ArrowDown")
    expect(page.locator(".fill-kb-row")).to_have_attribute("data-row", "developer")
    page.keyboard.press("2")                      # IGDB's developer
    expect(page.get_by_text(re.compile(r"2 changes across 1 game"))).to_be_visible()
    page.keyboard.press("a")
    expect(page.locator(".fill-report")).to_contain_text("Description replaced from TheGamesDB")
    saved = api(server, f"/api/systems/nes/games/{quote(game['path'].lstrip('./'))}")["game"]
    assert saved["desc"] == "Told by TheGamesDB." and saved["developer"] == "IGDB Studio"


def test_a_number_pressed_before_the_sources_answer_is_picked_when_they_do(page, server):
    game = _games(server, "nes")[1]
    _stand_in_sources(page)
    held = []
    page.route("**/api/fill/look", lambda route: held.append(route))   # (answered below, when the test says)
    page.goto("/")
    _open_tool(page, "fill", {"games": [{"system": "nes", "path": game["path"]}], "kinds": ["desc"], "replace": True, "start": True})
    expect(page.locator(".fill-kb-row")).to_have_attribute("data-row", "desc")
    page.keyboard.press("3")                      # before any source has answered: only "Now" is there
    told = page.get_by_role("button", name=re.compile(r"TheGamesDB.*Told by TheGamesDB"))
    expect(told).to_have_count(0)
    for _ in range(100):                          # (the look-up, asked for and held)
        if held:
            break
        page.wait_for_timeout(100)
    assert len(held) == 1
    held[0].fulfill(json={"success": True, "sources": STAND_IN})
    expect(told).to_have_attribute("aria-pressed", "true")    # Now, IGDB, TheGamesDB: the third, as pressed


def test_the_marked_row_stays_on_its_kind_when_a_row_above_it_goes(page, server):
    game = _games(server, "nes")[2]
    _stand_in_sources(page)
    held = []
    page.route("**/api/fill/look", lambda route: held.append(route))
    page.goto("/")
    _open_tool(page, "fill", {"games": [{"system": "nes", "path": game["path"]}], "kinds": ["desc", "developer"], "replace": True, "start": True})
    expect(page.locator(".fill-kb-row")).to_have_attribute("data-row", "desc")
    page.keyboard.press("ArrowDown")
    expect(page.locator(".fill-kb-row")).to_have_attribute("data-row", "developer")
    for _ in range(100):
        if held:
            break
        page.wait_for_timeout(100)
    # Nobody offers another description: that row goes, the one above the marked one
    held[0].fulfill(json={"success": True, "sources": {"igdb": {**STAND_IN["igdb"], "candidates": {"media": {}, "fields": {"developer": "IGDB Studio"}}}}})
    expect(page.locator('.fill-game [data-row="desc"]')).to_have_count(0)
    expect(page.locator(".fill-kb-row")).to_have_attribute("data-row", "developer")


def test_what_the_background_scrape_found_opens_in_fill_the_gaps(page, server):
    # (a game with no details: what the background scrape looks for, and what Review shows, are gaps)
    game = next(g for g in api(server, "/api/systems/psx/games")["games"] if not g.get("has_metadata"))
    rom = game["path"].lstrip("./")
    page.route("**/api/fill/background", lambda route: route.fulfill(json={
        "success": True, "running": False, "stopping": False, "total": 1, "done": 1, "current": None, "found": 1, "found_now": 1,
        "skipped_recent": 0, "started": None, "finished": None, "stopped_reason": None,
        "systems": [{"system": "psx", "system_name": "Sony PlayStation", "games": [{"rom": rom, "name": game["name"], "offered": ["developer"], "at": 0}]}]}))
    page.route("**/api/fill/found?*", lambda route: route.fulfill(json={"success": True, "sources": STAND_IN, "at": 0}))
    looked = []
    page.route("**/api/fill/look", lambda route: (looked.append(1), route.fulfill(json={"success": True, "sources": {}})))
    _stand_in_sources_only_list(page)
    page.goto("/")
    _open_tool(page, "scrape", {})
    expect(page.get_by_text("Found, to check")).to_be_visible()
    page.get_by_role("button", name="Review", exact=True).click()
    expect(page.locator(".fill-field[data-row=developer]")).to_contain_text("IGDB Studio")
    assert not looked                              # what was found, not asked again


def _stand_in_sources_only_list(page):
    def sources(route):
        listed = route.fetch().json()
        listed["sources"] = [dict(s, available=True) if s["id"] in STAND_IN else s for s in listed["sources"]]
        route.fulfill(json=listed)
    page.route("**/api/scrape-sources", sources)


def _open_rom_file(page, system, path):
    page.goto(f"/?system={system}&game={path}")
    head = page.locator(".gd-section-head", has_text="ROM file")
    expect(head).to_be_visible()
    if head.get_attribute("aria-expanded") != "true":
        head.click()
    expect(page.get_by_role("button", name="Replace with an updated ROM…")).to_be_visible()


def test_a_rom_is_replaced_under_its_name_with_its_version(page, server):
    game = _games(server, "gba")[2]
    rom = game["path"].lstrip("./")
    _open_rom_file(page, "gba", game["path"])
    page.get_by_role("button", name="Replace with an updated ROM…").click()
    page.locator(".gd-replace input[type=file]").set_input_files({"name": "Updated (Rev 1).gba", "mimeType": "application/octet-stream", "buffer": b"UPDATED ROM " * 100})
    page.locator(".gd-replace input.gd-input").fill("Rev 1")
    expect(page.locator(".gd-replace")).to_contain_text(f"It's saved as {rom}")
    page.get_by_role("button", name="Replace the ROM").click()
    expect(page.locator(".gd-romfile")).to_contain_text("Before")
    record = api(server, f"/api/systems/gba/rom-version?rom={quote(rom)}")
    assert record["version"] == "Rev 1" and record["history"]


def test_a_game_whose_rom_was_renamed_is_relinked_from_its_page(page, server, demo):
    folder = demo / "roms" / "gba"
    (folder / "Zz Relink Me.gba").write_bytes(b"R" * 256)
    created = api(server, "/api/systems/gba/entries/create", {"rom_paths": ["Zz Relink Me.gba"]})
    assert created["success"]
    (folder / "Zz Relink Me.gba").rename(folder / "Zz Relink Me (Rev A).gba")
    page.goto("/?system=gba&game=./Zz%20Relink%20Me.gba")
    head = page.locator(".gd-section-head", has_text="ROM file")
    expect(head).to_be_visible()
    if head.get_attribute("aria-expanded") != "true":
        head.click()
    page.get_by_role("button", name="Relink to…").click()
    page.get_by_label("Find the renamed file").fill("Relink Me")
    page.get_by_role("radio").first.check()
    page.get_by_role("button", name="Relink", exact=True).click()
    expect(page.get_by_text("Relinked to Zz Relink Me (Rev A).gba")).to_be_visible()
    assert any(g["path"] == "./Zz Relink Me (Rev A).gba" and g["rom_exists"] for g in api(server, "/api/systems/gba/games")["games"])


def _ips(changes):
    return b"PATCH" + b"".join(o.to_bytes(3, "big") + len(d).to_bytes(2, "big") + d for o, d in changes) + b"EOF"


def test_a_patch_makes_a_new_game_beside_the_old(page, server):
    game = _games(server, "gba")[3]
    _open_rom_file(page, "gba", game["path"])
    page.get_by_role("button", name="Apply a patch…").click()
    page.locator(".gd-replace input[type=file]").set_input_files({"name": "Browser Test Hack.ips", "mimeType": "application/octet-stream", "buffer": _ips([(0, b"HACK")])})
    expect(page.locator(".gd-replace input.gd-input").first).to_have_value("Browser Test Hack")
    page.get_by_role("button", name="Apply the patch").click()
    expect(page.locator(".gd-title")).to_have_text("Browser Test Hack")
    # (the section stays as it was left: open)
    expect(page.locator(".gd-romfile")).to_contain_text("Made from")
    assert any(g["path"] == "./Browser Test Hack.gba" for g in api(server, "/api/systems/gba/games")["games"])


def test_a_disc_takes_a_patch_on_the_track_chosen(page, server, demo):
    folder = demo / "roms" / "psx"
    (folder / "Browser Disc.cue").write_text('FILE "Browser Disc (Track 1).bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'
                                             'FILE "Browser Disc (Track 2).bin" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n')
    (folder / "Browser Disc (Track 1).bin").write_bytes(b"\x01" * 4096)
    (folder / "Browser Disc (Track 2).bin").write_bytes(b"\x02" * 4096)
    page.goto("/?system=psx&game=./Browser%20Disc.cue")
    head = page.locator(".gd-section-head", has_text="ROM file")
    expect(head).to_be_visible()
    if head.get_attribute("aria-expanded") != "true":
        head.click()
    expect(page.get_by_role("button", name="Replace with an updated ROM…")).to_have_count(0)   # (a disc is several files)
    page.get_by_role("button", name="Apply a patch…").click()
    track = page.locator(".gd-replace select")
    expect(track).to_have_value("Browser Disc (Track 1).bin")
    track.select_option("Browser Disc (Track 2).bin")
    page.locator(".gd-replace input[type=file]").set_input_files({"name": "Browser Disc Fix.ips", "mimeType": "application/octet-stream", "buffer": _ips([(0, b"FIX")])})
    page.get_by_role("radio", name="In place of this track").check()
    page.get_by_role("button", name="Apply the patch").click()
    expect(page.locator(".gd-romfile")).to_contain_text("patched with Browser Disc Fix.ips")
    assert (folder / "Browser Disc (Track 2).bin").read_bytes()[:3] == b"FIX"
    assert (folder / "Browser Disc (Track 1).bin").read_bytes() == b"\x01" * 4096


def test_a_games_picture_opens_fitted_to_a_phones_screen_and_back_closes_it(phone, server):
    game = _games(server, "psx")[0]
    phone.goto(f"/?system=psx&game={game['path']}")
    phone.locator(".gd-art a").click()
    picture = phone.locator(".gd-picture-view img")
    expect(picture).to_be_visible()
    box, size = picture.bounding_box(), phone.viewport_size
    assert box["width"] <= size["width"] and box["height"] <= size["height"]
    url = phone.url
    phone.go_back()
    expect(phone.locator(".gd-picture-view")).to_have_count(0)
    assert phone.url == url                        # still on the game


def test_the_console_has_playing_and_backlog_lists(page, server):
    game = _games(server, "megadrive")[0]
    api(server, "/api/play-status", {"system": "megadrive", "rom_path": game["path"].lstrip("./"), "status": "playing"}, method="PUT")
    try:
        home_rows(page)
        expect(page.locator(".console-group-name", has_text="Your lists")).to_be_visible(timeout=30000)
        expect(page.locator(".console-tile", has_text="Playing")).to_contain_text("1 game")
    finally:
        api(server, "/api/play-status", {"system": "megadrive", "rom_path": game["path"].lstrip("./"), "status": None}, method="PUT")


def test_the_console_moves_on_to_a_game_made_by_a_patch(page, server):
    game = _games(server, "gba")[4]
    page.goto(f"/console?system=gba&at={game['path'].lstrip('./')}")
    head = page.locator(".gd-section-head", has_text="ROM file")
    expect(head).to_be_visible()
    if head.get_attribute("aria-expanded") != "true":
        head.click()
    page.get_by_role("button", name="Apply a patch…").click()
    page.locator(".gd-replace input[type=file]").set_input_files({"name": "Console Made Hack.ips", "mimeType": "application/octet-stream", "buffer": _ips([(1, b"Z")])})
    page.get_by_role("button", name="Apply the patch").click()
    expect(page.locator(".gd-title")).to_have_text("Console Made Hack")
    expect(page).to_have_url(re.compile(r"Console\+Made\+Hack|Console%20Made%20Hack"))
