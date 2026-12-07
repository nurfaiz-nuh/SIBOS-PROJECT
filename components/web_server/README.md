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

**HTTP does not encrypt traffic.** The Owner password during setup/login, session cookie, sensor readings, file-list responses and GPIO control requests travel in clear text. Another device or person able to observe traffic on the same network may be able to capture credentials/session tokens or alter requests.

The login gate is useful for basic access control on a trusted, isolated LAN, but it does not provide transport confidentiality or server identity verification. Do not use this HTTP build on public/untrusted Wi-Fi, do not port-forward it, and do not treat it as an internet-facing service. HTTPS is intentionally deferred to a future domain-based version.

The session cookie remains `HttpOnly` and `SameSite=Strict`; it cannot be read by ordinary page JavaScript and is restricted for cross-site requests. The `Secure` attribute is omitted because browsers do not send Secure cookies over plain HTTP. This does not protect the cookie while it travels over the network.

## First-time Owner setup

On the first visit, the dashboard displays an Owner setup form. Create the single protected Owner account. The initial username may be `profe_yotta`; the Owner can rename it later from Owner Credentials:

- Username: 3-32 characters, letters, digits, dot, underscore or hyphen.
- Password: 12-128 characters. Use a unique password; do not reuse an important account password.

The password is not stored in plaintext. The firmware stores a random 16-byte salt and a PBKDF2-HMAC-SHA256 verifier (60,000 iterations) in NVS. The derivation is split into short MAC operations and yields every 256 rounds so login/setup does not starve the FreeRTOS idle task or trigger the task watchdog. This preserves the PBKDF2 output and existing stored credentials. NVS encryption is not automatically enabled by this component.

The firmware supports exactly one protected Owner account and up to eight additional accounts (nine registered accounts total). Additional accounts have three roles:
- **Owner** — the primary account with full control. It can create and manage every additional account, grant/remove Co-owner, change any additional account role, and update its own credentials.
- **Co-owner** — a trusted delegate with privileged dashboard, NVS, Terminal and client-monitor access. It can create Members, manage Member/Admin accounts, change Member/Admin roles, and revoke any other browser session, including the Owner's. It cannot change Owner credentials, manage Co-owner accounts, grant/remove Co-owner, or revoke its own current session.
- **Admin** — privileged dashboard access and management of Member accounts. It can create, change passwords for and delete Members, and revoke other Admin/Member sessions. It cannot manage Co-owner or Owner accounts/sessions.
- **Member** — normal authenticated dashboard access without account, NVS, client-monitor or Terminal controls.

CREATE USER always creates a Member. Owner can assign Co-owner; Owner and Co-owner can move accounts between Member and Admin. Only Owner can grant/remove Co-owner status. Role changes revoke every session and remembered token for the affected account. Existing version-1 accounts still migrate as Members without changing their password salts, hashes or PBKDF2 iteration counts.

### Local NVS Flash PIN

The LVGL NVS Flash inspection lock uses a separate six-digit numeric PIN, not the Owner account password. Its random-salt PBKDF2-HMAC-SHA256 verifier is stored under the web-auth NVS namespace; the raw PIN is never stored. Owner and Co-owner can set or replace it from the Web Clients account-management page. Admin cannot change the PIN, but retains authenticated access to the web NVS inspection endpoints. Members have neither web NVS access nor permission to change the PIN. The touchscreen verifier check runs outside the LVGL task and has a five-failure/30-second lockout. The PIN unlocks only local LVGL NVS inspection; it does not create an HTTP session or change account permissions.

## Sessions and protected routes

After successful setup/login, the server issues a random session cookie. The fixed table has nine concurrent RAM sessions: **four shared by Owner and Co-owner**, **three reserved for Admin**, and the **remaining two available to Members**. The Owner/Co-owner allowance is one combined pool, not four each; sessions from both roles consume the same four slots. These are group-wide quotas, not per-account quotas. Tabs sharing one browser cookie use one session; separate browser profiles/devices create separate sessions.

When both Member slots are occupied, a new Member login may recycle only the least-recently-used Member session that has been idle for at least five minutes. The active Member sessions and all privileged sessions are protected. If no sufficiently idle Member session exists, the new login is rejected with session_limit_reached. Member sign-in is also paused when current internal SRAM falls below 6 KiB or the largest internal free block falls below 4 KiB; the API returns member_login_paused_low_memory. This is an admission safeguard, not a heap-recovery mechanism: authentication records are statically allocated, so revoking a session does not itself recover meaningful heap memory. Existing sessions are not forcibly logged out solely because the SRAM threshold is crossed. Normal sessions use an eight-hour sliding idle expiry; restarting the ESP32 invalidates RAM sessions.

