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

The storage component owns mounted-card access, shared FATFS serialization,
and the storage browser APIs used by the LVGL and web File Managers. It also
provides append-only text/CSV primitives for the telemetry component.

## SD Card

- Owns the SPI3 SDSPI/FATFS driver in `src/sd_card.c` and public API in
  `include/sd_card.h`.
- `sd_card_prepare()` reserves a 512-byte internal DMA-capable sector buffer
  early during application startup. Mounting reuses that buffer for one-sector
  bounce transfers rather than allocating a new DMA buffer during every
  unaligned SD read/write.
- Before SDSPI claims the configured CS pin, the driver resets its GPIO
  configuration and releases the SDK's software reservation. GPIO48 is also
  connected to the onboard WS2812 RGB LED data input on this board.
- `sd_shared_rgb_led.c` time-shares that pad: once shortly after startup and
  then every 60 seconds, it takes the shared SD I/O mutex, waits for current
  filesystem activity to finish, initializes Espressif's `led_strip` RMT backend (10 MHz, GRB/WS2812) and calls `led_strip_clear`
  while SPI3 is idle, and restores GPIO48 as SD CS output HIGH before releasing
  the mutex. A failed lock or LED update is skipped rather than interrupting
  an SD transaction. Keep other GPIO48 users out of this arrangement.
- Mount point: `/sdcard`.
- The card is mounted on demand when the File Manager opens the SD view.
- Mounting always passes `format_if_mount_failed=false`; the manager never
  formats an inserted card.
- Directory traversal rejects absolute paths, dot components, and unsafe path
  characters. Directory listings are capped at 64 entries.
- File previews refuse files larger than 64 KiB before opening them. Valid
  UTF-8 text previews show at most 1 KiB. Binary or invalid-UTF-8 previews show
  a 16-byte-per-line hex dump (offset, hex bytes, ASCII gutter) for the first
  256 bytes; the full file remains available through streamed download.
- The web-server download route streams regular files in 1 KiB chunks and
  refuses files larger than 8 MiB. It does not allocate the complete file in
  heap memory.
- `storage_manager_init()` creates the shared SD I/O mutex before any task
  starts. `storage_manager_sd_io_lock()` / `_unlock()` serialize FatFs calls
  across the telemetry writer and web handlers. The web directory listing
  copies its metadata while holding the lock, then sends the HTTP response
  after releasing it so a slow client cannot hold up SD writes.
- `storage_manager_sd_ensure_directory()` recursively creates relative
  directory paths. `storage_manager_sd_append_text()` opens in append mode,
  writes a header only when the file is new/empty, then flushes and closes.
  All relative paths are validated and the filesystem is never formatted.
- The web server separately provides privileged SD operations: create-only
  file upload, folder creation, and deletion of files or empty folders.
  Uploads stream in 1 KiB chunks to a same-directory temporary file and are
  renamed only after a successful flush/close. Existing files are never
  intentionally overwritten, and folder deletion is never recursive.

## Telemetry layout

The `telemetry` component writes only below `/sdcard/SIBOS/Telemetry`; it does
not alter existing root entries such as `System Volume Information`, `Test`,
or standalone test files. The physical `actual_test` macro profile currently
enables telemetry; the QEMU profile disables it. Kconfig builds expose
`STORAGE_TELEMETRY_ENABLE` under the Storage menu and require the device monitor
and SD-card device to be enabled.

```text
/sdcard/
├── System Volume Information/       # Existing Windows metadata; left alone
├── Test/                             # Existing user test folder; left alone
├── requirements-qemu-mouse.txt       # Existing user test file; left alone
└── SIBOS/
    └── Telemetry/
        ├── 2026/
        │   └── 12/
        │       └── 07/
        │           ├── electrical.csv
        │           ├── environment.csv
        │           └── system.csv
        └── unsynced/
            └── boot-XXXXXXXX/
                ├── electrical.csv
                ├── environment.csv
                └── system.csv
```

