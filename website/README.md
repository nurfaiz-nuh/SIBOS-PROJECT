# SIBOS Solar Energy Monitor — Website

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

The browser UI source of truth is this directory:

- `index.html` — responsive dashboard, page sections and authentication gate.
- `css/` — ordered CSS sections: `base-dashboard.css`, `clients-storage.css`, `theme-components.css`, `accounts.css`, `terminal-storage.css` and `weather.css`.
- `js/` — ordered JavaScript sections: `core.js`, `weather.js`, `dashboard.js`, `storage.js`, `clients.js`, `accounts.js`, `controls-auth.js`, `terminal.js` and `app.js`.

The CSS and JavaScript source files are concatenated by `components/web_server/CMakeLists.txt` during CMake configuration. Firmware still embeds and serves exactly one `/css/style.css` and one `/js/app.js` asset. This keeps the browser request count, existing HTTP routes, content-security policy, and shared JavaScript scope unchanged while making the source easier to maintain. CMake tracks the source modules as configure dependencies, so editing a module regenerates the embedded bundle on the next build.

Keep the module order in CMake intact: the CSS order preserves the original cascade, and the JavaScript order preserves the original single IIFE/private scope. The last JavaScript module contains the event binding and initialization entry point.

## ESP32-S3 use

The current firmware serves this website over plain HTTP. Open the device's current station IP address:

```text
http://<device-ip>/
```

The dashboard APIs use relative URLs, so they automatically target the HTTP origin from which the page was loaded. The SD-card browser previews valid UTF-8 text (up to 1 KiB) or binary data as a 16-byte-per-line hex/ASCII dump (first 256 bytes) for source files no larger than 64 KiB. Authenticated streamed downloads are available for files up to 8 MiB. Download and upload transfers use 1 KiB chunks. Owner, Co-owner and Admin can upload new files, create folders, and delete multiple selected files or empty folders; Members can browse and download only. Uploads are capped at 8 MiB, require a same-origin request, and reject an existing destination rather than overwriting it. Folder deletion is non-recursive, so populated folders are preserved. Overwrite, rename, recursive delete and copy/paste are not implemented. Opening the files via `file://` or serving them from a different `localhost` server is only a static preview; the protected APIs are provided by the ESP32 firmware.

## Authentication and transport security

On an unprovisioned device, the page asks to create one protected local Owner account. Later visits accept Owner, Co-owner, Admin or Member sign-in. The fixed nine-session allocation is four shared Owner/Co-owner slots, three Admin slots and two Member slots. Device telemetry, file-list, file-preview, file-download and GPIO APIs require a session cookie. File upload additionally requires Owner, Co-owner or Admin authorization; static web assets and authentication bootstrap/login routes are public.

The UI stores only the browser's theme preference in local storage. Passwords and NVS PINs are not stored in browser storage. The Owner controls account roles; Co-owner can manage Member/Admin roles, Admins can manage Member accounts, and Members have normal dashboard access. Newly created accounts always start as Members. The server persists salted PBKDF2-SHA256 verifiers in NVS and issues an `HttpOnly`, `SameSite=Strict` session cookie. Owner and Co-owner can set the separate six-digit touchscreen NVS PIN from the Web Clients page; Admin can still inspect NVS through the web dashboard but cannot change the PIN.

**The current HTTP transport is not encrypted.** Passwords, session cookies and API data can be observed or modified by someone able to monitor the network. Use this prototype only on a trusted local network; do not use it on public Wi-Fi or expose it to the internet. HTTPS and domain-based access are reserved for a future version.

## Local static preview

Generate the two bundled browser assets and a preview directory, then serve it:

```sh
python3 website/build_preview.py
python3 -m http.server 8080 --directory website/preview
```

Open `http://localhost:8080`. The preview does not provide the firmware authentication service, device APIs, telemetry, storage listing or GPIO control.

## Weather page and Open-Meteo API

The Weather page is part of the embedded web assets. The ESP32-S3 fetches the Open-Meteo daily series over verified HTTPS and serves its RAM cache to authenticated browsers through same-origin APIs. The browser stores the selected latitude, longitude and IANA time zone locally and configures the board after sign-in. The page displays the seven prior archived forecast dates, today, and seven future forecast dates with temperature, precipitation, wind, sunrise and sunset data.

Endpoints: `GET /api/weather`, `POST /api/weather/location?latitude=...&longitude=...&timezone=...`, and `POST /api/weather/refresh`. The last two require same-origin requests and an authenticated session. The board needs upstream internet access through Wi-Fi Station mode for forecast updates; clients connected to the board AP can still read the board's cached result. See [`docs/open_meteo_weather_telemetry.md`](../docs/open_meteo_weather_telemetry.md) for the API URL template and response schema.
