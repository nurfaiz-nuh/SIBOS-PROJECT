# common

<div align="center">

![Status](https://img.shields.io/badge/Status-Implemented-success?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-Verified-success?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

Shared definitions and project-wide configuration helpers used across the firmware.

## Responsibilities and files

| File | Responsibility |
|---|---|
| `include/board_config.h` | Single source of truth for the ESP32-S3 (Goouuu Tech N16R8) GPIO and bus pin map |
| `Kconfig` | Project-wide master gate for optional application feature groups |
| include/project_config.h | Ordinary editable C-macro settings and effective SIBOS_CFG_* definitions |
| include/project_build_config.h | Macro-mode options that alter component/source selection |
| cmake/project_config.cmake | CMake bridge for build-structure options and Kconfig source selection |

Keep cross-component definitions here. Feature-specific settings and implementation code should remain with their owning component.

## Configuration architecture

SIBOS supports **two alternative sources of truth** for project-owned application configuration. Select exactly one in components/common/include/project_config.h:

- **Kconfig mode** (SIBOS_CONFIG_SOURCE_KCONFIG) uses the selected sdkconfig values managed by idf.py menuconfig. This remains the default.
- **Macro mode** (SIBOS_CONFIG_SOURCE_MACROS) uses two coordinated headers: project_config.h contains ordinary compile-time/application settings, while project_build_config.h contains options that change component/source selection. It does not merge values with Kconfig: these macro headers supply the complete SIBOS application configuration.

To switch sources, change the SIBOS_CONFIG_SOURCE definition near the top of project_config.h to either SIBOS_CONFIG_SOURCE_KCONFIG or SIBOS_CONFIG_SOURCE_MACROS.

### Macro groups

The configuration headers mirror project-owned application options from the component Kconfig files. They are grouped by subsystem so quick changes are easy to find:

| Configuration group | Options |
|---|---|
| Build-structure options (project_build_config.h) | Master optional-application feature gate, display-only mode, optional device drivers, Wi-Fi/web-server inclusion, and test-suite source selection |
| Compile-time/application options (project_config.h) | Display pixel format, calibration, RGB gains, gamma, theme, board behavior, polling/retry values, Wi-Fi runtime settings and other tuning values |
| Display pixel format | RGB565 (16-bit) or high-color (physical RGB888 draw buffer to RGB666 ILI9341 output; QEMU ARGB8888) for `*_test` presets |
| Board control | Control enable, buzzer/switch polarity, switch pull mode, debounce, beep duration |
| Sensors and peripherals | Device monitor, polling/retry policy, INA226, DS3231, temperature sensors, SD, PZEM |
| Wi-Fi manager | Radio mode, startup diagnostics, AP SSID/password, timezone |
| HTTP web server | Enable, port, HTTP task stack |
| Battery/weather icon tests | Physical LVGL UI and embedded web-server gallery switches, plus an independent QEMU LVGL switch, in project_config.h; the standalone website preview has its own JavaScript-only switch |
| Graphics test suite | Source-selection switches live in project_build_config.h; runtime/test behavior settings remain in project_config.h |
| Terminal device test suite | Source-selection switches live in project_build_config.h; USB Serial/JTAG behavior and polling values remain in project_config.h |
| ILI9341 light-theme palette | Physical-display background, panel, border, muted text, switch knob and chart-grid RGB888 colors (C-macros for `*_test`; Kconfig for other presets) |

The macro values are initialized to the project's current actual_last application settings. The AP password macro is intentionally empty: in macro mode this keeps the Wi-Fi manager's existing generated-and-NVS-persisted per-device password behavior rather than putting a credential in source control.

### Effective configuration interface

Application C/C++ code consumes the selected values through SIBOS_CFG_* macros. For example:

    #include "project_config.h"

    #if SIBOS_CFG_CONTROL_MANAGER_ENABLE
        /* Board-control implementation */
    #endif

    #if SIBOS_CFG_GRAPHICS_TESTS_ENABLE
        /* Graphics test suite */
    #endif

    const unsigned poll_interval_ms = SIBOS_CFG_DEVICES_POLL_INTERVAL_MS;

Do not use the project's raw CONFIG_* symbols directly in application code for options mirrored by this header. SIBOS_CFG_* resolves to either the generated Kconfig value or the corresponding SIBOS_MACRO_* value, and applies the same master/dependency gates in either mode. It also validates mutually exclusive choices such as buzzer polarity and Wi-Fi radio mode.

### CMake integration

The file components/common/cmake/project_config.cmake provides the sibos_config_get() helper to component CMakeLists files. In Kconfig mode it reads CONFIG_* values. In macro mode it reads only the build-structure options from components/common/include/project_build_config.h. This keeps CMake source/dependency selection synchronized with the C/C++ configuration without making ordinary tuning changes trigger regeneration.

Only project_build_config.h is a project-owned CMake configure dependency. Changes to its feature/source-selection options can cause CMake to regenerate the component source lists. Ordinary values in project_config.h (display gains, gamma, theme, timeouts, polling intervals, logging and similar settings) are read by the compiler and should trigger only normal incremental compilation and linking. The selected SIBOS_CONFIG_SOURCE remains a CMake preset choice.

When changing an option that genuinely adds/removes a source file or dependency, edit the corresponding build-structure option in project_build_config.h for macro-mode presets, or use the owning Kconfig option for Kconfig-mode presets.

### Settings intentionally kept in Kconfig

The following are build/preset selections and remain exclusively in Kconfig:

- `SIBOS_DISPLAY_STARTUP_EARLY`: start the QEMU display/UI task before optional services when Wi-Fi and physical-device monitoring are disabled.
- Display backend selection: no display, QEMU virtual panel, or physical ILI9341/LovyanGFX.
- Display buffering strategy: Legacy versus Optimized.
- The remaining DISPLAY_PORT_* panel, color-format, resolution and calibration settings.
- WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS, which is specifically for virtual/QEMU builds.
- ESP-IDF and managed-component configuration, including options required by SIBOS features (for example ESP_TIMER_IN_IRAM, FREERTOS_IN_IRAM, and ESP_CONSOLE_USB_SERIAL_JTAG).

Macro mode does not redefine ESP-IDF's generated CONFIG_* symbols and cannot replace SDK-level Kconfig settings. If a macro enables a SIBOS feature that requires a specific ESP-IDF option, the build checks that the required SDK option is already enabled through Kconfig and reports a clear error otherwise.

### How the Kconfig path still works

Each component retains ownership of its option definitions, types, ranges, choices and dependencies in its root Kconfig. In Kconfig mode, idf.py menuconfig updates the selected build's sdkconfig; ESP-IDF then generates the C/C++ and CMake configuration outputs. In macro mode, the central header provides the corresponding SIBOS application values instead.

The project's sdkconfig.defaults and sdkconfig_presets/ files continue to provide initial defaults for build presets. The display/preset separation is not controlled by the macro file.

## Where to change hardware configuration

- **GPIO number / wiring assignment:** edit `include/board_config.h`. Keep each physical signal declared there once.
- **Electrical behavior:** use the selected configuration source: the corresponding SIBOS_MACRO_* definition in macro mode, or the owning component's Kconfig option in Kconfig mode. For example, buzzer polarity and switch pull-up/pull-down belong to board control, not the board pin map.
- **Whole optional application feature group or a subsystem/device:** use the corresponding SIBOS_MACRO_* option in macro mode, or the owning component's menu in Kconfig mode.
- **Display backend, physical/virtual preset, and buffering strategy:** always use the selected preset and Kconfig.

This separation keeps physical wiring, build-time feature selection, and runtime behavior configuration independent.

## Design rules

- Do not duplicate settings as unrelated #define defaults in application source files. Use the central SIBOS_MACRO_* table and consume only SIBOS_CFG_* in application code.
- Do not redefine ESP-IDF-generated CONFIG_* macros. sdkconfig.h and sdkconfig.cmake are generated outputs.
- Do not move component-specific Kconfig option definitions into common; retain ownership in the component that implements them. The central header mirrors their application-level values without relocating their Kconfig definitions.
- Use `board_config.h` for pin identities, not for electrical polarity or feature enablement.
- Keep the project-wide Kconfig gate limited to optional application feature groups. Core display/backend selection remains in the display component.
- Components should retain safe disabled behavior (such as a stub API) where other components still depend on their public interface.

## Related documentation

- [Board control and electrical I/O options](../control/README.md)
- [Sensor and peripheral configuration](../sensors/README.md)
- [Wi-Fi manager](../wifi_manager/README.md)
- [HTTP server](../web_server/README.md)
