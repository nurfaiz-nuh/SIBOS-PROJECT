# Yotta Energy Monitor — Website

This directory is the source of truth for the browser interface.

- `index.html` — page structure and LVGL-aligned sections
- `css/style.css` — responsive layout, dark/light palettes and components
- `js/app.js` — navigation, theme preference, status/telemetry polling and GPIO controls

## Local browser preview

From the repository root, run:

```sh
python3 -m http.server 8080 --directory website
```

Then open http://localhost:8080. The static server can preview the UI, but it does not provide the ESP32 API; live values stay unavailable and GPIO controls remain disabled.

## ESP32 serving

The web-server component embeds these three files during the firmware build using ESP-IDF `EMBED_TXTFILES`. The HTTP server serves them at `/`, `/css/style.css` and `/js/app.js`; no SD card or runtime filesystem mount is required. Rebuild after editing an asset to update the firmware image.

## Browser API

- `GET /api/status` — Wi-Fi, HTTP server and GPIO output state.
- `GET /api/telemetry` — latest immutable-by-convention `device_data_snapshot_t` published by the Core 0 device monitor. Includes sequence/sample timing, DS3231 date/time and temperature, ESP32-S3 die temperature, INA226 voltage/current/power/shunt voltage, PZEM-004T readings and alarms, PZEM-017 readings and alarms, plus device state/error/retry counters. Invalid measurement values are JSON `null` and are paired with explicit validity flags.
- `POST /api/output` — accepts exactly one ASCII character: `1` sets `BOARD_OPTO_AND_LED` HIGH / ON; `0` sets it LOW / OFF.

The browser polls status and sensor telemetry independently. A snapshot is a point-in-time reading; it does not contain historical samples. State-of-charge remains unavailable until battery capacity/configuration is defined, and the Charging section remains unbound because no charging-input source is currently present in the snapshot.

## Current boundaries

SD-card directory contents and authenticated user sessions are not exposed. Charts remain placeholders until a bounded time-series/history source is implemented. The local preview does not simulate device measurements.

This is an unauthenticated HTTP interface intended for a trusted local network. Do not port-forward it to the public internet.
