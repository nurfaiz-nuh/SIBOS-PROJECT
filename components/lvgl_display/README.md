# LVGL display subsystem

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

The LVGL-specific UI and display-port components are grouped under this folder:

- lvgl_ui/ — application screens, widgets, and the configuration UI.
- lvgl_graphics/ — the physical/QEMU display port, LVGL buffer setup, and the
  ESP32-S3 software-draw SIMD shim/assembly integration.

Both nested directories are registered as ESP-IDF components by the project's
top-level CMakeLists.txt through EXTRA_COMPONENT_DIRS. Each has a focused guide:

- [lvgl_ui/README.md](lvgl_ui/README.md) — screens, widgets, Core-1 ownership, and UI data flow.
- [lvgl_graphics/README.md](lvgl_graphics/README.md) — physical/QEMU display backends, buffers, and graphics integration.
