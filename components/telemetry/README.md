# SD telemetry logger

The telemetry logger consumes the immutable `device_data_snapshot_t` published
by the Core 0 device monitor. The polling task only copies each snapshot into an
eight-entry FreeRTOS queue; a lower-priority Core 0 worker batches up to four
samples and performs SD writes independently.

When local wall-clock time is valid (DS3231 RTC or synchronized system clock),
CSV files are appended under `/sdcard/SIBOS/Telemetry/YYYY/MM/DD/`. When the
clock is not trustworthy, files go under
`/sdcard/SIBOS/Telemetry/unsynced/boot-XXXXXXXX/` until time becomes valid.

Each date/session folder contains:

- `electrical.csv` — INA226, PZEM-004T, and PZEM-017 measurement values,
  response/valid flags, device lifecycle status, energies and alarms.
- `environment.csv` — RTC temperature, ESP32-S3 die temperature, and DS18B20
  probe values with validity flags.
- `system.csv` — internal SRAM, PSRAM, NVS usage, SD capacity, uptime and
  Core 0/1 stack watermarks.

Every record carries a local timestamp, UTC epoch milliseconds when known,
monotonic uptime milliseconds and the snapshot sequence. Missing or invalid
measurements are left blank and accompanied by their validity/status columns.

`storage_manager_sd_ensure_directory()` and
`storage_manager_sd_append_text()` provide path validation, append-only writes,
header-on-empty behavior, and shared FatFs locking. No formatting, overwrite,
retention cleanup or deletion of existing user files is performed. The queue
is bounded; if SD writes fall behind, the newest queued sample is dropped and a
warning is logged rather than blocking sensor acquisition.

Enable with `STORAGE_TELEMETRY_ENABLE` in Kconfig builds, with its SD card and
device-monitor dependencies enabled. The physical `actual_test` macro profile
currently enables it; QEMU builds keep it disabled.
