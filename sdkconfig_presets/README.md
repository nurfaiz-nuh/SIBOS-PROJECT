# ESP-IDF Configuration Presets

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)
![Presets](https://img.shields.io/badge/Presets-6-blue?style=for-the-badge)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Configuration%20Docs-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

This directory stores the tracked default configuration baselines used by the project's physical and virtual build variants. The generated root `sdkconfig` and `sdkconfig.defaults` files are local build/configuration state and are ignored by the repository.

## Preset index

| Preset file | Intended backend | Purpose |
|---|---|---|
| `sdkconfig.defaults.actual_first` | LovyanGFX / physical panel | Initial or baseline physical configuration |
| `sdkconfig.defaults.actual_last` | LovyanGFX / physical panel | Later/optimized physical configuration |
| `sdkconfig.defaults.actual_test` | LovyanGFX / physical panel | Physical test configuration |
| `sdkconfig.defaults.virtual_first` | QEMU | Initial or baseline virtual configuration |
| `sdkconfig.defaults.virtual_last` | QEMU | Later/optimized virtual configuration |
| `sdkconfig.defaults.virtual_test` | QEMU | Virtual test configuration |

All six presets target ESP32-S3. The selected display backend is the key distinction between the `actual_*` and `virtual_*` families. Check the preset file itself before relying on any other option value.

## Configuration ownership

- Keep reusable defaults in the tracked `sdkconfig.defaults.<preset>` files.
- Keep generated `sdkconfig` files local; do not overwrite one preset with another by copying stale generated state.
- Use each component's Kconfig menu as the source of truth for option descriptions and dependencies.
- When adding or renaming a preset, update this index and the build workflow that selects it.

## Before building

1. Confirm the ESP-IDF version and target board.
2. Select the intended preset explicitly.
3. Review component-specific Kconfig options, especially Wi-Fi, display, and external devices.
4. Keep the build directory associated with the matching preset.
5. Record the actual build result before changing the Build badge in a module README.

## Related documentation

- [Main application](../main/README.md)
- [Display configuration](../components/lvgl_display/lvgl_graphics/README.md)
- [Wi-Fi configuration](../components/wifi_manager/README.md)
- [Sensor configuration](../components/sensors/README.md)
