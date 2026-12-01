# SIBOS Solar Energy Monitor — Website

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

On an unprovisioned device, the page asks to create one local administrator account. Later visits require sign-in. Device telemetry, file-list and GPIO APIs require a session cookie; static web assets and authentication bootstrap/login routes are public.

The UI stores only the browser's theme preference in local storage. Passwords are not stored in browser storage. The server persists a salted PBKDF2-SHA256 verifier in NVS and issues an `HttpOnly`, `SameSite=Strict` session cookie.

**The current HTTP transport is not encrypted.** Passwords, session cookies and API data can be observed or modified by someone able to monitor the network. Use this prototype only on a trusted local network; do not use it on public Wi-Fi or expose it to the internet. HTTPS and domain-based access are reserved for a future version.

## Local static preview

You can preview layout and theme styling without a device:

```sh
python3 -m http.server 8080 --directory website
```

Open `http://localhost:8080`. The preview does not provide the firmware authentication service, device APIs, telemetry, storage listing or GPIO control.
