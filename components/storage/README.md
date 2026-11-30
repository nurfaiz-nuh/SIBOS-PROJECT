# Storage manager

The storage component provides the read-only storage browser used by the LVGL
File Manager.

## SD Card

- Uses the existing SPI3 SDSPI/FATFS driver in `components/sensors`.
- Mount point: `/sdcard`.
- The card is mounted on demand when the File Manager opens the SD view.
- Mounting always passes `format_if_mount_failed=false`; the manager never
  formats an inserted card.
- Directory traversal rejects absolute paths, dot components, and unsafe path
  characters. Directory listings are capped at 64 entries.
- File previews are bounded and return printable text only. Binary file bytes
  are not displayed.
- The component does not create, rename, modify, or delete files.

## NVS Flash

NVS is presented as namespaces and typed key-value entries, not as a file
system. The browser lists namespaces, keys, types, partition statistics, and
bounded previews of scalar/string values. Blob contents are not exposed.

All NVS list, statistics, and value-read functions require the storage manager
to be unlocked first. Unlock calls the existing administrator password
verifier in `web_server`; it does not create an HTTP session. Locking the
manager denies subsequent NVS reads. The LVGL screen locks NVS and clears its
cached namespace/key list whenever the user switches back to SD Card or leaves
the File Manager.

The active product has a single configured administrator account. The NVS
browser is therefore protected by that account, rather than by a separate
role-management system. The same failed-login lockout is shared with web login.

## Safety scope

This first release is browse-only. No NVS writes, erases, namespace deletion,
SD-card writes, file creation, or file deletion are exposed. This prevents
accidental removal of Wi-Fi, administrator, or other application settings
while the storage layout is being validated on hardware.