Daily folders use the local clock (RTC or a synchronized system clock). If no
trustworthy wall-clock time is available, samples go into a boot-specific
`unsynced` directory instead of being assigned a false date. Every CSV includes
local timestamp, epoch milliseconds (zero when unknown), monotonic uptime,
and the device-data snapshot sequence.

- `electrical.csv`: INA226 voltage/current/power and PZEM-004T/PZEM-017
  voltage/current/power/energy/frequency/power-factor/alarm/status fields.
- `environment.csv`: DS3231 temperature, ESP32-S3 die temperature (not
  ambient), and external DS18B20 temperature, each with a validity flag.
- `system.csv`: internal SRAM, PSRAM, NVS entry use, SD capacity, and Core 0/1
  stack watermarks.

The Core 0 monitor submits immutable snapshots to a bounded queue. A lower-
priority Core 0 writer batches up to four samples before appending each CSV;
SD I/O does not run inside the sensor polling function. The queue has eight
slots; if the writer cannot keep up, the newest snapshot is dropped and a
warning is logged. CSV headers are added only to new/empty files. There is no
automatic retention/deletion policy in this first version, so the daily logs
will grow until an operator removes or archives them. No existing user files
are rotated or deleted.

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
The web upload and filesystem-management routes are separate from the LVGL
manager and require `web_auth_require_admin_session()` (Owner, Co-owner or
Admin; never Member), a same-origin request, and safe relative paths. Uploads
are capped at 8 MiB and stream 1 KiB chunks into a temporary file before
rename; existing destinations are rejected. Folder creation only creates a
child of an existing directory. Deletion accepts regular files and empty
folders only; `rmdir()` prevents recursive deletion of populated folder trees.
Overwrite, rename, recursive delete, and copy operations are not exposed. Never
buffer an entire upload in internal SRAM.

## SD early-mount diagnostic

The physical `actual_test` macro profile enables
`SIBOS_MACRO_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT` in
`components/common/include/project_config.h`. The QEMU macro profile keeps
the option disabled. Set the physical macro to `0` to return to normal
on-demand mounting. Kconfig-based builds expose the equivalent
`STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT` option under Storage.

When enabled, `app_main()` reserves the SD DMA buffer and attempts one
SDSPI/FATFS mount before starting Wi-Fi, HTTP, LVGL, or the device monitor.
The first result is cached: a failed attempt is not silently repeated when the
File Manager is opened later. Existing media is never formatted. The physical
test profile also enables verbose compile-time logging and applies runtime log
filters to the SD initialization components so the first failing command can be
identified.


## Internal flash (LittleFS)

The `storage` data partition is mounted at `/littlefs` through `joltwallet/littlefs`. It is independent of the NVS key-value partition and the SD-card FATFS mount at `/sdcard`. The LittleFS mount uses `format_if_mount_failed = false`; startup never formats a non-empty volume. On first boot, STORAGE_AUTO_FORMAT_BLANK_LITTLEFS scans the entire partition and initializes it only when every byte is erased (0xFF). Any non-empty partition is left untouched, preserving legacy SPIFFS contents and damaged filesystems for diagnosis.

The storage manager serializes LittleFS operations and provides bounded directory listings and text-only previews (64 KiB maximum file size). The web file manager exposes listing, preview, streaming download, Admin-only upload/create/delete operations, and an explicit Admin-only format endpoint. Directories must be empty before deletion. Uploads are capped at 8 MiB, use same-directory temporary files, and never overwrite an existing file.

Changing the partition subtype from SPIFFS to LittleFS does not convert any existing SPIFFS data. If a device contains a SPIFFS volume from older firmware, keep that firmware/partition configuration available long enough to back up the contents. Only use the explicit **Format Flash** action after verifying that the old data is no longer needed; formatting erases the complete 8 MiB partition.
