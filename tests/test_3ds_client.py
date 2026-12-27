"""
The 3DS app's portable code (3ds/source/core: JSON, the API client, fetching
with resume, settings) compiled for this machine and run against the real
backend and the throwaway library from conftest.py. What only the 3DS has (the
screens, its HTTP service, pictures) is built by CI with devkitARM instead.
"""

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
        run = subprocess.run([str(binary), f"http://127.0.0.1:{server.server_port}", str(scratch)], capture_output=True, text=True, timeout=120)
    finally:
        server.shutdown()
    assert run.returncode == 0, run.stdout + run.stderr
    assert "OK" in run.stdout
