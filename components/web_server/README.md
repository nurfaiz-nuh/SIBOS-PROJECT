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

The firmware supports one built-in administrator account and up to eight additional member accounts. The administrator manages member creation, password changes and deletion. Clearing NVS to repeat setup may also remove saved Wi-Fi/device settings, depending on the rest of the firmware configuration.

## Sessions and protected routes

After successful setup/login, the server issues a random session cookie. Normal sessions are held in RAM, allow up to two concurrent administrator sessions plus up to seven member sessions, and use an eight-hour sliding idle expiry. Restarting the ESP32 invalidates normal RAM sessions.

Administrator login includes an optional **Keep me signed in for up to 7 days** choice. When selected, the browser receives the same `HttpOnly` session cookie with a seven-day maximum age, while NVS stores only a SHA-256 verifier of its random 32-byte token, the administrator username, and an absolute UTC expiry. The raw bearer token is not stored in NVS. After a reboot, the first request carrying that cookie can recreate the normal eight-hour RAM session if the verifier is still valid and the device has a trustworthy clock. Trusted time comes from synchronized SNTP first, then a valid DS3231 snapshot (the RTC driver rejects the oscillator-stop flag). Until a trusted clock is available, the login page remains in a waiting state and retries restoration; it does not extend the saved expiry using the resettable monotonic timer.

Remembered sessions are administrator-only and limited to the two reserved administrator slots. Explicit logout, selective revocation from Web Clients, or an administrator username/password change deletes the associated persistent verifier(s). The normal eight-hour behavior is unchanged when the option is not selected. First-time administrator setup does not automatically enable persistent sign-in.

**HTTP security warning:** the current web server is HTTP-only. `HttpOnly` prevents JavaScript from reading the cookie, but HTTP does not encrypt it in transit; someone able to observe the local network can steal and replay a session cookie. Use this option only on a trusted, isolated network until HTTPS is implemented. NVS encryption is not automatically enabled by this component, so the token verifier and expiry metadata are not protected against physical extraction of an unencrypted NVS partition.

- `GET /api/auth/status` — reports setup/authentication state; `restore_pending` is true when a valid remembered administrator cookie is waiting for trusted time.
- `POST /api/auth/setup` — creates the first administrator; only works before an account exists.
- `POST /api/auth/login` — validates administrator or member credentials and creates a session. An optional `remember=1` form field enables seven-day persistent restoration for administrator accounts only.
- `POST /api/auth/logout` — invalidates this session, revokes its persistent verifier when present, and clears its cookie.
- `GET /api/status`, `GET /api/telemetry`, `GET /api/files` — require an authenticated session.
- `GET /api/clients` — returns the bounded list of recently observed HTTP clients; requires an authenticated administrator. Authenticated entries include opaque session IDs for selective revocation; remembered administrator entries also have their NVS verifier removed when revoked; grouped visitor entries include temporary IDs for notification.
- `POST /api/clients/revoke` — revokes one selected authenticated browser session; administrator-only and same-origin. If the selected session was remembered, its NVS verifier is deleted too. The administrator session issuing the request cannot revoke itself.
- `POST /api/clients/nudge` — queues a sound notification for one active visitor row; administrator-only and same-origin. Authenticated clients cannot be nudged.
- `GET /api/visitor/nudge-status` — lightweight unauthenticated polling endpoint for the login page. It returns only the caller’s temporary visitor ID and notification sequence.
- `POST /api/output` — requires an authenticated session and a same-origin HTTP request.

HTTP login failures are rate-limited per source IP. Five consecutive failures within a ten-minute window trigger a 30-second cooldown for that source; repeated lockouts increase progressively up to four minutes. Login attempts from a different source are not blocked by another visitor's failures. Requests from one source are also paced to at most one password-verification attempt per second. The local touchscreen administrator password check has a separate cooldown and cannot block HTTP logins. Static HTML/CSS/JS files are public so the login page can load before authentication; device data and control endpoints are protected.

## HTTP client tracking

Every handled dashboard/API request records the client's IPv4 address and a coarse browser family derived from its User-Agent. The in-memory table has separate pools for nine authenticated observations and four grouped visitor observations; authenticated entries expire after ten minutes, visitor entries after three minutes, and records are considered active when seen within the last 60 seconds. A valid session cookie marks the client as logged in and associates the administrator username. Logout explicitly removes the authenticated observation before recording the same browser as a visitor again. Requests without a recognizable browser User-Agent are not added as anonymous visitor rows, preventing stray `Unknown` entries. `GET /api/clients` exposes this list only to the authenticated administrator. The browser Users page refreshes it while open, and the LVGL Web Clients page polls the same shared tracker while that page is selected. Visitor entries retain the existing IP/browser grouping and receive temporary IDs. A visible login page checks for notification updates every five seconds, while hidden tabs stop polling and resume immediately when shown. The server rejects polls that arrive more frequently than once every three seconds. Visitor rows expire after three minutes without requests; authenticated observations are retained for ten minutes. Browser autoplay restrictions may defer the sound until the visitor interacts with the page or the browser otherwise allows autoplay. Authenticated administrator and member sessions do not poll for or receive visitor nudges; the LVGL visitor action updates the same notification sequence and uses the bell symbol.

