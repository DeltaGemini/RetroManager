"""EmulationStation-style libraries (Batocera, RetroPie, EmuDeck): pictures and
videos kept beside the games, with "./images/..." paths in gamelist.xml, or no
gamelist at all."""

import shutil

import pytest

PNG = b"\x89PNG\r\n\x1a\n" + b"\0" * 32


@pytest.fixture()
def es_system(root):
    folder = root / "roms" / "nes"
    (folder / "images").mkdir(parents=True)
    (folder / "videos").mkdir()
    (folder / "Alpha (USA).nes").write_bytes(b"\x05" * 64)
    (folder / "Beta.nes").write_bytes(b"\x06" * 64)
    (folder / "images" / "Alpha (USA)-image.png").write_bytes(PNG)
    (folder / "images" / "Alpha (USA)-thumb.png").write_bytes(PNG)
    (folder / "videos" / "Alpha (USA)-video.mp4").write_bytes(b"\0" * 32)
    (folder / "images" / "Beta.png").write_bytes(PNG)
    (folder / "gamelist.xml").write_text(
        "<gameList><game><path>./Alpha (USA).nes</path><name>Alpha</name>"
        "<image>./images/Alpha (USA)-image.png</image>"
        "<thumbnail>./images/Alpha (USA)-thumb.png</thumbnail>"
        "<video>./videos/Alpha (USA)-video.mp4</video></game></gameList>")
    yield folder
    shutil.rmtree(folder)


def _games(client):
    return {g["name"]: g for g in client.get("/api/systems/nes/games").get_json()["games"]}


def test_gamelist_media_beside_the_games_is_shown_and_served(client, es_system):
    games = _games(client)
    alpha = games["Alpha"]
    assert alpha["image"] == "nes/images/Alpha (USA)-image.png"
    assert alpha["video"] == "nes/videos/Alpha (USA)-video.mp4"
    assert client.get("/api/media/" + alpha["image"]).status_code == 200
    assert client.get("/api/media/" + alpha["video"]).status_code == 200


def test_games_with_no_gamelist_entry_find_media_beside_them(client, es_system):
    beta = next(g for n, g in _games(client).items() if n.startswith("Beta"))
    assert beta["images"] == "nes/images/Beta.png"
    assert client.get("/api/media/" + beta["images"]).status_code == 200


def test_media_beside_the_games_is_not_offered_for_cleanup(client, es_system):
    from backend.core import scanner
    assert "images" not in scanner.media_index("nes").folders
    assert "images" in scanner.media_index("nes", beside_roms=True).folders


def test_no_path_traversal_through_the_roms_folder(client, es_system):
    assert client.get("/api/media/nes/images/..%2F..%2Fnes%2FBeta.nes").status_code in (400, 403, 404)
