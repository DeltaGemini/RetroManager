"""What the pages do, in a browser (see conftest.py)."""

import json
import re
import urllib.request
from urllib.parse import urlparse

from playwright.sync_api import expect


def api(server, path, body=None, method=None):
    request = urllib.request.Request(server + path, data=json.dumps(body).encode() if body is not None else None,
                                     method=method or ("POST" if body is not None else "GET"), headers={"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(request))


def home_rows(page):
    """The Console's first screen, once its rows have come (they're worked out in the background)."""
    page.goto("/console")
    expect(page.locator(".console-group-name", has_text="Recently added")).to_be_visible(timeout=30000)
    return page.locator(".console-group-name").all_inner_texts()


def test_the_console_shows_its_rows_and_every_system(page):
    rows = home_rows(page)
    assert "Recently added" in rows and "Systems" in rows
    expect(page.locator(".console-row.big .console-tile")).to_have_count(10)


def test_a_game_opened_on_the_first_screen_goes_back_there(phone):
    home_rows(phone)
    phone.keyboard.press("ArrowRight")
    phone.keyboard.press("e")   # its page, not playing it
    expect(phone.get_by_role("button", name="‹ Home")).to_be_visible()
    phone.keyboard.press("Escape")
    expect(phone.locator(".console-group-name").first).to_be_visible()
    expect(phone).not_to_have_url(re.compile(r"system="))   # (the address follows just after the screen)


def test_leaving_a_game_the_moment_it_opens_leaves_no_address_behind(phone):
    home_rows(phone)
    phone.keyboard.press("ArrowRight")
    # Escape in the very moment the game is drawn, before the page has written its address
    phone.evaluate("""() => new Promise((done, failed) => {
        const key = k => window.dispatchEvent(new KeyboardEvent('keydown', { key: k, bubbles: true, cancelable: true }));
        const drawn = new MutationObserver(() => {
            if (!document.querySelector('.gd-title, .gd-heading')) return;
            drawn.disconnect(); key('Escape'); done();
        });
        drawn.observe(document.body, { childList: true, subtree: true });
        key('e');
        setTimeout(() => failed(new Error('the game never opened')), 15000);
    })""")
    expect(phone.locator(".console-group-name").first).to_be_visible()
    phone.wait_for_timeout(300)   # (time for a late one to be written)
    assert "system=" not in phone.url


def test_a_game_opened_from_its_system_goes_back_to_the_list(phone):
    phone.goto("/console?system=snes")
    phone.locator(".game-card-content").first.click()
    expect(phone.get_by_role("button", name="‹ Games")).to_be_visible()
    phone.keyboard.press("Escape")
    expect(phone.locator(".game-card-content").first).to_be_visible()
    expect(phone).to_have_url(re.compile(r"system=snes"))


def test_a_game_taken_out_of_a_collection_leaves_it_at_once(page, server):
    made = api(server, "/api/collections", {"name": "Browser test"})["collection"]
    games = sorted(g["path"] for g in api(server, "/api/systems/nes/games")["games"] if g.get("has_metadata"))[:2]
    api(server, f"/api/collections/{made['id']}/games", {"games": [{"system": "nes", "rom_path": g} for g in games], "member": True}, "PUT")
    page.goto(f"/console?list={made['id']}&game=nes%2F{games[0][2:]}")
    page.locator(".gd-status .gd-chip", has_text="📁").click()
    box = page.locator(".gd-menu label", has_text="Browser test").locator("input")
    expect(box).to_be_checked()
    box.click()   # (it changes once RetroManager has answered)
    expect(box).not_to_be_checked()
    page.keyboard.press("Escape")   # the menu
    page.locator("body").click(position={"x": 5, "y": 300})
    page.keyboard.press("Escape")   # the list
    expect(page.locator(".console-tile-list", has_text="Browser test")).to_contain_text("1 game")
    assert len(next(c for c in api(server, "/api/library-state")["collections"] if c["id"] == made["id"])["games"]) == 1


def test_game_tiles_can_take_their_pictures_width_and_it_stays_so(page):
    home_rows(page)
    page.get_by_role("button", name="Console settings").click()
    page.get_by_role("menuitemradio", name=re.compile("As wide as the picture")).click()
    page.keyboard.press("Escape")
    expect(page.locator(".console-screen.fit-pictures")).to_have_count(1)
    page.reload()
    expect(page.locator(".console-screen.fit-pictures")).to_have_count(1)


def test_a_list_of_several_systems_puts_the_year_and_system_under_the_name(page, server):
    page.goto("/console")
    page.locator(".console-search input").fill("Derby")
    page.locator(".console-search input").press("Enter")
    # (a game with a year shows both: one without shows only its system)
    expect(page.locator(".game-sub", has_text=re.compile(r"^\d{4} · \w"))).not_to_have_count(0)
    expect(page.locator(".game-name", has_text=re.compile(r"\d{4}"))).to_have_count(0)


def test_the_library_opens_a_game_from_its_address(page, server):
    game = sorted(g["path"] for g in api(server, "/api/systems/gba/games")["games"] if g.get("has_metadata"))[0]
    page.goto(f"/?system=gba&game={game}")
    expect(page.locator(".gd-title")).to_have_text(re.compile(r"\w"))
    expect(page.locator(".game-card-content")).not_to_have_count(0)


def test_the_first_run_page_walks_through_its_steps(page):
    page.route("**/api/setup/done", lambda route: route.fulfill(json={"success": True}))   # (the demo isn't marked done)
    page.goto("/setup")
    expect(page.get_by_role("heading", name="Let's set up your environment")).to_be_visible()
    page.get_by_role("button", name="Next").click()
    expect(page.get_by_role("heading", name="Where are your games?")).to_be_visible()
    page.get_by_role("button", name="Next").click()
    expect(page.get_by_role("heading", name=re.compile("Game services"))).to_be_visible()
    page.get_by_role("button", name="Skip").click()
    expect(page.get_by_role("heading", name=re.compile("Who plays"))).to_be_visible()
    page.get_by_role("button", name="Skip").click()
    expect(page.get_by_role("heading", name="That's it. Here's your setup")).to_be_visible()


def test_a_reload_comes_back_to_the_open_system_and_game(page, phone):
    # The Library: the address follows what's open, so a reload lands there
    page.goto("/")
    page.locator(".system-item", has_text="Nintendo Entertainment System").first.click()
    page.get_by_text("Cobalt Harbour", exact=True).first.click()
    expect(page).to_have_url(re.compile(r"system=nes&game=.*Cobalt"))
    page.reload()
    expect(page.locator(".gd-heading", has_text="Cobalt Harbour")).to_be_visible()

    # The Console on a phone: a game picked on the list comes back picked, not open
    phone.goto("/console?system=nes&at=Cobalt%20Harbour.nes")
    expect(phone.locator(".console-columns.list-only")).to_be_visible()
    phone.get_by_text("Cobalt Harbour", exact=True).first.click()
    expect(phone).to_have_url(re.compile(r"game=.*Cobalt"))
    phone.reload()
    expect(phone.get_by_role("button", name="‹ Games")).to_be_visible()


def test_cockney_changes_the_words_but_not_the_games(page):
    page.goto("/?system=nes&game=./Cobalt%20Harbour.nes")
    page.evaluate("localStorage.setItem('retromanager.language', 'cockney')")
    page.reload()
    expect(page.locator(".rm-label", has_text="Lib'ry")).to_be_visible()
    expect(page.get_by_text("Who Made It")).not_to_have_count(0)
    expect(page.locator(".gd-heading", has_text="Cobalt Harbour")).to_be_visible()   # a game's name is its own
    assert page.evaluate("document.documentElement.lang") == "en-GB"
    page.evaluate("localStorage.setItem('retromanager.language', 'en')")
    page.reload()
    expect(page.locator(".rm-label", has_text="Library")).to_be_visible()


def test_the_sign_in_page_asks_an_admin_for_their_pin_then_goes_on(page, server):
    """login.js, with login on as the server would say (stood in for: the server's own is left as it is)."""
    me = {"success": True, "enabled": True, "profile": None, "role": None, "admin": False, "prefs": {}, "prefs_at": 0,
          "profiles": [{"name": "family", "role": "admin", "pin": True}, {"name": "guest", "role": "player"}]}
    page.route("**/api/accounts/me", lambda route: route.fulfill(json=me))
    tried = []

    def login(route):
        tried.append(json.loads(route.request.post_data))
        me.update(profile="family", role="admin", admin=True)          # (signed in, from now on)
        route.fulfill(json={"success": True})
    page.route("**/api/accounts/login", login)
    page.goto("/login?next=/stats")
    page.get_by_role("listitem").filter(has_text="family").click()
    expect(page.locator("#pin-form")).to_be_visible()
    expect(page.get_by_role("listitem").filter(has_text="guest")).to_be_hidden()
    page.fill("#pin", "1234")
    page.keyboard.press("Enter")
    page.wait_for_url(lambda url: urlparse(url).path == "/stats")   # (its own address ends in "next=/stats")
    assert tried == [{"profile": "family", "pin": "1234"}]


def test_the_library_columns_can_be_dragged_hidden_and_reset(page, phone):
    """src/library/columns.jsx: the lines between the Library's columns, Hide systems, and Settings' Reset."""
    page.goto("/")
    sidebar, games = page.locator(".sidebar"), page.locator(".game-list")
    expect(sidebar).to_be_visible()
    width = lambda el: round(el.bounding_box()["width"])
    assert width(sidebar) == 375 and width(games) == 500           # the usual widths, as before

    # Dragging the line after Systems makes it wider, and it's remembered
    line = page.get_by_role("separator", name="Resize the Systems column")
    box = line.bounding_box()
    x, y = box["x"] + box["width"] / 2, box["y"] + 200
    page.mouse.move(x, y)
    page.mouse.down()
    page.mouse.move(x + 60, y, steps=4)
    page.mouse.move(x + 100, y, steps=4)
    page.mouse.up()
    assert abs(width(sidebar) - 475) <= 2
    page.reload()
    expect(sidebar).to_be_visible()
    assert abs(width(sidebar) - 475) <= 2

    # The keys: an arrow moves the line, Enter (or a double-click) puts it back
    lines = page.get_by_role("separator", name="Resize the Games column")
    lines.focus()
    page.keyboard.press("ArrowRight")
    assert width(games) == 516
    page.keyboard.press("Shift+ArrowLeft")
    assert width(games) == 452
    page.keyboard.press("Enter")
    assert width(games) == 500
    line.dblclick()
    assert width(sidebar) == 375

    # Hide systems gives the games its room; Settings shows it again and resets the widths
    page.keyboard.press("Tab")
    page.get_by_role("button", name="Hide systems").click()
    expect(sidebar).to_be_hidden()
    expect(page.get_by_role("separator", name="Resize the Systems column")).to_have_count(0)
    assert games.bounding_box()["x"] < 5
    lines.focus()
    page.keyboard.press("ArrowRight")
    assert width(games) == 516
    page.goto("/?tool=settings")
    page.get_by_role("button", name="Reset columns").click()
    expect(page.get_by_text("Columns are back to their usual widths.")).to_be_visible()
    assert page.evaluate("localStorage.getItem('retromanager.columns')") is None
    page.get_by_role("button", name="Close", exact=True).last.click()
    expect(sidebar).to_be_visible()
    assert width(sidebar) == 375 and width(games) == 500

    # A phone shows one column at a time: nothing to drag, nothing to hide
    phone.goto("/")
    expect(phone.locator(".sidebar")).to_be_visible()
    expect(phone.get_by_role("separator")).to_have_count(0)
    expect(phone.get_by_role("button", name="Hide systems")).to_have_count(0)


CFG = 'cheevos_password = "secret"\nsavefiles_in_content_dir = "false"\nsort_savefiles_enable = "true"\nsort_savestates_enable = "false"\n'


def test_setup_fills_the_save_settings_from_a_chosen_or_pasted_retroarch_cfg_and_keeps_them_on_next(page, server):
    before = api(server, "/api/setup")["saves"]
    sent = []
    page.on("request", lambda r: sent.append(r.post_data or "") if "retroarch-cfg" in r.url else None)
    try:
        page.goto("/setup")
        expect(page.locator("#cfg-none")).to_contain_text("RETROARCH_DIR")
        page.locator("#cfg-upload").set_input_files({"name": "retroarch.cfg", "mimeType": "text/plain", "buffer": CFG.encode()})
        expect(page.locator("#cfg-notes")).to_contain_text("Saves are sorted by emulator")
        expect(page.locator("#save-sorting")).to_have_value("core")       # filled in below, not yet kept
        expect(page.locator("#state-sorting")).to_have_value("none")
        assert api(server, "/api/setup")["saves"] == before
        page.locator("#setup-next").click()
        expect(page.locator("#games")).to_be_visible()
        now = api(server, "/api/setup")["saves"]
        assert (now["sorting"], now["state_sorting"]) == ("core", "none")
        # Pasted, and something that isn't one
        page.goto("/setup")
        page.get_by_role("button", name="paste it").click()
        page.locator("#cfg-text").fill("hello")
        page.locator("#cfg-read").click()
        expect(page.locator("#cfg-notes")).to_contain_text("doesn't look like a retroarch.cfg")
        assert sent and not any("secret" in body for body in sent)   # passwords in it stay on the device
    finally:
        api(server, "/api/settings", {"values": {"save_location": "folders", "save_sorting": "system", "state_sorting": "same"}}, "PUT")


def test_setup_finds_retroarch_cfg_in_the_mounted_folder(page, demo):
    folder = demo / "retroarch"
    folder.mkdir()
    (folder / "retroarch.cfg").write_text(CFG)
    try:
        page.goto("/setup")
        expect(page.locator("#cfg-source")).to_have_text("retroarch.cfg says:")
        expect(page.locator("#cfg-notes")).to_contain_text("Saves are sorted by emulator")
        expect(page.locator("#save-sorting")).to_have_value("core")
    finally:
        (folder / "retroarch.cfg").unlink()
        folder.rmdir()


def test_setup_goes_through_its_five_steps_and_the_optional_ones_can_be_skipped(page, server):
    page.route("**/api/setup/done", lambda route: route.fulfill(json={"success": True}))   # (the demo isn't marked done)
    page.goto("/setup")
    page.get_by_text("Just a folder of games").click()
    expect(page.locator("#saves-box")).to_be_hidden()
    page.locator("#setup-next").click()
    expect(page.locator("#library-summary")).to_contain_text("Found")
    page.locator("#browse-roms").click()
    expect(page.locator("#tree")).to_contain_text("snes")
    page.locator("#browser-close").click()
    page.get_by_role("button", name="Next").click()
    page.locator("#services-skip").click()
    expect(page.locator("#multi-box")).to_be_hidden()          # off unless asked for
    page.locator("#multi").check()
    expect(page.locator("#multi-box")).to_be_visible()
    page.locator("#people-skip").click()
    expect(page.locator("#summary")).to_contain_text("Not using RetroArch")
    expect(page.locator("#summary")).to_contain_text("Everyone shares one set of saves")
