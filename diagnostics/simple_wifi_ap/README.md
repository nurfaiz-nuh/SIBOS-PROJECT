# Standalone Simple Wi-Fi AP Diagnostic

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

This is an independent ESP-IDF application for the ESP32-S3. It is deliberately
kept outside the main project's component tree and is not linked into
`lvgl_wifi`.

It starts only a SoftAP and the default ESP-NETIF DHCP server. It does not use
the project's `wifi_manager`, saved credentials, STA fallback, web server,
terminal, or UI.

## Configuration

Run `idf.py menuconfig` and open **Simple Wi-Fi AP**:

- **SoftAP SSID**: defaults to `SIBOS AP TEST`.
- **SoftAP password**: defaults to empty, which starts an OPEN AP for a short
  discovery test. Enter 8–63 characters to use WPA2-PSK instead.

The default open AP is intentionally only for controlled diagnostics. Anyone
nearby can join it; do not use it for normal operation or expose it to an
untrusted environment.

The test uses channel 1, HT20, a visible SSID, and a maximum of four clients.
HT20 matches the current AP-only diagnostic configuration in the main project.
The standalone `sdkconfig.defaults` also mirrors the current `actual_last`
board settings for CPU/cache, Octal PSRAM, and Wi-Fi RX/TX buffer strategy so
the hardware/driver configuration is held constant during the comparison.
The defaults file is specific to the board configuration currently used by this
project; review the PSRAM pins and memory settings before reusing it on another
ESP32-S3 board.

The app provides DHCP and logs client association events, but it does **not**
run an HTTP server. The gateway address is `192.168.4.1`; use a ping or another
simple network check after joining rather than expecting a web page.

For the current comparison build, the ignored generated `sdkconfig` has been
set to WPA2-PSK with the active production AP credential and the SSID
`SIBOS AP`. The credential is not stored in tracked source/default
files. A fresh configuration starts with the open diagnostic default unless
you set a password in menuconfig.

## Build

From the main project root:

```bash
source /home/profe_yotta/.espressif/v6.1/esp-idf/export.sh
idf.py -C diagnostics/simple_wifi_ap -B build/simple_wifi_ap set-target esp32s3
idf.py -C diagnostics/simple_wifi_ap -B build/simple_wifi_ap menuconfig
idf.py -C diagnostics/simple_wifi_ap -B build/simple_wifi_ap build
```

Use **Simple Wi-Fi AP** in menuconfig to change the SSID/password. Leave the
password empty for the initial open-network discovery test; set an 8–63
character password for a separate WPA2 test.

Flashing is an explicit hardware test and is intentionally not part of the
build workflow:

```bash
idf.py -C diagnostics/simple_wifi_ap -B build/simple_wifi_ap flash monitor
```

**Important:** flashing this independent project replaces the currently
installed firmware and writes the standalone project's bootloader and
partition table. It is not an OTA update. Keep the main project's firmware
build available so it can be flashed again after the diagnostic.

The diagnostic app uses its own build directory and sdkconfig, so building it
does not overwrite `build/actual_last` or the main firmware configuration.

## Comparison notes

This app follows the ordinary ESP-IDF SoftAP lifecycle:

1. Initialize NVS, ESP-NETIF and the default event loop.
2. Create the default SoftAP network interface (including its DHCP server).
3. Initialize Wi-Fi and select RAM configuration storage.
4. Register standard AP connection/disconnection events.
5. Set AP mode, HT20, SSID, channel, security, and client limit.
6. Start Wi-Fi.

Compare these steps with
`components/wifi_manager/src/wifi_manager.c`, especially its NVS settings
loading, AP configuration construction, event-mask modifications, mode
selection, and the order of calls made before `esp_wifi_start()`.
