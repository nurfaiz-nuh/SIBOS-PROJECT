# System Monitor

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

Read-only resource telemetry for the ESP32-S3 application.

The component collects:
- Internal SRAM 8-bit allocatable heap: total, free, minimum-free low-water mark, and largest free block.
- PSRAM 8-bit allocatable heap: total, free, minimum-free low-water mark, and largest free block.
- Default NVS partition: partition size plus used/free/available/total entries and namespace count.
- SD FAT filesystem total/free bytes, only when the card is already mounted.
- LittleFS partition presence and reserved size, plus used/free filesystem capacity only when it is already mounted.
- Monotonic uptime.

Memory counters are heap allocator capacity, not total physical SRAM/PSRAM. Largest free block is reported separately because aggregate free heap may be fragmented. NVS counters are entries rather than byte-level filesystem occupancy; used_entries includes namespace overhead. A reserved LittleFS partition is not treated as a mounted filesystem.

sys_mon_collect() never mounts, formats, or writes to SD, LittleFS, or NVS. Each subsystem has its own validity flag. It is designed to be called from the existing Core-0 device-monitor cycle and embedded in the shared device_data_snapshot_t for web and LVGL consumers.
