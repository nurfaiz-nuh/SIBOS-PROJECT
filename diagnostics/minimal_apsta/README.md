# Minimal AP+STA diagnostic

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

Creates the default STA and AP netifs and starts WIFI_MODE_APSTA, but never
configures STA credentials or calls esp_wifi_connect(). Uses the same
sdkconfig.defaults baseline as simple_wifi_ap, WPA2-PSK, PMF capable/not
required, channel 1 and HT20. Logs internal heap and AP association events.

Build in this directory with the ESP-IDF 6.1 environment using idf.py build.
This is temporary diagnostic firmware, not the production application.
The assistant will not flash it; the user controls hardware flashing.
