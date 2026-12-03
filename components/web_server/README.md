# Local HTTP Web Server and Authentication

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

## Current firmware behavior

The ESP32-S3 serves the browser dashboard with ESP-IDF's `esp_http_server` over plain HTTP. The listener starts when either the Wi-Fi station has an IPv4 address or the recovery Soft-AP is active. It uses TCP port 80 by default and binds to all local interfaces.

When connected through the recovery AP, open:

```text
http://192.168.4.1/
```

When the station is connected to a router, open the station IP shown by the device:

```text
http://<device-ip>/
```

The recovery AP is stopped after the station obtains an IP, so the AP address is only available while recovery mode is active. The website is embedded from `website/`. Browser API requests use relative URLs and therefore target the same host and port as the dashboard.

## Important security limitation

**HTTP does not encrypt traffic.** The administrator password during setup/login, session cookie, sensor readings, file-list responses and GPIO control requests travel in clear text. Another device or person able to observe traffic on the same network may be able to capture credentials/session tokens or alter requests.

The login gate is useful for basic access control on a trusted, isolated LAN, but it does not provide transport confidentiality or server identity verification. Do not use this HTTP build on public/untrusted Wi-Fi, do not port-forward it, and do not treat it as an internet-facing service. HTTPS is intentionally deferred to a future domain-based version.

The session cookie remains `HttpOnly` and `SameSite=Strict`; it cannot be read by ordinary page JavaScript and is restricted for cross-site requests. The `Secure` attribute is omitted because browsers do not send Secure cookies over plain HTTP. This does not protect the cookie while it travels over the network.

## First-time administrator setup

On the first visit, the dashboard displays an administrator setup form. Create one local administrator:

- Username: 3-32 characters, letters, digits, dot, underscore or hyphen.
- Password: 12-128 characters. Use a unique password; do not reuse an important account password.

The password is not stored in plaintext. The firmware stores a random 16-byte salt and a PBKDF2-HMAC-SHA256 verifier (60,000 iterations) in NVS. The derivation is split into short MAC operations and yields every 256 rounds so login/setup does not starve the FreeRTOS idle task or trigger the task watchdog. This preserves the PBKDF2 output and existing stored credentials. NVS encryption is not automatically enabled by this component.

The first version supports one administrator account. Multiple accounts, roles, password changes and account recovery are not yet implemented. Clearing NVS to repeat setup may also remove saved Wi-Fi/device settings, depending on the rest of the firmware configuration.

## Sessions and protected routes

After successful setup/login, the server issues a random session cookie. Sessions are held in RAM, allow up to four concurrent browser sessions, and use an eight-hour sliding idle expiry. Restarting the ESP32 invalidates all existing sessions but preserves the administrator verifier in NVS.

- `GET /api/auth/status` — reports whether setup is required and whether this browser has a valid session.
- `POST /api/auth/setup` — creates the first administrator; only works before an account exists.
- `POST /api/auth/login` — validates administrator credentials and creates a session.
- `POST /api/auth/logout` — invalidates this session and clears its cookie.
- `GET /api/status`, `GET /api/telemetry`, `GET /api/files` — require an authenticated session.
- `GET /api/clients` — returns the bounded list of recently observed HTTP clients; requires an authenticated session.
- `POST /api/output` — requires an authenticated session and a same-origin HTTP request.

Five consecutive failed login attempts trigger a 30-second device-wide cooldown. Static HTML/CSS/JS files are public so the login page can load before authentication; device data and control endpoints are protected.

## HTTP client tracking

Every handled dashboard/API request records the client's IPv4 address and a coarse browser family derived from its User-Agent. The in-memory table is capped at eight entries; entries expire after ten minutes without requests and are considered active when seen within the last 60 seconds. A valid session cookie marks the client as logged in and associates the administrator username. Logout or a later unauthenticated request clears that state. `GET /api/clients` exposes this list only to the authenticated administrator. The browser Users page refreshes it while open, and the LVGL Web Clients page polls the same shared tracker while that page is selected.

This is request-based observation, not a Wi-Fi association list. In STA mode the ESP32 sees only clients that actually contact its HTTP server. The IP/browser pair is a practical grouping key, not a guaranteed physical-device identity: NAT, shared devices, browser privacy settings and identical User-Agent strings can cause multiple people/devices to appear as one entry. Records are RAM-only and reset when the ESP32 restarts.

## Future HTTPS / domain work

The certificate-generation helper is retained for a later HTTPS implementation:

```sh
./tools/generate_web_cert.sh 192.168.100.147
```

To renew only the device certificate for a changed IP while retaining the same local CA:

```sh
./tools/generate_web_cert.sh --reissue-server <new-device-ip>
```

These commands are **not required for the current HTTP build**. The current web server does not embed or load certificates and does not start an HTTPS listener.

For the planned domain-based version, prefer a publicly trusted certificate for a domain you control, with a reliable renewal workflow. Keep private signing keys outside the public repository. A local CA is still useful for private development/testing, but each client must explicitly trust it.

Generated files under `components/web_server/certs/` are intentionally ignored by Git. In particular, never publish `ca.key` (the CA signing key) or `server.key` (the device's private key). The `.crt` files are public certificates, not private keys, but the generated copies are device/network-specific and should also remain out of the general source repository. The generation script and this documentation are safe to publish.

## Build

The `actual_last` preset uses HTTP port 80. Build with Ninja using its existing build directory. No certificate files are needed for the current HTTP build.

## Scope

Sensor data comes from the shared Core 0 `device_data_snapshot_t`; HTTP handlers do not access I²C/UART drivers directly. Charging remains unavailable until a dedicated input source is added. Battery state-of-charge still needs a configured battery-capacity model. SD-card browsing remains read-only and requires support enabled plus an already-mounted card. The Users pages display recently observed HTTP clients and whether each browser has an authenticated administrator session; full multi-user accounts and roles remain future work.