Owner, Co-owner and Admin can select **Keep me signed in for up to 7 days**. NVS stores only a SHA-256 verifier for the random 32-byte token, the account username and an absolute UTC expiry; the raw bearer token is not stored. There are at most seven persistent verifier records: **four shared by Owner and Co-owner**, plus **three for Admin**. Owner and Co-owner consume the same remembered-login pool, matching their shared four-session pool; Admin records remain separate. Remembered records are not extra concurrent sessions: a restored browser consumes one slot from its normal role-group session pool. A Member who enters valid credentials with Remember me checked receives the distinct remember_not_allowed policy response and is not logged in. Invalid credentials still receive the normal credentials error.

After reboot, a request carrying a valid remembered cookie can recreate that role's RAM session when trusted time is available from SNTP or a valid DS3231 snapshot and its shared role-group pool has an available slot. Until then the login page waits and retries. Explicit logout or session revocation removes that browser's remembered verifier. Account deletion, password changes and role changes remove every remembered verifier belonging to the affected account, including cookies whose RAM sessions had already expired. Changing Owner credentials removes only the Owner verifier and preserves Co-owner and Admin verifiers. The previous version-1 two-record store and version-2 five-record store are migrated to the new version-3 layout while preserving valid remembered tokens and remapping them into the shared Owner/Co-owner pool or separate Admin pool. First-time setup does not automatically enable persistent sign-in.

**HTTP security warning:** the current web server is HTTP-only. `HttpOnly` prevents JavaScript from reading the cookie, but HTTP does not encrypt it in transit; someone able to observe the local network can steal and replay a session cookie. Use this option only on a trusted, isolated network until HTTPS is implemented. NVS encryption is not automatically enabled by this component, so the token verifier and expiry metadata are not protected against physical extraction of an unencrypted NVS partition.

- `GET /api/auth/status` — reports authentication state; a remembered privileged cookie may be waiting for trusted time or an available shared Owner/Co-owner or Admin session slot.
- `POST /api/auth/setup` — creates the first Owner account.
- `POST /api/auth/login` — validates Owner, Co-owner, Admin or Member credentials. remember=1 enables seven-day restoration for Owner/Co-owner/Admin; a Member with a correct password gets remember_not_allowed.
- `POST /api/auth/logout` — invalidates this session, removes its remembered verifier if present, and clears its cookie.
- `GET /api/auth/users` — lists Owner and additional accounts; Owner/Co-owner/Admin-only.
- `POST /api/auth/users/create` — creates a Member; Owner/Co-owner/Admin-only.
- `POST /api/auth/users/role` — changes Member/Admin/Co-owner roles; Owner/Co-owner-only. Co-owner may switch Member and Admin; only Owner can grant/remove Co-owner. Target sessions are revoked.
- `POST /api/auth/users/password` — changes an additional account password. Admin may target Members; Co-owner may target Members/Admins; Owner may target any additional account.
- `POST /api/auth/users/delete` — deletes an additional account. Admin may delete Members; Co-owner may delete Members/Admins; Owner may delete any additional account.
- `POST /api/auth/admin/credentials` — renames Owner or changes Owner password; Owner-only.
- `POST /api/auth/nvs-pin` — sets or replaces the six-digit local touchscreen NVS PIN; Owner/Co-owner-only. Admin can still inspect NVS through the web NVS routes but cannot change this PIN.
- `GET /api/status, GET /api/telemetry, GET /api/files` — require any authenticated session.
- `GET /api/files/read?path=<relative-path>` — returns a UTF-8 text preview of at most 1 KiB or a 16-byte-per-line hex/ASCII preview of the first 256 bytes for binary/invalid-UTF-8 files. Source files are limited to 64 KiB; larger previews return HTTP 413. The raw file is still downloadable through the separate authenticated download route.
- `GET /api/files/download?path=<relative-path>` — streams an SD-card regular file in 1 KiB chunks for any authenticated session; files larger than 8 MiB are rejected. The path is validated as a safe relative path and the response is sent as an attachment.
- `POST /api/files/upload?path=<relative-path>` — uploads one raw `application/octet-stream` request body to a new SD-card file. Owner/Co-owner/Admin-only and same-origin; Member sessions are rejected. The path must be a safe relative path inside an existing directory. Request bodies are capped at 8 MiB and received/written in 1 KiB chunks. Data is written to a temporary file in the same directory, flushed and closed, then renamed into place. Existing destination files return HTTP 409 and are never intentionally overwritten.
- `GET /api/clients` — returns recent HTTP clients; Owner/Co-owner/Admin-only. Entries include role and session ID for selective revocation.
- `POST /api/clients/revoke` — Owner may revoke any session including its own; Co-owner may revoke any other session including Owner; Admin may revoke other Admin/Member sessions only. Co-owner/Admin cannot revoke their own current session.
- `POST /api/clients/nudge` — notifies an active visitor; Owner/Co-owner/Admin-only.
- `GET /api/visitor/nudge-status` — unauthenticated login-page notification polling.
- `POST /api/output` — requires an authenticated session and same-origin request.

