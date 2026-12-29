"""
Makes the pictures the 3DS app puts on its system tiles: frontend/tiles/*.svg (the Console page's tiles) without their
writing, as small JPEGs in frontend/tiles3ds/ (the 3DS has no SVG, and draws the name itself). Needs Playwright with Chromium.

    python tools/make_3ds_tiles.py            # RM_BROWSER=/path/to/chrome if Playwright has none
"""
import os
import re
import sys
import urllib.parse
from pathlib import Path

from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parent.parent
SIZE = 128   # the app draws them at about 76 pixels; the 3DS's texture sizes are powers of two

out = ROOT / "frontend" / "tiles3ds"
out.mkdir(exist_ok=True)
with sync_playwright() as p:
    browser = p.chromium.launch(executable_path=os.environ.get("RM_BROWSER") or None)
    page = browser.new_page(viewport={"width": SIZE, "height": SIZE}, device_scale_factor=1)
    for svg in sorted((ROOT / "frontend" / "tiles").glob("*.svg")):
        if svg.stem.startswith(("auto-", "custom-")):   # the Console page's own list tiles, not systems
            continue
        text = re.sub(r"<text\b.*?</text>", "", svg.read_text(encoding="utf-8"), flags=re.S)
        page.set_content(f'<body style="margin:0;background:#000"><img style="width:{SIZE}px;height:{SIZE}px;display:block" '
                         f'src="data:image/svg+xml;utf8,{urllib.parse.quote(text)}"></body>')
        page.wait_for_function("document.images[0].complete")
        page.screenshot(path=str(out / f"{svg.stem}.jpg"), type="jpeg", quality=86)
    browser.close()
print(f"{len(list(out.glob('*.jpg')))} pictures in {out}", file=sys.stderr)
