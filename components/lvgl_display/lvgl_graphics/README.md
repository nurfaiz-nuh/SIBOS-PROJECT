# LVGL Graphics and Display Port

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![LVGL](https://img.shields.io/badge/LVGL-9.6-blue?style=for-the-badge)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

This ESP-IDF component owns the LVGL display-port integration. It supports the physical LovyanGFX backend and the virtual QEMU RGB display backend.

## Backends

| Kconfig selection | Purpose |
|---|---|
| `CONFIG_DISPLAY_PORT_BACKEND_LGFX` | Physical ILI9341 display and XPT2046 touch through LovyanGFX |
| `CONFIG_DISPLAY_PORT_BACKEND_QEMU` | Virtual RGB panel for QEMU |
| `CONFIG_DISPLAY_PORT_BACKEND_NONE` | No active display backend |

Backend and panel dimensions are selected under the **Display port** Kconfig menu. Physical signal assignments must come from `components/common/include/board_config.h`; do not add a second copy of the board pin map here.

## Responsibilities

- Initializes the LVGL display port and connects the selected hardware/software backend.
- Configures draw-buffer count, buffer lines, memory region, render mode, rotation, and touch support.
- Provides QEMU display and mouse-input support.
- Provides optional display performance profiling and color calibration.
- Integrates the ESP32-S3 LVGL software-rendering SIMD shim/assembly patch when the managed LVGL port is present and the target is ESP32-S3.
- Provides the LVGL/LovyanGFX configuration header and adapter implementation.

## Source layout

```text
lvgl_graphics/
├── include/       # Display port, buffer, profiler, and adapter interfaces
├── src/           # Backend adapters and buffer initialization
├── Kconfig        # Display backend and rendering options
└── CMakeLists.txt
```

## Important configuration

- `DISPLAY_PORT_H_RES` and `DISPLAY_PORT_V_RES` define the display dimensions.
- `DISPLAY_PORT_COLOR_FORMAT` selects RGB565 or the high-color path.
- `DISPLAY_PORT_BUFFERING` selects legacy or optimized buffering.
- The physical backend can enable per-channel RGB calibration.
- The Core-1 task currently supplies its runtime buffer count/line configuration to `display_port_init()`.

See `Kconfig` for the complete option list and defaults.

## Memory and task ownership

Display initialization and LVGL execution are performed by `core1_task` on Core 1. The selected backend allocates buffers according to the configured memory policy (the current Core-1 setup requests PSRAM and partial rendering). Keep LVGL and display callbacks on the LVGL-owning task/core unless the port explicitly provides a thread-safe mechanism.

## Board-specific notes

The board pin map is maintained in `components/common/include/board_config.h`. The ILI9341 backlight is mapped to `BOARD_LCD_BL` (GPIO3) and is driven directly as an active-high output: HIGH enables the backlight and LOW disables it during display sleep. The DS18B20 data line is mapped separately to `BOARD_DALLAS_SENSE` (GPIO0).

## Validation

- [ ] Physical ILI9341 initialization and flush.
- [ ] XPT2046 touch coordinates and orientation.
- [ ] QEMU display startup and mouse input.
- [ ] RGB565/high-color paths.
- [ ] Legacy/optimized buffer modes.
- [ ] Core-1-only LVGL ownership.
- [ ] SIMD-enabled build for ESP32-S3.

## Related documentation

- [Display subsystem index](../README.md)
- [LVGL application UI](../lvgl_ui/README.md)
- [Graphics tests](../../../tests/graphics/README.md)
- [Host-side QEMU tools](../../../tools/README.md)
