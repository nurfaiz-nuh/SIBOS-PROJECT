# System Monitor

Read-only resource telemetry for the ESP32-S3 application.

The component collects:
- Internal SRAM 8-bit allocatable heap: total, free, minimum-free low-water mark, and largest free block.
- PSRAM 8-bit allocatable heap: total, free, minimum-free low-water mark, and largest free block.
- Default NVS partition: partition size plus used/free/available/total entries and namespace count.
- SD FAT filesystem total/free bytes, only when the card is already mounted.
- SPIFFS partition presence and reserved size, plus used/free filesystem capacity only when it is already mounted.
- Monotonic uptime.

Memory counters are heap allocator capacity, not total physical SRAM/PSRAM. Largest free block is reported separately because aggregate free heap may be fragmented. NVS counters are entries rather than byte-level filesystem occupancy; used_entries includes namespace overhead. A reserved SPIFFS partition is not treated as a mounted filesystem.

sys_mon_collect() never mounts, formats, or writes to SD, SPIFFS, or NVS. Each subsystem has its own validity flag. It is designed to be called from the existing Core-0 device-monitor cycle and embedded in the shared device_data_snapshot_t for web and LVGL consumers.
