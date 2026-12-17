# Terminal Device Tests

<div align="center">

![Status](https://img.shields.io/badge/Status-Optional%20Tests-blue?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-Not%20verified-lightgrey?style=for-the-badge)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

This optional ESP-IDF component provides per-device connectivity and measurement tests plus the USB Serial/JTAG command interface. It reuses the public sensor drivers rather than creating a second implementation of each hardware protocol.

## Test modules

| Device | Header | Test source |
|---|---|---|
| INA226 | `ina226_test.h` | `ina226_test.c` |
| DS3231 | `ds3231_test.h` | `ds3231_test.c` |
| DS18B20 | `ds18b20_test.h` | `ds18b20_test.c` |
| SPI3 SD card | `sd_card_test.h` | `sd_card_test.c` |
| PZEM-004T | `pzem004t_test.h` | `pzem004t_test.c` |
| PZEM-017 | `pzem017_test.h` | `pzem017_test.c` |

Each device exposes a start/poll/stop/state interface. The DS18B20 test owns the 1-Wire RMT bus on BOARD_DALLAS_SENSE while terminal-test mode is active, applies the same 10-bit resolution as the normal device monitor, and publishes readings through the shared device snapshot. The aggregate API can start, poll, or stop all selected devices.

## Enable the suite

Under **Terminal device test suite** in menuconfig:

- Enable **Build standalone terminal device tests** — `CONFIG_TERMINAL_TESTS_ENABLE`.
- Select one or more device tests.
- Enable **Run selected terminal tests on Core 0 at startup** — `CONFIG_TERMINAL_TESTS_AUTO_START` — to have Core 0 own the test lifecycle.
- Enable **USB Serial/JTAG device commands** — `CONFIG_TERMINAL_COMMAND_ENABLE` — when the primary USB Serial/JTAG console is configured to receive input.

## Driver ownership rule

Do not run the standalone terminal tests and the normal `device_monitor` against the same physical devices simultaneously. Enabling the terminal test suite is designed to disable the regular monitor path.

Driver operations are serialized by the shared terminal test mutex. Call the APIs from task context, never from an ISR. The device-data snapshot is the shared latest-value path; its queue API is single-consumer, not broadcast.

## USB command console

The USB Serial/JTAG command console reads the most recently published snapshot and can route supported read requests through Core 0 or Core 1. It does not initiate a second sensor measurement for each `data` command.

The same allow-listed command parser is available from the authenticated browser Terminal. In addition to the device commands, it exposes `wifi status`, `net socket`, `net resolve HOST`, and `net diag HOST`. When Open-Meteo telemetry is enabled, use `weather status`, `weather apply LAT LON TIMEZONE`, `weather refresh`, `weather wait SECONDS`, and `weather diag`. The Weather commands call the telemetry service directly (the same service used by the HTTP button handlers); `apply` queues work and does not wait for the HTTPS request. `weather wait` waits up to 30 seconds without blocking the weather worker.

`weather apply` updates the firmware weather service for the current boot only; it does not write NVS or update the browser's localStorage form value. Use the browser's Apply Location button if you also want its saved form value synchronized.
`net socket` is a short allocation/close probe, not a remote connection test. `net resolve HOST` tests DNS independently. `net diag HOST` runs both after printing STA/AP state. `weather diag` also resolves `api.open-meteo.com`, probes TCP socket allocation, and prints the existing current/minimum/largest heap measurements and task-stack watermarks. All commands run in the existing isolated terminal worker, not in the HTTPD request handler; the existing one-command-at-a-time and authenticated-role restrictions remain in force.

See [tests/README.md](../README.md) for the command table and full cross-core behavior.

## LVGL Terminal page

The LVGL sidebar includes a Terminal page with a live view of the same bounded
ESP-IDF log history exposed by the authenticated web Terminal. It displays
recent INFO, WARN and ERROR records using an embedded DejaVu Sans Mono font.
The page polls only while visible, pauses when another page is selected, and
provides Clear and Pause/Resume controls.

Use the USB Serial/JTAG console commands:

- `ui page terminal` — open the LVGL Terminal page on Core 1.
- `ui log test` — emit one INFO, one WARN and one ERROR record to verify capture.
- `ui page home` — return to the Home page.

The Terminal UI follows new output while already at the bottom; scrolling upward
keeps the current review position. Its display history is bounded, as is the
underlying shared application log ring.

## Validation

- [ ] Verify each selected device independently.
- [ ] Verify behavior when one or more peripherals are disconnected.
- [ ] Confirm the regular device monitor is not running concurrently.
- [ ] Confirm commands are received on the primary USB Serial/JTAG console.
- [ ] Confirm the snapshot is available before requesting measurement output.

## Related documentation

- [Parent test index](../README.md)
- [Board sensor drivers](../../components/sensors/README.md)
- [Board wiring notes](../../components/sensors/BOARD_DEVICES.md)
- [Application tasks](../../main/README.md)


For Firmware-page navigation diagnostics, use ui page firmware to open the Firmware page from the USB Serial/JTAG console, and ui page status to report the active page and display resolution. The alias ota is also accepted.
