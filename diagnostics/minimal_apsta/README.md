# Minimal AP+STA diagnostic

Creates the default STA and AP netifs and starts WIFI_MODE_APSTA, but never
configures STA credentials or calls esp_wifi_connect(). Uses the same
sdkconfig.defaults baseline as simple_wifi_ap, WPA2-PSK, PMF capable/not
required, channel 1 and HT20. Logs internal heap and AP association events.

Build in this directory with the ESP-IDF 6.1 environment using idf.py build.
This is temporary diagnostic firmware, not the production application.
The assistant will not flash it; the user controls hardware flashing.
