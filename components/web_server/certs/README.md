# Generated TLS material (local only)

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

This directory is for local certificate-generation output used by the planned HTTPS version.

Run `tools/generate_web_cert.sh <device-ip-address>` to create a local CA and a device certificate, or use `--reissue-server <new-ip>` to renew the device certificate with the existing CA.

Generated files are ignored by Git. Never publish `ca.key` or `server.key`. Keep the CA signing key private and backed up securely. The public certificate files are also kept out of the source repository because they identify a particular development network/device.

The current firmware uses plain HTTP and does not require any file in this directory.
