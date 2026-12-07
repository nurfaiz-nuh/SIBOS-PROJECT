# Storage manager

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

The storage component provides the read-only storage browser used by the LVGL
File Manager.

## SD Card

- Owns the SPI3 SDSPI/FATFS driver in `src/sd_card.c` and public API in
  `include/sd_card.h`.
- `sd_card_prepare()` reserves a 512-byte internal DMA-capable sector buffer
  early during application startup. Mounting reuses that buffer for one-sector
  bounce transfers rather than allocating a new DMA buffer during every
  unaligned SD read/write.
- Before SDSPI claims the configured CS pin, the driver resets its GPIO
  configuration and releases the SDK's software reservation. This allows
  GPIO48 to be reused even when it is also connected to an onboard RGB LED
  data input; it does not electrically disconnect or remove the LED.
- Mount point: `/sdcard`.
- The card is mounted on demand when the File Manager opens the SD view.
- Mounting always passes `format_if_mount_failed=false`; the manager never
  formats an inserted card.
- Directory traversal rejects absolute paths, dot components, and unsafe path
  characters. Directory listings are capped at 64 entries.
- File previews refuse files larger than 64 KiB before opening them and
  return at most 1 KiB of printable text. Binary file bytes are not displayed.
- The web-server download route streams regular files in 1 KiB chunks and
  refuses files larger than 8 MiB. It does not allocate the complete file in
  heap memory.
- The storage-manager component itself remains focused on mounted-card
  access and local previews. The web server separately provides a privileged,
  create-only upload route; it writes the request body in 1 KiB chunks to a
  same-directory temporary file and renames it after a successful flush/close.
  Existing files are never intentionally overwritten.

## NVS Flash

NVS is presented as namespaces and typed key-value entries, not as a file
system. The browser lists namespaces, keys, types, partition statistics, and
bounded previews of scalar/string values. Blob contents are not exposed.

All local NVS list, statistics, and value-read functions require the storage
manager to be unlocked first. The touchscreen prompt uses a six-digit NVS PIN
whose salted PBKDF2-HMAC-SHA256 verifier is stored separately from the Owner
account password in the web-auth NVS namespace. Owner or Co-owner can set or
change this PIN from the authenticated web dashboard; Admin cannot change it.
The touchscreen worker verifies the PIN through web authentication outside
the LVGL task, then opens the storage manager's NVS-read gate. The UI also has
a local five-failure/30-second lockout. Locking the manager denies subsequent
local NVS reads. The LVGL screen locks NVS and clears its cached namespace/key
list whenever the user switches back to SD Card or leaves the File Manager.

The web NVS inspection endpoints remain available to Owner, Co-owner and Admin
sessions. Members cannot inspect NVS through the web API or change the local
PIN. The PIN is not a substitute for account authentication and does not
create an HTTP session.

## Safety scope

The local LVGL storage manager remains non-mutating: it does not expose NVS
writes, erases, namespace deletion, SD file creation, rename, or deletion.
Authenticated Owner/Co-owner/Admin/Member web sessions may download SD files.
The web upload route is separate from the LVGL manager and requires
`web_auth_require_admin_session()` (Owner, Co-owner or Admin; never Member),
a same-origin request, a safe relative path, and a maximum 8 MiB body. It
receives 1 KiB chunks into a temporary file in the destination directory,
flushes and closes that file, then renames it into place. Existing destinations
are rejected; overwrite, rename, and delete routes are not exposed. Never
buffer an entire upload in internal SRAM.

## SD early-mount diagnostic

The physical `actual_test` macro profile enables
`SIBOS_MACRO_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT` in
`components/common/include/project_config.h`. The QEMU macro profile keeps
the option disabled. Set the physical macro to `0` to return to normal
on-demand mounting. Kconfig-based builds expose the equivalent
`STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT` option under Storage diagnostics.

When enabled, `app_main()` reserves the SD DMA buffer and attempts one
SDSPI/FATFS mount before starting Wi-Fi, HTTP, LVGL, or the device monitor.
The first result is cached: a failed attempt is not silently repeated when the
File Manager is opened later. Existing media is never formatted. The physical
test profile also enables verbose compile-time logging and applies runtime log
filters to the SD initialization components so the first failing command can be
identified.
