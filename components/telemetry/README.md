# SD telemetry logger

The telemetry logger consumes the immutable `device_data_snapshot_t` published
by the Core 0 device monitor.
The device monitor samples at a default interval of 10 seconds and submits
each completed snapshot to a 24-entry FreeRTOS queue. A lower-priority Core 0
worker batches up to eight samples and writes them independently, normally
flushing after a 30-second deadline (whichever comes first: deadline or batch
capacity).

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

## Open-Meteo weather telemetry

When `OPEN_METEO_WEATHER_ENABLE` is enabled, `telemetry_weather.c` runs a low-priority HTTPS worker independently of the electrical sensor snapshot and SD-card history logger. It requests hourly solar/weather fields plus daily summaries for the previous seven dates, today, and seven future dates (`past_days=7&forecast_days=8`), then caches the JSON response in PSRAM when available. The configured fixed panel is 580 Wp, 10° tilt, South-facing (Open-Meteo interactive-doc azimuth 0°). The Weather page derives daily GTI exposure from hourly `global_tilted_irradiance` and calculates a 0.58 kWp energy estimate using the configurable performance ratio (default 100%, ideal upper reference). The previous seven values are archived forecasts, not verified local-station observations.

The worker uses `esp_http_client` with ESP-IDF's certificate bundle for HTTPS certificate verification. The RTC/SNTP wall clock must be valid (at least 2025-01-01 UTC) before requesting, otherwise the TLS request is not attempted. It does not fetch synchronously inside the HTTP server task. The default automatic refresh period is 60 minutes; `OPEN_METEO_REFRESH_INTERVAL_MINUTES` allows 15–360 minutes. The authenticated web API exposes the cached data at `/api/weather`, accepts a location at `/api/weather/location`, and can queue an immediate update at `/api/weather/refresh`. Location is configured by the Weather page; browser local storage retains the selected site and re-sends it after a board reboot. The firmware cache itself is RAM-resident.

The hourly response buffer is 64 KiB. The board cache remains RAM-only; the seven past dates are archived forecasts, not measured station history or a persistent local log. See [`docs/open_meteo_weather_telemetry.md`](../../docs/open_meteo_weather_telemetry.md) for the solar URL template, endpoint contract, calculations and archived-forecast semantics.