HTTP login failures are rate-limited per source IP. Five consecutive failures within a ten-minute window trigger a 30-second cooldown for that source; repeated lockouts increase progressively up to four minutes. Login attempts from a different source are not blocked by another visitor's failures. Requests from one source are also paced to at most one password-verification attempt per second. The local touchscreen NVS PIN check has its own five-failure/30-second cooldown and cannot block HTTP logins. Static HTML/CSS/JS files are public so the login page can load before authentication; device data and control endpoints are protected.

## HTTP client tracking

Every handled dashboard/API request records the client's IPv4 address and a coarse browser family derived from its User-Agent. The in-memory table has separate pools for nine authenticated observations and four grouped visitor observations; authenticated entries expire after ten minutes, visitor entries after three minutes, and records are considered active when seen within the last 60 seconds. A valid session cookie marks the client as logged in and associates the authenticated username and role (Owner, Co-owner, Admin or Member). Logout explicitly removes the authenticated observation before recording the same browser as a visitor again. Requests without a recognizable browser User-Agent are not added as anonymous visitor rows, preventing stray `Unknown` entries. `GET /api/clients` exposes this list only to authenticated Owner/Co-owner/Admin accounts. The browser Users page refreshes it while open, and the LVGL Web Clients page polls the same shared tracker while that page is selected. Visitor entries retain the existing IP/browser grouping and receive temporary IDs. A visible login page checks for notification updates every five seconds, while hidden tabs stop polling and resume immediately when shown. The server rejects polls that arrive more frequently than once every three seconds. Visitor rows expire after three minutes without requests; authenticated observations are retained for ten minutes. Browser autoplay restrictions may defer the sound until the visitor interacts with the page or the browser otherwise allows autoplay. Authenticated Owner, Co-owner, Admin and Member sessions do not poll for or receive visitor nudges; the LVGL visitor action updates the same notification sequence and uses the bell symbol.

This is request-based observation, not a Wi-Fi association list. In STA mode the ESP32 sees only clients that actually contact its HTTP server. The IP/browser pair is a practical grouping key, not a guaranteed physical-device identity: NAT, shared devices, browser privacy settings and identical User-Agent strings can cause multiple people/devices to appear as one entry. Records are RAM-only and reset when the ESP32 restarts.

## Owner/Co-owner/Admin Terminal and application logs

The browser includes a Terminal page in the sidebar for authenticated Owner/Co-owner/Admin accounts only. The navigation item is hidden for Members, and every Terminal HTTP endpoint independently requires a privileged session. Command submission also requires a same-origin request.

Normal ESP-IDF log capture is installed from `app_main` using ESP-IDF's `esp_log_set_vprintf()` output callback. It observes normal `ESP_LOG*` output from both application code and ESP-IDF components after the hook is installed. The callback copies and forwards the log output to the previously configured serial handler, so the USB Serial/JTAG console continues to receive the normal ESP-IDF output. The browser log stream keeps only `ESP_LOGI`, `ESP_LOGW`, and `ESP_LOGE` entries and renders them with separate severity colors. It does not capture direct `printf()` or the terminal command module's `console_printf()` output. ROM/bootloader messages emitted before `app_main` are not included.

The log history is a fixed RAM-only ring buffer of 80 entries (up to 192 characters per entry); it is not persisted to NVS or the SD card and is cleared on reboot. The browser requests entries by sequence cursor in small batches. Each response includes a per-boot identifier so a tab left open across an ESP32 restart can discard its stale cursor and resume from the new buffer. When entries are overwritten before a browser reads them, the response marks the overrun and the page reports that older entries were lost. The callback uses a short critical section for ring-buffer updates and forwards each log using the previous `vprintf` handler.

