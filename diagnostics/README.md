# Diagnostic Applications and Captures

<div align="center">

![Status](https://img.shields.io/badge/Status-Development%20Utilities-blue?style=for-the-badge)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)
![Purpose](https://img.shields.io/badge/Purpose-Diagnostics-lightgrey?style=for-the-badge)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)

</div>

This directory contains isolated diagnostic firmware projects and local diagnostic capture artifacts. These projects are for controlled investigation and are not the production `lvgl_wifi` application.

## Standalone diagnostic projects

| Directory | Focus | Documentation |
|---|---|---|
| `minimal_apsta/` | Minimal ESP-IDF AP+STA initialization without saved STA credentials or `esp_wifi_connect()` | [README](minimal_apsta/README.md) |
| `simple_wifi_ap/` | Standalone SoftAP and DHCP test independent from the production Wi-Fi manager | [README](simple_wifi_ap/README.md) |
| `diag_wifi_web_ui/` | Reserved diagnostic workspace; currently no standalone source files are present | — |

## Main-application diagnostic modes

The production application also exposes Wi-Fi/HTTP/Core-1 isolation options under the **Wi-Fi manager** Kconfig menu. These modes run the production manager and optionally the HTTP/UI workloads while leaving selected sensor or terminal workloads disabled.

See [wifi_manager/README.md](../components/wifi_manager/README.md) and [main/README.md](../main/README.md) for ownership and startup behavior.

## Safety and separation

- Each standalone diagnostic has its own CMake project and generated build/configuration directory.
- Do not confuse a diagnostic firmware image with the main application image.
- Review the diagnostic README before selecting its project as the build target.
- Flashing a standalone diagnostic replaces the firmware currently installed on the ESP32-S3; the user controls hardware flashing.
- Do not publish credentials, generated keys, or device-specific binary captures unless they have been reviewed for sensitive contents.

## Related documentation

- [Wi-Fi manager](../components/wifi_manager/README.md)
- [HTTP server](../components/web_server/README.md)
- [Project test suites](../tests/README.md)
