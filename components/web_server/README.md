# Web Server

The ESP32-S3 local HTTP interface serves the responsive browser application from the project-level `website/` directory. It uses ESP-IDF's synchronous `esp_http_server`; sensor readings are obtained from the shared `device_data` snapshot, not by calling hardware drivers in HTTP handlers.

## Static website

The editable source files are `website/index.html`, `website/css/style.css` and `website/js/app.js`. When `CONFIG_WEB_SERVER_ENABLE` is on, `EMBED_TXTFILES` packages them into the firmware image. They are served at `/`, `/css/style.css` and `/js/app.js` without mounting a filesystem.

Preview from the repository root with:

    python3 -m http.server 8080 --directory website

Open http://localhost:8080. This static preview has no ESP32 API, so device values remain unavailable and GPIO controls are disabled.

## Lifecycle

- `web_server_init()` configures `BOARD_OPTO_AND_LED` as an active-high output and initializes it LOW (OFF).
- When enabled, the service waits for the Wi-Fi STA manager to report a DHCP IPv4 address, then listens on `CONFIG_WEB_SERVER_PORT` (default 80).
- A STA disconnect stops the HTTP listener; a later IP event starts it again.
- `web_server_start()` and `web_server_stop()` change the requested service state.
- `web_server_get_status()` copies the thread-safe server/output state.

## HTTP API

Open `http://<STA-IP>/` from a device on the same trusted Wi-Fi network.

- `GET /` — browser application HTML.
- `GET /css/style.css` — responsive styling and dark/light palettes.
- `GET /js/app.js` — browser application logic.
- `GET /api/status` — server state, port, output state/GPIO and Wi-Fi state, SSID and IPv4 address.
- `GET /api/telemetry` — the latest published `device_data_snapshot_t` from `device_data_get_snapshot()`.
- `POST /api/output` — accepts exactly one ASCII character, `1` (HIGH/ON) or `0` (LOW/OFF), and returns the updated status JSON.

### Telemetry response

A successful response includes:

- Snapshot metadata: `available`, `sequence`, `sampled_at_us` (ESP timer monotonic timebase) and `sample_age_ms`.
- RTC: lifecycle status, validity flags, RTC date/time text (no timezone suffix), temperature and last error/init/failure counters.
- MCU temperature: ESP32-S3 internal die temperature, validity and last error.
- INA226: bus voltage, shunt voltage, current and power.
- PZEM-004T: voltage, current, active power, energy, frequency, power factor and alarm.
- PZEM-017: voltage, current, power, energy and high/low-voltage alarm flags.
- Each monitored peripheral includes its lifecycle status, measurement validity, last error code/name, init attempts and consecutive failures.

A measurement that is not valid is represented as JSON `null`; do not interpret its previous underlying numeric storage as a fresh measurement. If Core 0 has not published its first snapshot yet, the endpoint returns `{\"available\":false,\"reason\":\"no_snapshot\"}`. The handler only copies the published snapshot under the data mutex and does not invoke I²C/UART drivers.

The browser polls `/api/status` and `/api/telemetry` independently. Snapshot values are live point-in-time values, not a historical time series. Battery state-of-charge, retained chart history, charging input (no corresponding source is currently published), SD-card listing and user authentication/session data remain future integrations.

The output is initialized OFF on each boot and is not persisted.

## Security and scope

This is an unauthenticated, unencrypted HTTP prototype intended for a trusted local Wi-Fi network only. Any device on that LAN that can reach the ESP32 can read the interface and switch the output. Do not expose or port-forward this port to the public internet. Authentication, TLS and additional service controls are separate future stages.
