# RetroManager: notes for Claude

Retro ROM library manager. Python backend (backend/, app made in core.py), plain-JS pages (frontend/),
Android phone app (android/). Repo is PUBLIC: no personal data, ever.

## Map
- backend/core.py (app) + backend/routes/: API. scanner/importer/scraper*: library and metadata.
- frontend/*.html + frontend/common/: pages. Themes = entry in frontend/common/theme.js +
  html:root[data-palette] block in header.css (+ optional style in backend/logo_tiles.py).
  GameManager copies themes: keep both in step.
- 3ds/: Nintendo 3DS homebrew app (C, devkitARM). source/core is portable C (JSON, API client, fetch), tested on the desktop by
  tests/test_3ds_client.py; source/platform and ui.c are 3DS-only, built by CI (3ds/Makefile). Never writes saves or overwrites files. Version = release tag via `make APP_VERSION=` ("dev" otherwise, never self-updates); release.yml puts builds in frontend/app/3ds/ for the server to offer.
- android/: phone app. Decide.java logic tested by android/test.sh.

## Check your work
    pip install -r backend/requirements.txt pytest playwright ruff   # blinker may need --ignore-installed
    ruff check .
    python -m pytest tests -q --ignore=tests/e2e     # fast; or one file while iterating
Browser tests need unpkg/jsdelivr, which cloud sessions can't reach. Build the pages first, in a copy:
    repo=$PWD; build=$(mktemp -d); copy=$(mktemp -d); cp tools/build_frontend.js $build/
    (cd $build && npm i --no-save $(cat $repo/tools/frontend-build-packages.txt))
    cp -r backend frontend tests tools ruff.toml $copy/ && node $build/build_frontend.js $copy/frontend
    cd $copy && RM_BROWSER=$(ls /opt/pw-browsers/chromium-*/chrome-linux64/chrome) python -m pytest tests/e2e -q
Save folder layouts: tests/test_retroarch_layouts.py checks every RetroArch sorting option; add a case there when changing saves.py.

## Releases
- CHANGELOG.md: add to "## Unreleased"; at release rename it "## X.Y.Z (date)". No version elsewhere.
- A release = tag vX.Y.Z. release.yml builds and signs the phone app in CI (android-release environment secrets, docs/phone.md),
  reusing the last app if android/ is unchanged. Cloud sessions can't tag: merge the changelog PR, give the owner the tag command.
- release.yml publishes the changelog section. Don't write separate release-notes files.
