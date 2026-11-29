# Sensors and Board Device Drivers

This ESP-IDF component owns the board's sensors, measurement peripherals, and
shared device-monitoring infrastructure.

It contains the INA226, DS3231, PZEM-004T, PZEM-017, and SD-card drivers, together
with the I2C bus helpers and the cross-core device-data snapshot. The existing
`CONFIG_DEVICES_*` Kconfig symbols and `device_*.h` public headers are retained
to keep current application code and presets compatible.

See [BOARD_DEVICES.md](BOARD_DEVICES.md) for driver details, wiring prerequisites,
initialization examples, and snapshot usage.
