# Web Server

The ESP32-S3 local HTTP interface serves the responsive browser application from the project-level `website/` directory. It uses ESP-IDF's synchronous `esp_http_server`; sensor readings are copied from the shared `device_data` snapshot rather than read directly from hardware drivers inside HTTP handlers.

## Static website

The editable source files are `website/index.html`, `website/css/style.css` and `website/js/app.js`. When `CONFIG_WEB_SERVER_ENABLE` is on, `EMBED_TXTFILES` packages them into the firmware image. They are served at `/`, `/css/style.css` and `/js/app.js` without a runtime filesystem mount.

Preview from the repository root:

    python3 -m http.server 8080 --directory website

Open http://localhost:8080. This static preview does not provide device APIs.

## Lifecycle

- `web_server_init()` configures `BOARD_OPTO_AND_LED` as active-high and initializes it LOW (OFF).
- The service waits for the Wi-Fi STA manager to receive a DHCP IPv4 address, then listens on `CONFIG_WEB_SERVER_PORT` (default 80).
- A STA disconnect stops the HTTP listener; a later IP event starts it again.
- `web_server_start()` and `web_server_stop()` change the requested service state.
- `web_server_get_status()` copies thread-safe server/output state.

## HTTP API

- `GET /` — browser application.
- `GET /css/style.css` — responsive styling and dark/light palettes.
- `GET /js/app.js` — browser application logic.
- `GET /api/status` — server state, port, output/GPIO and Wi-Fi state, SSID and IPv4 address.
- `GET /api/telemetry` — latest published `device_data_snapshot_t` from `device_data_get_snapshot()`. Includes snapshot sequence/sample age; DS3231 date/time and temperature; ESP32-S3 die temperature; INA226 bus/shunt voltage, current and power; PZEM-004T and PZEM-017 values/alarms; and device state/error/retry counters. Invalid measurements are JSON `null` and paired with validity flags.
- `GET /api/files` — bounded, read-only listing of up to 64 entries in the requested directory from `/sdcard` when `CONFIG_DEVICES_ENABLE_SD_CARD` is enabled and `sd_card_is_mounted()` is already true. The handler never mounts, unmounts, formats, deletes or writes files. If support is disabled or the card is not mounted, it returns `available:false` with a reason.
- `POST /api/output` — accepts exactly one ASCII character: `1` (HIGH/ON) or `0` (LOW/OFF), and returns updated status JSON.

The telemetry API only copies the shared snapshot and does not call I²C/UART drivers. Snapshot values are point-in-time data, not a retained time series. The browser keeps up to 96 samples per chart in memory for the current browser session.

## Browser pages and remaining integrations

Home, Main Battery, Discharging and MCU Battery consume published sensor values. Charging is left unavailable because the current snapshot has no dedicated charging-input source. Battery state-of-charge needs a configured capacity model. SD-card browsing needs the SD feature enabled and the card mounted by the existing device flow; the HTTP handler intentionally does not trigger hardware initialization. The Users page remains informational because authentication and session management are not implemented.

The theme is selected in the browser, saved to local storage, and shared by the header toggle and Settings palette controls. It is not persisted on the ESP32.

## Security

This is an unauthenticated, unencrypted HTTP prototype intended for a trusted local Wi-Fi network only. Any reachable device on that LAN can read the interface and switch the output. Do not expose or port-forward this port to the public internet.
