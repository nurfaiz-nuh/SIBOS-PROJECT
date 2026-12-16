#!/usr/bin/env python3
"""Build a local static preview from the modular website sources."""
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parent
OUT = ROOT / "preview"

CSS = [
    "css/fontawesome.css",
    "css/base-dashboard.css",
    "css/clients-storage.css",
    "css/theme-components.css",
    "css/accounts.css",
    "css/terminal-storage.css",
    "css/weather.css",
]
JS = [
    "js/core.js",
    "js/weather.js",
    "js/dashboard.js",
    "js/storage.js",
    "js/clients.js",
    "js/accounts.js",
    "js/controls-auth.js",
    "js/terminal.js",
    "js/app.js",
]

if OUT.exists():
    shutil.rmtree(OUT)
(OUT / "css").mkdir(parents=True)
(OUT / "js").mkdir(parents=True)
shutil.copy2(ROOT / "index.html", OUT / "index.html")
preview_index = OUT / "index.html"
preview_html = preview_index.read_text()
preview_html = preview_html.replace(
    '<html lang="en" data-theme="dark">',
    '<html lang="en" data-theme="dark" data-static-demo="true">',
    1,
)
preview_index.write_text(preview_html)
shutil.copy2(ROOT / "favicon.png", OUT / "favicon.png")
(OUT / "webfonts").mkdir(parents=True)
shutil.copy2(ROOT / "webfonts/fa-solid-900.woff2",
             OUT / "webfonts/fa-solid-900-v2.woff2")
shutil.copy2(ROOT / "webfonts/FONT-AWESOME-LICENSE.txt",
             OUT / "webfonts/FONT-AWESOME-LICENSE.txt")

(OUT / "css/style.css").write_text(
    "".join((ROOT / path).read_text() for path in CSS)
)
(OUT / "js/app.js").write_text(
    "(() => {\n"
    + "".join((ROOT / path).read_text() for path in JS)
    + "})();\n"
)
print(f"Static preview generated at: {OUT}")
