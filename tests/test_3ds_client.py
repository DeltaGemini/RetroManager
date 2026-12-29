"""
The 3DS app's portable code (3ds/source/core: JSON, the API client, fetching
with resume, settings) compiled for this machine and run against the real
backend and the throwaway library from conftest.py. What only the 3DS has (the
screens, its HTTP service, pictures) is built by CI with devkitARM instead.
"""

import hashlib
import json
import shutil
import subprocess
import threading
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "3ds"


@pytest.mark.skipif(not shutil.which("gcc"), reason="needs a C compiler")
def test_the_3ds_apps_core_works_against_the_server(tmp_path, root):
    from werkzeug.serving import make_server

    from backend.app import app

    binary = tmp_path / "host_client"
    sources = [*(APP / "source/core").glob("*.c"), APP / "tests/http_host.c", APP / "tests/fs_host.c", APP / "tests/host_client.c"]
    build = subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(APP / "source/core"),
                            *map(str, sources), "-o", str(binary)], capture_output=True, text=True)
    assert build.returncode == 0, build.stderr

    server = make_server("127.0.0.1", 0, app, threaded=True)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        scratch = tmp_path / "card"
        scratch.mkdir()
        base = [str(binary), f"http://127.0.0.1:{server.server_port}", str(scratch)]
        run = subprocess.run(base, capture_output=True, text=True, timeout=120)
        assert run.returncode == 0, run.stdout + run.stderr
        # a server that has 3DS builds to offer (the files the release puts in app/3ds/)
        from backend.core import FRONTEND_DIR
        folder = Path(FRONTEND_DIR) / "app" / "3ds"
        folder.mkdir(parents=True, exist_ok=True)
        try:
            cia = b"CIADATA" + bytes(range(256)) * 400
            (folder / "RetroManager3DS.cia").write_bytes(cia)
            (folder / "RetroManager3DS.3dsx").write_bytes(b"3DSXDATA")
            (folder / "version.json").write_text(json.dumps({"name": "9.9.9",
                "cia": {"size": len(cia), "sha256": hashlib.sha256(cia).hexdigest()},
                "3dsx": {"size": 8, "sha256": "0" * 64}}))
            second = tmp_path / "card2"
            second.mkdir()
            run = subprocess.run([*base[:2], str(second), "with-builds"], capture_output=True, text=True, timeout=120)
        finally:
            shutil.rmtree(folder, ignore_errors=True)
    finally:
        server.shutdown()
    assert run.returncode == 0, run.stdout + run.stderr
    assert "OK" in run.stdout


def test_every_system_the_3ds_app_shows_by_default_has_a_tile_picture():
    """The app's Console view fetches /tiles3ds/<folder>.jpg (tools/make_3ds_tiles.py) for each system tile."""
    table = (APP / "source/core/sysinfo.c").read_text()
    for line in table.splitlines():
        if line.strip().startswith('{ "') and ", 1 } }" in line:
            for folder in line.split('"')[1].split():
                if folder in ("n3ds", "dsi", "tg16", "supergrafx", "sms", "ps1", "sfc", "genesis", "famicom", "ngc"):
                    continue   # folder names the server may use; the web tiles are under the main one
                assert (ROOT / "frontend" / "tiles3ds" / f"{folder}.jpg").is_file(), folder
