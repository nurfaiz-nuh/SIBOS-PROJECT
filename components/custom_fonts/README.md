# Custom Inter, Material Symbols and terminal fonts

This ESP-IDF component contains generated LVGL bitmap fonts used by the
application UI.

## Included variants

- Inter: 8, 10, 12, 14, 16, 20 and 24 px; Regular, Medium, Semibold and Bold.
- Material Symbols Rounded: weather and humidity subsets, the 20 px
  `terminal` glyph (U+EB8E), the filled `groups` / `terminal_2`
  sidebar glyphs, and the filled `memory` sidebar glyph (U+E322).
- Material Symbols Sharp: filled `folder_open` (U+E2C8), rasterized at
  20 px with 1 bit per pixel to match the web dashboard's File Lists icon.
- Terminal text: 9 px DejaVu Sans Mono, embedded for the web terminal's
  `ui-monospace, SFMono-Regular, Menlo, monospace` fallback stack.

The terminal's generic monospace match on the development Linux system is
DejaVu Sans Mono. Its bitmap font is generated from the bundled TTF asset so
the LVGL terminal has fixed-width glyphs without depending on fonts installed
on the device.

Generated LVGL C files are committed with their source assets. Firmware builds
do not need Node.js or font converters.

## Use from C

Include `custom_fonts.h` and request an exact size/weight or one of the
special-purpose fonts:

```c
#include "custom_fonts.h"

lv_obj_set_style_text_font(label,
                           custom_font_get(14, CUSTOM_FONT_WEIGHT_MEDIUM),
                           0);

lv_obj_set_style_text_font(terminal_label,
                           custom_font_get_terminal_monospace(),
                           0);

lv_obj_set_style_text_font(icon_label,
                           custom_font_get_material_terminal(),
                           0);

lv_obj_set_style_text_font(file_lists_icon,
                           custom_font_get_material_folder_open(),
                           0);
```

## Regenerate fonts

The development machine uses `lv_font_conv` for bitmap conversion. The Inter
font generator is in `tools/generate_fonts.sh`. The terminal fonts can be
regenerated with these commands from the project root:

```bash
lv_font_conv --font components/custom_fonts/assets/MaterialSymbolsRounded-terminal.ttf \
  --range 0xEB8E --size 20 --bpp 4 --no-compress --format lvgl \
  --lv-font-name material_symbols_terminal_20 --lv-include lvgl.h \
  --output components/custom_fonts/src/material_symbols_terminal_20.c

lv_font_conv --font components/custom_fonts/assets/MaterialSymbolsRounded-memory-20-700-filled.ttf \
  --range 0xE322 --size 20 --bpp 4 --no-compress --format lvgl \
  --lv-font-name material_symbols_memory_20 --lv-include lvgl.h \
  --output components/custom_fonts/src/material_symbols_memory_20.c

lv_font_conv --font components/custom_fonts/assets/DejaVuSansMono.ttf \
  --range '0x20-0x7E,0xA0-0xFF,0x2013-0x2014,0x2018-0x201D,0x2022,0x2026,0x20AC' \
  --size 9 --bpp 4 --no-compress --format lvgl \
  --lv-font-name terminal_monospace_09 --lv-include lvgl.h \
  --output components/custom_fonts/src/terminal_monospace_09.c
```

## Licenses

- Inter: SIL Open Font License 1.1, see `assets/Inter-LICENSE.txt`.
- Material Symbols Rounded: Apache License 2.0, see
  `assets/MATERIAL_SYMBOLS_LICENSE.txt`.
- DejaVu Sans Mono: Bitstream Vera/DejaVu license, see
  `assets/DEJAVU_SANS_MONO_LICENSE.txt`.
