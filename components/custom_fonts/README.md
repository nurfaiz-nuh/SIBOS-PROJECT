# Custom Inter fonts

This ESP-IDF component contains generated LVGL bitmap fonts based on the
official Inter 4.1 static TTF family.

## Included variants

- Sizes: 8, 10, 12, 14, 16, 20 and 24 px
- Weights: Regular 400, Medium 500, Semibold 600 and Bold 700
- Raster format: LVGL C source, 4 bits per pixel
- Character coverage:
  - Basic Latin: U+0020–U+007E
  - Latin-1 Supplement: U+00A0–U+00FF
  - En dash/em dash, curly quotes, bullet, ellipsis and euro sign

The generated C files are committed alongside the original TTF inputs so
firmware builds do not need Node.js or the converter installed.

## Use from C

Include `custom_fonts.h` and request an exact size/weight:

```c
#include "custom_fonts.h"

lv_obj_set_style_text_font(label,
                           custom_font_get(14, CUSTOM_FONT_WEIGHT_MEDIUM),
                           0);
```

The function returns NULL for an unsupported size or weight.

## Regenerate the font sources

The development machine uses Node.js 24.11.1 and npm 11.6.2 for the
`lv_font_conv` CLI:

```bash
source ~/.nvm/nvm.sh
nvm use 24.11.1
lv_font_conv --version
components/custom_fonts/tools/generate_fonts.sh
```

The generator reads the four static TTF files in `assets/` and recreates
all 28 generated C files in `src/`. The generated files use LVGL's
compressed 4-bpp bitmap format and retain kerning data.

## License

Inter is distributed under the SIL Open Font License 1.1. See
`assets/Inter-LICENSE.txt`.
