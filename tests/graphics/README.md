# LVGL Graphics Tests

<div align="center">

![Status](https://img.shields.io/badge/Status-Optional%20Tests-blue?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-Verified-brightgreen?style=for-the-badge)
![LVGL](https://img.shields.io/badge/LVGL-9.6-blue?style=for-the-badge)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![LVGL Docs](https://img.shields.io/badge/LVGL-Documentation-26A69A?style=for-the-badge)](https://docs.lvgl.io/9.6/)

</div>

This optional ESP-IDF component provides standalone display, pointer and font tests. It is registered by the root project's CMake file and selected through the **Graphics test suite** Kconfig menu.

## Included tests

| Test | Header | Purpose |
|---|---|---|
| Color bars | `color_test.h` | Verify rendered color channels and display output |
| Light grayscale | `grayscale_test.h` | Inspect neutral mid-to-near-white steps |
| Dark grayscale | `dark_grayscale_test.h` | Inspect dark-grey steps down to black |
| Cursor | `cursor_test.h` | Verify pointer/cursor tracking |
| Inter font comparison | `font_test.h` | Compare 7 sizes × 4 Inter weights on the active display |

The Inter comparison screen shows Regular 400, Medium 500, Semibold 600 and Bold 700 at 8, 10, 12, 14, 16, 20 and 24 px.

## Enable the suite

Open menuconfig for the selected project configuration and enable:

- **Build LVGL graphics tests** — `CONFIG_GRAPHICS_TESTS_ENABLE`
- Select the individual color, grayscale, and cursor tests.
- **Open the graphics test menu on Core 1 at startup** — `CONFIG_GRAPHICS_TESTS_AUTO_START`

When auto-start is enabled, the graphics launcher replaces the regular application UI. Otherwise, it can be launched manually after the display is initialized:

```c
graphics_tests_start(display);
```

## Runtime rules

- Start tests only after `display_port_init()` has returned a valid LVGL display.
- All LVGL operations belong on the LVGL-owning Core 1 task.
- Test screens use the active display resolution instead of hard-coded panel dimensions.
- Delete test-owned timers when leaving a screen; the Back action returns to the launcher.

## Font component

Generated Inter fonts live in `components/custom_fonts/`. The component includes the original static TTF inputs, SIL Open Font License, reproducible `lv_font_conv` script, generated LVGL C files and a small lookup API. See [Custom fonts](../../components/custom_fonts/README.md) for conversion and usage instructions.

## Build integration

The test component is registered as `graphics` from the root CMake `EXTRA_COMPONENT_DIRS`. Test source selection is controlled by Kconfig; it is not a separate firmware project. The font test is included whenever the graphics test suite is enabled.

## Validation

- [x] Actual ESP32-S3 build.
- [x] Virtual/QEMU build.
- [ ] Font comparison screen on the physical panel.
- [ ] Font comparison screen in QEMU.
- [ ] Cursor tracking with the selected input backend.
- [ ] Correct return/navigation and timer cleanup.

## Related documentation

- [Parent test index](../README.md)
- [Custom fonts](../../components/custom_fonts/README.md)
- [LVGL UI](../../components/lvgl_display/lvgl_ui/README.md)
- [Display port](../../components/lvgl_display/lvgl_graphics/README.md)