This is request-based observation, not a Wi-Fi association list. In STA mode the ESP32 sees only clients that actually contact its HTTP server. The IP/browser pair is a practical grouping key, not a guaranteed physical-device identity: NAT, shared devices, browser privacy settings and identical User-Agent strings can cause multiple people/devices to appear as one entry. Records are RAM-only and reset when the ESP32 restarts.

## Administrator Terminal and application logs

The browser includes a Terminal page in the sidebar for authenticated administrators only. The navigation item is hidden for member accounts, and every Terminal HTTP endpoint independently requires an administrator session. Command submission also requires a same-origin request.

Normal ESP-IDF log capture is installed from `app_main` using ESP-IDF's `esp_log_set_vprintf()` output callback. It observes normal `ESP_LOG*` output from both application code and ESP-IDF components after the hook is installed. The callback copies and forwards the log output to the previously configured serial handler, so the USB Serial/JTAG console continues to receive the normal ESP-IDF output. The browser log stream keeps only `ESP_LOGI`, `ESP_LOGW`, and `ESP_LOGE` entries and renders them with separate severity colors. It does not capture direct `printf()` or the terminal command module's `console_printf()` output. ROM/bootloader messages emitted before `app_main` are not included.

The log history is a fixed RAM-only ring buffer of 80 entries (up to 192 characters per entry); it is not persisted to NVS or the SD card and is cleared on reboot. The browser requests entries by sequence cursor in small batches. Each response includes a per-boot identifier so a tab left open across an ESP32 restart can discard its stale cursor and resume from the new buffer. When entries are overwritten before a browser reads them, the response marks the overrun and the page reports that older entries were lost. The callback uses a short critical section for ring-buffer updates and forwards each log using the previous `vprintf` handler.

The browser command form reuses the existing `terminal_command.c` parser and its device command handlers. It accepts the same diagnostic commands as the USB Serial/JTAG console (for example `help`, `ina check`, `ina data`, `rtc check`, `dsb check`, `dsb data`, `pzdc data`, `pzac check`, `card check`, `disp check`, and `buzzer test`). The request is queued to a dedicated Core 0 worker rather than running inside an HTTPD handler; commands requesting Core 1 data continue to use the existing Core 1 request/response queue. Browser command text output is captured separately and displayed as plain text, without being injected into the ESP-IDF log stream. The physical USB Serial/JTAG terminal remains available and is serialized against browser command execution.

The browser API is intentionally **not** a general-purpose shell. It does not execute arbitrary system commands, scripts, or shell metacharacters; only the commands already recognized by the existing device command parser are available.

- `GET /api/terminal/logs?after=<sequence>&limit=<count>` — retrieves buffered normal `ESP_LOGI/W/E` entries after the supplied cursor, with a per-boot identifier; administrator-only.
- `POST /api/terminal/command` — submits one allow-listed command as a plain-text body; administrator-only and same-origin. Only one browser command may be in flight.
- `GET /api/terminal/command/result?id=<request-id>` — polls for the completed plain-text output of a submitted command; administrator-only.

The Terminal page polls the log stream while it is selected. Pause stops browser polling without stopping device logging or ring-buffer capture; Clear view only clears the current browser display and does not erase the device's ring buffer. The command transcript is browser-side and is not retained across page reloads.

**Security note:** these endpoints use the same HTTP session cookie as the rest of the dashboard. The administrator-only check limits access by account role, but the current HTTP-only transport does not encrypt the session cookie or command contents in transit. Keep the service on a trusted local network until HTTPS is implemented.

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

Sensor data comes from the shared Core 0 `device_data_snapshot_t`; HTTP handlers do not access I²C/UART drivers directly. Charging remains unavailable until a dedicated input source is added. Battery state-of-charge still needs a configured battery-capacity model. SD-card browsing remains read-only and requires support enabled plus an already-mounted card. The Users pages display recently observed HTTP clients and whether each browser has an authenticated administrator or member session.

- Client monitoring uses separate fixed pools: up to 9 authenticated sessions and 4 grouped visitor observations. Visitor overflow replaces the least-recently-seen visitor rather than displacing authenticated clients.
- Authentication reserves two session slots for the administrator and allows up to 7 member sessions. A full role-specific pool rejects a new login with `session_limit_reached`; active sessions are never silently replaced.

- Non-remembered administrator browser sessions request the browser's generic leave-page confirmation. If the page actually unloads, the browser sends a best-effort logout request; choosing to stay keeps the session active. Remembered administrator sessions do not attach this unload-logout guard, so closing/reloading the browser does not revoke their persistent verifier. Member sessions do not prompt and remain logged in when their tab is closed. Browser crashes, mobile app-manager closure, power loss and failed network delivery can prevent unload logout, so normal session expiry/revocation remains the fallback.
