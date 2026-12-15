#!/usr/bin/env python3
"""Generate embedded LVGL ARGB8888 C descriptors from local Twemoji PNG files."""
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "assets" / "twemoji" / "weather"
OUTPUT = ROOT / "src" / "widgets" / "weather_twemoji.c"
NAMES = ("sun", "partly_cloudy", "cloud", "fog", "drizzle", "rain",
         "snow", "thunderstorm", "moon", "sunrise", "sunset")
SIZE = 32

lines = [
    '#include "widgets/weather_twemoji.h"',
    "",
]
for name in NAMES:
    path = SOURCE / f"{name}.png"
    image = Image.open(path).convert("RGBA").resize((SIZE, SIZE), Image.Resampling.LANCZOS)
    rgba = image.tobytes()
    bgra = bytearray()
    for i in range(0, len(rgba), 4):
        r, g, b, a = rgba[i:i + 4]
        bgra.extend((b, g, r, a))
    ident = f"weather_twemoji_{name}"
    lines.append(f"static const uint8_t {ident}_data[] = {{")
    for i in range(0, len(bgra), 16):
        lines.append("    " + ", ".join(f"0x{x:02X}" for x in bgra[i:i + 16]) + ",")
    lines.extend([
        "};",
        f"const lv_image_dsc_t {ident} = {{",
        "    .header = {",
        "        .magic = LV_IMAGE_HEADER_MAGIC,",
        "        .cf = LV_COLOR_FORMAT_ARGB8888,",
        f"        .w = {SIZE}, .h = {SIZE}, .stride = {SIZE * 4},",
        "    },",
        f"    .data_size = sizeof({ident}_data),",
        f"    .data = {ident}_data,",
        "};",
        "",
    ])
OUTPUT.parent.mkdir(parents=True, exist_ok=True)
OUTPUT.write_text("\n".join(lines), encoding="utf-8")
print(f"Wrote {OUTPUT} ({OUTPUT.stat().st_size} bytes, {len(NAMES)} images)")
