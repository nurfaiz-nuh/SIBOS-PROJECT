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
- `css/style.css` — desktop/tablet/mobile layout and dark/light palettes.
- `js/app.js` — screen navigation, first-use setup/login/logout, status/telemetry polling, session charts, file listing and GPIO control.

## ESP32-S3 use

The current firmware serves this website over plain HTTP. Open the device's current station IP address:

```text
http://<device-ip>/
```

The dashboard APIs use relative URLs, so they automatically target the HTTP origin from which the page was loaded. Opening the files via `file://` or serving them from a different `localhost` server is only a static preview; the protected APIs are provided by the ESP32 firmware.

## Authentication and transport security

On an unprovisioned device, the page asks to create one protected local Owner account. Later visits accept Owner, Co-owner, Admin or Member sign-in. Owner has one exclusive session slot; Co-owner and Admin share the second privileged slot. Device telemetry, file-list and GPIO APIs require a session cookie; static web assets and authentication bootstrap/login routes are public.

The UI stores only the browser's theme preference in local storage. Passwords are not stored in browser storage. The Owner controls account roles; Admins can manage Member accounts, and Members have normal dashboard access. Newly created accounts always start as Members. The server persists a salted PBKDF2-SHA256 verifier in NVS and issues an `HttpOnly`, `SameSite=Strict` session cookie.

**The current HTTP transport is not encrypted.** Passwords, session cookies and API data can be observed or modified by someone able to monitor the network. Use this prototype only on a trusted local network; do not use it on public Wi-Fi or expose it to the internet. HTTPS and domain-based access are reserved for a future version.

## Local static preview

You can preview layout and theme styling without a device:

```sh
python3 -m http.server 8080 --directory website
```

Open `http://localhost:8080`. The preview does not provide the firmware authentication service, device APIs, telemetry, storage listing or GPIO control.
