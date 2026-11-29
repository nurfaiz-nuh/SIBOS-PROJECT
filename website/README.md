# Yotta Energy Monitor — Website

This directory is the source of truth for the browser interface.

- `index.html` — responsive page structure and LVGL-aligned sections.
- `css/style.css` — desktop/tablet/mobile layout, dark/light palettes, charts and file list.
- `js/app.js` — navigation, theme preference, status/telemetry polling, session charts, file listing and GPIO control.

## Local browser preview

From the repository root:

```sh
python3 -m http.server 8080 --directory website
```

Then open http://localhost:8080. The static server previews the complete layout and theme switch, but it does not provide ESP32 APIs, so device readings, file listing and GPIO control stay unavailable.

## Theme behavior

The top-bar toggle and Settings palette controls share one theme implementation. Dark/light selection is saved in the browser's local storage. When no explicit selection exists, the interface follows the operating-system light/dark preference. The setting is per browser, not stored on the ESP32.

## ESP32 serving

The web-server component embeds these three files during the firmware build using ESP-IDF `EMBED_TXTFILES`. The HTTP server serves them at `/`, `/css/style.css` and `/js/app.js`. Editing an asset and rebuilding the firmware updates the served website.

## Browser API

- `GET /api/status` — Wi-Fi, HTTP server and GPIO output state.
- `GET /api/telemetry` — latest published `device_data_snapshot_t` from Core 0: RTC, MCU die temperature, INA226, PZEM-004T and PZEM-017 values, validity and device diagnostics.
- `GET /api/files` — read-only list of up to 64 entries in the mounted SD-card root and subdirectories when SD support is enabled and the card is already mounted. The endpoint does not mount or format storage.
- `POST /api/output` — accepts one ASCII character: `1` sets `BOARD_OPTO_AND_LED` HIGH/ON; `0` sets it LOW/OFF.

The browser keeps up to 96 recent samples for PZEM-017 battery voltage, PZEM-004T output power and INA226 rail power in memory while the page is open. These samples are not persistent firmware history.

## Page integration boundaries

Home, Main Battery, Discharging and MCU Battery consume the published sensor snapshot. The Charging page remains unbound because no separate charging-input source is present in the current snapshot. Battery state-of-charge is not calculated until a battery-capacity model is configured. The charts use browser-session samples rather than flash-backed history.

File Lists works only if `CONFIG_DEVICES_ENABLE_SD_CARD` is included in the firmware and the card has already been mounted by the existing device initialization/terminal flow. The current actual preset may leave SD support disabled; the page reports that state instead of attempting a mount.

The Users page is an informational placeholder: no authentication provider or session store exists. The current HTTP interface remains unauthenticated.

This is an unauthenticated HTTP interface intended for a trusted local network. Do not port-forward it to the public internet.