The browser command form reuses the existing `terminal_command.c` parser and its device command handlers. It accepts the same diagnostic commands as the USB Serial/JTAG console (for example `help`, `ina check`, `ina data`, `rtc check`, `dsb check`, `dsb data`, `pzdc data`, `pzac check`, `card check`, `disp check`, and `buzzer test`). The request is queued to a dedicated Core 0 worker rather than running inside an HTTPD handler; commands requesting Core 1 data continue to use the existing Core 1 request/response queue. Browser command text output is captured separately and displayed as plain text, without being injected into the ESP-IDF log stream. The physical USB Serial/JTAG terminal remains available and is serialized against browser command execution.

The browser API is intentionally **not** a general-purpose shell. It does not execute arbitrary system commands, scripts, or shell metacharacters; only the commands already recognized by the existing device command parser are available.

- `GET /api/terminal/logs?after=<sequence>&limit=<count>` — retrieves buffered normal `ESP_LOGI/W/E` entries after the supplied cursor, with a per-boot identifier; Owner/Co-owner/Admin-only.
- `POST /api/terminal/command` — submits one allow-listed command as a plain-text body; Owner/Co-owner/Admin-only and same-origin. Only one browser command may be in flight.
- `GET /api/terminal/command/result?id=<request-id>` — polls for the completed plain-text output of a submitted command; Owner/Co-owner/Admin-only.

The Terminal page polls the log stream while it is selected. Pause stops browser polling without stopping device logging or ring-buffer capture; Clear view only clears the current browser display and does not erase the device's ring buffer. The command transcript is browser-side and is not retained across page reloads.

**Security note:** these endpoints use the same HTTP session cookie as the rest of the dashboard. The Owner/Co-owner/Admin check limits access by account role, but the current HTTP-only transport does not encrypt the session cookie or command contents in transit. Keep the service on a trusted local network until HTTPS is implemented.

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

Sensor data comes from the shared Core 0 `device_data_snapshot_t`; HTTP handlers do not access I²C/UART drivers directly. Charging remains unavailable until a dedicated input source is added. Battery state-of-charge still needs a configured battery-capacity model. SD-card browsing, download, upload, folder creation, and deletion require support enabled plus an already-mounted card. File upload is create-only; the privileged management route can create folders and delete regular files or empty folders. Populated folders are never recursively deleted. Overwrite, rename, and copy/paste are not implemented. The Users pages display recently observed HTTP clients and whether each browser has an authenticated Owner, Co-owner, Admin or Member session.

- SD previews are limited to 64 KiB source files. Valid UTF-8 text returns at most 1 KiB; binary or invalid UTF-8 returns a hex/ASCII dump of the first 256 bytes. Downloads and uploads are capped at 8 MiB and stream in 1 KiB chunks. Upload and filesystem management are Owner/Co-owner/Admin-only and require a same-origin request and a safe relative path. Upload is create-only: existing targets are rejected, and the request body is written to a temporary file before rename. The management route supports folder creation and multi-selection deletion from the browser; deletion removes regular files or empty folders only. The Member role can browse and download but cannot upload or mutate the card. Overwrite, rename, recursive delete, and copy/paste are not provided. All FATFS operations share the storage-manager SD I/O mutex with the background telemetry writer; directory listing releases the mutex before streaming its HTTP response.
- Client monitoring uses separate fixed pools: up to 9 authenticated session observations (matching the total role quotas) and 4 grouped visitor observations. Multiple devices using the same account are tracked as separate authenticated sessions. Visitor overflow replaces the least-recently-seen visitor rather than displacing authenticated clients.
- Authentication uses nine static slots: four shared by Owner/Co-owner, three for Admin, and two for Members. Owner and Co-owner consume one shared pool; Admin is independent. When both Member slots are full, the least-recently-used Member idle for at least five minutes may be recycled for a new Member login. More recently active Members and every privileged session are protected. New Member admission is paused below 6 KiB current internal free heap or a 4 KiB largest-free-block threshold; this does not forcibly log out current sessions because clearing a static session record does not recover heap. A full Member pool with no eligible LRU victim returns `session_limit_reached`.

- Non-remembered Owner/Co-owner/Admin browser sessions request the browser's generic leave-page confirmation. If the page actually unloads, the browser sends a best-effort logout request; choosing to stay keeps the session active. Remembered Owner/Co-owner/Admin sessions do not attach this unload-logout guard, so closing/reloading the browser does not revoke their persistent verifier. Member sessions do not prompt and remain logged in when their tab is closed. Browser crashes, mobile app-manager closure, power loss and failed network delivery can prevent unload logout, so normal session expiry/revocation remains the fallback.


The authenticated file manager supports both the SD-card FATFS volume and the internal LittleFS volume (`/littlefs`). Internal-flash writes are Admin-only and same-origin protected. The explicit Format Flash action is destructive; normal boot and mount attempts never format the partition.
