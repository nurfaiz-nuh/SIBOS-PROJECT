# Firmware Components

<div align="center">

![Status](https://img.shields.io/badge/Status-Module%20Index-blue?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-See%20Module%20Badges-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)

</div>

This directory contains the application-owned ESP-IDF components and the locally maintained vendor source trees used by the firmware. The nested LVGL display group is registered from the project-level build configuration. Vendor libraries are tracked as ordinary directories in this repository, not as Git submodules; their upstream origins and baseline revisions are documented in [THIRD_PARTY.md](THIRD_PARTY.md).

## Component index

| Component | Responsibility | Documentation |
|---|---|---|
| `algorithm/` | Battery state-of-charge estimation and chemistry profiles | [README](algorithm/README.md) |
| `common/` | Shared board pin map and cross-component definitions | [README](common/README.md) |
| `control/` | Planned hardware/software control policies | [README](control/README.md) |
| `lvgl_display/` | Display backend and application UI grouping | [README](lvgl_display/README.md) |
| `sensors/` | Board peripherals, sensor monitor, and shared measurement snapshots | [README](sensors/README.md) |
| `storage/` | Read-only SD/NVS browser service | [README](storage/README.md) |
| `sys_mon/` | Read-only memory, storage, and uptime telemetry | [README](sys_mon/README.md) |
| `web_server/` | HTTP service, authentication, and embedded web assets | [README](web_server/README.md) |
| `wifi_manager/` | Wi-Fi STA, recovery SoftAP, saved networks, and network time | [README](wifi_manager/README.md) |
| `LGFX_copy/` | Locally maintained LovyanGFX graphics library | [Third-party source notes](THIRD_PARTY.md) |
| `LVGL_copy/` | Locally maintained LVGL core, upstream demos, and optional extended demos | [Third-party source notes](THIRD_PARTY.md) |
| `ESP_LV_PORT_copy/` | Locally maintained ESP LVGL port and ESP32-S3 SIMD integration | [Third-party source notes](THIRD_PARTY.md) |

## Component conventions

- Keep public headers in each component's `include/` or existing public-header directory.
- Put component-specific implementation in its owning `src/` directory.
- Keep shared board GPIO assignments in `common/include/board_config.h`.
- Keep Kconfig options beside the component that owns them.
- Do not duplicate peripheral ownership or initialize the same hardware concurrently from multiple components.
- Add a component README when a directory gains an independent responsibility, configuration surface, public API, or hardware integration.

## Related directories

- [Application tasks](../main/README.md)
- [Display subsystem](lvgl_display/README.md)
- [Tests](../tests/README.md)
- [Project documentation template](../docs/README_TEMPLATE.md)
