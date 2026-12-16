# LVGL Application UI

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![LVGL](https://img.shields.io/badge/LVGL-9.6-blue?style=for-the-badge)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![LVGL Docs](https://img.shields.io/badge/LVGL-Documentation-26A69A?style=for-the-badge)](https://docs.lvgl.io/9.6/)

</div>

This ESP-IDF component owns the SIBOS application screens and reusable LVGL widgets. It is registered as `lvgl_ui` through the root CMake `EXTRA_COMPONENT_DIRS` list.

## Responsibilities

- Creates the application UI through `lvgl_master_create()`.
- Owns dashboard, battery, charging/discharging, file manager, logged-user, and touch-test screens.
- Provides common navigation, status bar, top panel, Wi-Fi configuration, and layout widgets.
- Provides UI theme, language, and 12/24-hour time-format preferences.
- Provides RTC editor and temperature-source configuration panels.
- Consumes shared device data and sends device-owned operations through the corresponding manager/monitor APIs.

## Source layout

```text
lvgl_ui/
├── include/
│   ├── screens/                 # Public screen entry points
│   └── widgets/                 # Shared widgets and UI configuration APIs
└── src/
    ├── screens/                 # Screen implementations
    └── widgets/                 # Widget implementations
        └── top_panel/           # RTC and temperature-source panels
```

## Screen modules

| Screen | Header |
|---|---|
| Dashboard | `screens/dashboard_screen.h` |
| Battery | `screens/battery_screen.h` |
| Charging | `screens/charging_screen.h` |
| Discharging | `screens/discharging_screen.h` |
| File Manager | `screens/file_manager_screen.h` |
| Logged Users | `screens/logged_users_screen.h` |

## Shared widgets and preferences

- `navigation_sidebar`, `pull_tab`, and `status_bar` provide the application shell.
- `top_panel` and `top_panel_config` expose Wi-Fi, saved-network, RTC, and temperature-source configuration.
- `ui_language`, `ui_theme`, and `ui_time_format` own user-facing presentation preferences.
- `ui_components` provides reusable component styling and construction helpers.

## Battery and weather glyph test

Set `SIBOS_MACRO_LVGL_UI_ICON_GLYPH_TEST_MODE` to `1` in
`components/common/include/project_config.h` for the physical ESP32-S3, or
set `SIBOS_MACRO_QEMU_LVGL_UI_ICON_GLYPH_TEST_MODE` to `1` for QEMU. The
selected `SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE` cycles the sidebar battery
fill, MCU battery font symbols, sidebar Material weather glyphs, and
Weather-page Twemoji artwork once per second. Both switches default to `0`.
The timer callbacks run on LVGL's Core-1 timer loop.

## Core ownership

All LVGL object creation, mutation, timers, and event handling must run on the LVGL-owning Core 1 task. Do not call LVGL APIs from Core 0, Wi-Fi event callbacks, sensor driver callbacks, or ISRs.

Sensor and peripheral reads belong to the Core-0 device-monitor path. The UI should consume the published `device_data_snapshot_t` or submit an operation through the manager's thread-safe API rather than performing I²C/UART transactions in an LVGL callback.

## Dependencies

The component CMake file declares `lvgl`, `sensors`, `storage`, `wifi_manager`, `web_server`, `heap`, `esp_hw_support`, and `nvs_flash`.

## Validation notes

- [ ] Verify each screen in the physical display backend.
- [ ] Verify theme and language switching on every supported window.
- [ ] Verify display behavior with both actual and virtual presets.
- [ ] Verify UI callbacks never take ownership of Core-0 peripherals.
- [ ] Verify layouts at the configured display resolution.

## Related documentation

- [Display subsystem](../README.md)
- [Graphics/display port](../lvgl_graphics/README.md)
- [Main task architecture](../../../main/README.md)
- [Graphics tests](../../../tests/graphics/README.md)
