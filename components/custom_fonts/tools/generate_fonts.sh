#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ASSETS="${ROOT}/assets"
OUTPUT="${ROOT}/src"

if ! command -v lv_font_conv >/dev/null 2>&1; then
    echo "lv_font_conv was not found in PATH." >&2
    echo "Run: source \"${HOME}/.nvm/nvm.sh\" && nvm use 24.11.1" >&2
    exit 1
fi

sizes=(8 10 12 14 16 20 24)
weights=(400 500 600 700)
fonts=(
    "${ASSETS}/Inter-Regular.ttf"
    "${ASSETS}/Inter-Medium.ttf"
    "${ASSETS}/Inter-SemiBold.ttf"
    "${ASSETS}/Inter-Bold.ttf"
)
ranges='0x20-0x7E,0xA0-0xFF,0x2013-0x2014,0x2018-0x201D,0x2022,0x2026,0x20AC'

for size in "${sizes[@]}"; do
    printf -v size_id '%02d' "${size}"

    # Keep LVGL's private-use symbol glyphs available through Inter's fallback.
    # The project enables Montserrat 8/10/12/16 in every supported preset.
    case "${size}" in
        8|10|12|16) fallback_size="${size}" ;;
        14) fallback_size=12 ;;
        20|24) fallback_size=16 ;;
    esac

    for index in "${!weights[@]}"; do
        weight="${weights[$index]}"
        font="${fonts[$index]}"
        name="inter_${size_id}_${weight}"
        output="${OUTPUT}/${name}.c"

        echo "Generating ${name}..."
        lv_font_conv \
            --font "${font}" \
            --range "${ranges}" \
            --size "${size}" \
            --bpp 4 \
            --no-compress \
            --format lvgl \
            --lv-font-name "${name}" \
            --lv-include lvgl.h \
            --output "${output}"

        sed -i "s/\.fallback = NULL,/\.fallback = \\&lv_font_montserrat_${fallback_size},/" "${output}"
    done
done

echo "Generated ${#sizes[@]} sizes x ${#weights[@]} weights in ${OUTPUT}."
