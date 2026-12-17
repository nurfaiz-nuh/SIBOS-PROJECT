# wifi_manager

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

ESP-IDF Wi-Fi lifecycle manager for STA connectivity, persistent networks, recovery Soft-AP and SNTP time.

## Lifecycle

- Initializes NVS, ESP-NETIF, the default event loop and the Wi-Fi driver.
- Starts in AP+STA mode with a WPA2-protected recovery AP, including on first boot.
- If a saved station network exists, it is attempted automatically while the recovery AP remains available.
- The recovery AP remains available after STA receives a DHCP address; AP and STA share the radio channel in AP+STA mode.
- If the station fails to connect at boot or later disconnects, the recovery AP remains available and the manager retries indefinitely with bounded exponential backoff (1, 2, 4, 8, 16, then 30 seconds).
- If no network is saved, the recovery AP remains available so the user can enter another network from the device UI. During automatic retry backoff, the current saved network can be disconnected or replaced with another saved network.

The default recovery AP SSID is `SIBOS-Setup`. By default, a random password is generated on first initialization and stored in the Wi-Fi manager NVS namespace. The password is shown on the device's Wi-Fi configuration page, but is not printed in the serial log. The AP uses `192.168.4.1`.

When the HTTP server component is enabled, its dashboard is reachable through the recovery AP at `http://192.168.4.1/` while the AP is active.

## Saved networks

Up to five networks are stored in the dedicated `wifi_mgr` NVS namespace. Entries are ordered from most-recently connected to least-recently connected. Credentials are persisted only after the station obtains an IP address. The top-panel Saved Networks dialog can connect to or forget an entry.

The virtual/QEMU preset keeps the Wi-Fi radio disabled but supplies four in-memory simulated access points to the Saved Networks dialog. Each sample SSID begins with the prefix Exist_; its password is the remainder of the SSID after that prefix. For example, Exist_Demo_Home_2.4G accepts Demo_Home_2.4G. A manually entered connection succeeds only when the SSID starts with Exist_ and the password matches that suffix exactly. Successful connections are added to the Saved Networks list (most recent first), where they can be connected again or removed. Unknown SSIDs and incorrect passwords produce distinct failure statuses. The sample list and simulated connection state reset when the simulator restarts. Manual and saved-network connection attempts remain in a simulated CONNECTING state for three seconds before reporting success or a credential/AP error, giving the LVGL spinner time to animate. No real Wi-Fi radio or network traffic is involved.

Wi-Fi credentials and the generated recovery-AP password are stored in NVS. They are not encrypted by this component itself; enable ESP-IDF NVS encryption / flash encryption in a production build to protect them at rest.

## Network time

After STA receives an IP address, the manager starts SNTP using `pool.ntp.org`. The POSIX timezone configured by `CONFIG_WIFI_MANAGER_TIMEZONE` is applied before converting synchronized epoch time to local wall-clock time. The default `WIB-7` is Western Indonesia Time (UTC+7).

The UI can preview the synchronized local time and save it into the DS3231. The preference to use network time is stored in NVS. When enabled, subsequent SNTP syncs are also queued to the RTC; when disabled, manual RTC editing remains in control.

## Configuration

- `CONFIG_WIFI_MANAGER_ENABLE` enables the real Wi-Fi radio manager, saved networks and SNTP. It defaults on for the physical LGFX display backend and off for virtual/QEMU presets.
- `CONFIG_WIFI_MANAGER_MODE_APSTA` is the normal AP+STA mode and remains the default.
- `CONFIG_WIFI_MANAGER_MODE_AP_ONLY` runs only the recovery Soft-AP for isolated AP association/DHCP testing. STA connection APIs return `ESP_ERR_NOT_SUPPORTED`.
- `CONFIG_WIFI_MANAGER_MODE_STA_ONLY` runs only the STA interface, skips saved-network auto-connect, and performs a startup scan. The scan logs SSID, channel, RSSI and readable authentication mode; manual connections remain available through the device UI.
- WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS supplies removable sample SSIDs in the virtual Saved Networks dialog. It defaults on only for QEMU builds where the real Wi-Fi manager is disabled.
- `CONFIG_WIFI_MANAGER_AP_SSID` sets the recovery AP SSID.
- `CONFIG_WIFI_MANAGER_AP_PASSWORD` optionally sets a fixed AP password; leave it empty to generate and persist a random password.
- `CONFIG_WIFI_MANAGER_TIMEZONE` sets the POSIX timezone used for local network time.
- `include/wifi_config.h` remains the single hostname configuration point: `WIFI_CONFIG_HOSTNAME`.

## Public API

- `wifi_manager_init()`: initialize the configured AP+STA, AP-only or STA-only radio mode; load NVS settings and auto-connect only in normal AP+STA mode.
- `wifi_manager_connect(ssid, password)`: attempt STA connection and save credentials after DHCP succeeds.
- `wifi_manager_disconnect()`: disconnect STA without removing its saved credentials and restore the recovery AP.
- `wifi_manager_get_saved_networks()`, `wifi_manager_connect_saved()`, `wifi_manager_remove_saved_network()`: manage the saved-network list.
- `wifi_manager_get_ap_info()`: read recovery AP SSID/password/IP and active state.
- `wifi_manager_get_network_time()`: read SNTP-synchronized local time and sync generation.
- `wifi_manager_get_network_time_enabled()`, `wifi_manager_set_network_time_enabled()`: read/write the automatic RTC synchronization preference.
- `wifi_manager_get_status()`: copy the latest thread-safe STA/AP connection snapshot.

ESP-IDF event callbacks never access LVGL. The top panel polls manager state from the LVGL timer context and submits RTC updates through the existing device-monitor queue.

## Saved station reconnection

When AP+STA startup finds a saved station network, the manager attempts it automatically while keeping the recovery SoftAP available. Failed or interrupted connections are retried indefinitely with exponential delays of 1, 2, 4, 8, 16, then 30 seconds (30 seconds maximum). A successful DHCP lease resets the delay to one second for any later disconnect. Selecting **DISCONNECT** explicitly disables automatic reconnect until the user starts another connection; saved credentials are retained. While waiting between retries, the matching saved-network row displays **DISCONNECT**, and another saved network can be selected to replace the pending retry.
