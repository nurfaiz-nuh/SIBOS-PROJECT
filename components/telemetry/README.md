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

## Reading graph history

telemetry_history_read_day(date, policy, out) reads the most recent 96
electrical samples for a local date. It validates the CSV header, serializes
reads with the same SD I/O lock as the writer, and uses sequence numbers to
insert points for snapshots that were skipped by the bounded writer queue.
The history cache is refreshed by the telemetry writer and is copied without
waiting from LVGL.

TELEMETRY_HISTORY_MISSING_UNAVAILABLE is the default: absent or invalid
measurements remain unavailable and render as line gaps. An explicit
TELEMETRY_HISTORY_MISSING_ZERO request supplies synthetic zero values for
invalid fields and skipped sequence slots. Each point has separate validity
and zero_filled flags, so a real measured zero is never confused with a
synthetic zero. The authenticated web endpoint /api/telemetry/history
accepts date=YYYY-MM-DD and missing=unavailable|zero; the browser defaults
to unavailable gaps. LVGL uses the same cached data for battery-voltage,
INA226 rail-power, and PZEM-004T output-power charts. The Charging page remains
unavailable until a dedicated charging-input source is published.

`storage_manager_sd_ensure_directory()` and
`storage_manager_sd_append_text()` provide path validation, append-only writes,
header-on-empty behavior, and shared FatFs locking. No formatting, overwrite,
retention cleanup or deletion of existing user files is performed. The queue
is bounded; if SD writes fall behind, the newest queued sample is dropped and a
warning is logged rather than blocking sensor acquisition.

Enable with `STORAGE_TELEMETRY_ENABLE` in Kconfig builds, with its SD card and
device-monitor dependencies enabled. The physical `actual_test` macro profile
currently enables it; QEMU builds keep it disabled.
