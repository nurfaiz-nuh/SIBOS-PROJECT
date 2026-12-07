# Sensors and Board Device Drivers

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

This ESP-IDF component owns the board's sensors, measurement peripherals, and
shared device-monitoring infrastructure.

It contains the INA226, DS3231, DS18B20, PZEM-004T and PZEM-017 drivers,
together with the I2C/1-Wire bus support and the cross-core device-data snapshot.
The SPI3 SD-card/FATFS driver is owned by `components/storage`; the device
monitor only reports its mounted state. The existing
`CONFIG_DEVICES_*` Kconfig symbols and `device_*.h` public headers are retained
to keep current application code and presets compatible.

See [BOARD_DEVICES.md](BOARD_DEVICES.md) for driver details, wiring prerequisites,
initialization examples, and snapshot usage.
