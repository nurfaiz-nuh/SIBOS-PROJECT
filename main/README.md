# Application Entry Point and Core Tasks

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

This component contains `app_main()` and the two application tasks that coordinate networking, device monitoring, the HTTP service, the display port, and the LVGL application.

## Source layout

```text
main/
├── include/
│   ├── core0_task.h
│   └── core1_task.h
├── src/
│   ├── main.cpp
│   ├── core0_task.c
│   └── core1_task.cpp
├── CMakeLists.txt
└── idf_component.yml
```

## Startup sequence

1. `app_main()` creates the Core-0 task.
2. Core 0 initializes the shared device-data snapshot.
3. Core 0 initializes the Wi-Fi manager and HTTP server.
4. The normal application waits for the network stack to settle, then creates the Core-1 display/UI task.
5. Core 1 initializes the LCD, LVGL, the selected display port, and the application UI (or the optional graphics-test launcher).
6. Core 0 continues with the selected terminal command/test or normal device-monitor workload.

The startup order can be altered by the diagnostic Kconfig options owned by `wifi_manager`. Those modes intentionally omit selected workloads to isolate startup and memory behavior.

## Core ownership

| Core | Primary responsibilities | Do not move here |
|---|---|---|
| Core 0 | Wi-Fi lifecycle, HTTP server, device monitor, terminal console/tests, shared snapshot publication | LVGL object operations |
| Core 1 | LCD/display initialization, LVGL, screen/widget events, non-blocking snapshot consumption | Direct sensor I²C/UART transactions |

All LVGL calls must stay on Core 1. Hardware peripherals are owned by their manager/monitor path; UI requests should use their public APIs or queues.

## Optional test/diagnostic modes

- Graphics tests can replace the normal UI when `CONFIG_GRAPHICS_TESTS_AUTO_START` is enabled.
- Terminal tests can replace the normal device monitor when `CONFIG_TERMINAL_TESTS_AUTO_START` is enabled.
- Wi-Fi/HTTP-only and delayed-UI diagnostic modes are configured under **Wi-Fi manager**.
- The terminal command console is controlled by `CONFIG_TERMINAL_COMMAND_ENABLE`.

Avoid enabling standalone terminal tests alongside the normal device monitor: both modes must not own the same physical driver instances concurrently.

## Dependencies

The component requires the project's `common`, `sensors`, `wifi_manager`, `web_server`, `graphics`, `terminal`, `lvgl_ui`, and `lvgl_graphics` components, plus ESP timer support.

The Component Manager manifest is `idf_component.yml`. It declares LVGL, the Espressif LVGL port, DS18B20/1-Wire support, and the selected LCD/touch dependencies.

## Validation checklist

- [ ] Core-0 startup and Wi-Fi recovery behavior.
- [ ] HTTP initialization when AP or STA is available.
- [ ] Core-1 display startup after the configured delay.
- [ ] Shared snapshot and queue behavior.
- [ ] Normal monitor versus terminal-test ownership.
- [ ] Graphics-test startup path.
- [ ] Diagnostic startup modes.

## Related documentation

- [Firmware components](../components/README.md)
- [Wi-Fi manager](../components/wifi_manager/README.md)
- [HTTP server](../components/web_server/README.md)
- [LVGL UI](../components/lvgl_display/lvgl_ui/README.md)
- [LVGL graphics port](../components/lvgl_display/lvgl_graphics/README.md)
- [Test suites](../tests/README.md)
