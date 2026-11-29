# wifi_manager

Active ESP-IDF component for the device's raw Wi-Fi station lifecycle.

## Current scope

- Initializes NVS, ESP-NETIF, the default event loop and the ESP-IDF Wi-Fi driver.
- Creates only the default station network interface and explicitly selects `WIFI_MODE_STA`.
- Starts disconnected at boot. A connection is attempted only when the top-panel form submits an SSID and password.
- Reports association, DHCP/IP acquisition, connected and failure states through a thread-safe status snapshot.
- Keeps credentials in Wi-Fi driver RAM (`WIFI_STORAGE_RAM`); credentials are not persisted across reboot.
- Does not create a Soft-AP, automatically reconnect, or fall back to AP mode.

## Configuration

- `CONFIG_WIFI_MANAGER_ENABLE` enables station support. It defaults on for the physical LGFX display backend and off for virtual/QEMU presets.
- `include/wifi_config.h` is the single hostname configuration point: `WIFI_CONFIG_HOSTNAME`.
- Top-panel SSID and password input is owned by `components/lvgl_ui/src/widgets/insert_wifi.c`; it submits credentials through the public manager API.

## Public API

- `wifi_manager_init()`: initialize and start STA mode without connecting.
- `wifi_manager_connect(ssid, password)`: attempt one connection using in-memory credentials.
- `wifi_manager_get_status(status)`: copy the latest thread-safe connection snapshot.
- `wifi_manager_status_message(status)`: obtain a user-facing message for the snapshot.

## Future direction

STA/AP fallback and AP-mode lifecycle can be added later without moving credentials or Wi-Fi event handling into LVGL. Keep ESP-IDF event callbacks free of LVGL operations; the top panel polls the status snapshot from LVGL's timer context.
