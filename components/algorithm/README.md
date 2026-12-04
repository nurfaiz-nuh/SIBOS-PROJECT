# Battery Algorithms

<div align="center">

![Status](https://img.shields.io/badge/Status-TODO-lightgrey?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-NOT%20VERIFIED-lightgrey?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

<!-- TODO: Replace the Status and Build badge values with verified project/module values. -->

This component contains a reusable state-of-charge estimator and chemistry-specific battery cell profiles.

## Estimator methods

- Coulomb counting integrates signed current over elapsed time using configured Ah capacity. Positive current means discharge; negative current means charge.
- Rested open-circuit-voltage correction interpolates a chemistry-specific OCV/SOC table. It is used only when a valid current reading confirms current is below the configured rest threshold.
- The OCV correction gain controls how strongly the coulomb estimate is corrected.
- Long sample gaps are ignored instead of being integrated as if sampling were continuous.
- The caller can seed the estimator with a trusted SOC value.

## Built-in MCU cell profile: Lishen LR1865LD

The manufacturer product page lists:
- Nominal capacity: 2.50 Ah at 0.2C.
- Standard voltage: 3.60 V.
- Voltage range: 2.5–4.2 V.
- Maximum charge current: 4.0 A.
- Maximum discharge current: 30 A.
- Electrochemical system: NCM/C+Si.

The estimator profile uses 2.50 Ah as its nominal capacity. It does not treat 30 A as the INA226 calibration range or a board-level current limit. The estimator has no OCV/SOC curve yet because the manufacturer listing does not publish a characterized curve. It must be seeded from a trusted SOC before coulomb counting can produce a percentage.

Official product listing: https://en.lishen.com.cn/content/details_617_2355.html

Lishen's separate LR1865LA model is listed at 2.00 Ah, which may explain confusion between model suffixes. Confirm the exact marking on the cell before treating the built-in profile as the final pack identity: https://en.lishen.com.cn/content/details_617_2354.html

## Hardware integration status

The active actual_last preset now enables INA226 and PZEM-017 measurement drivers:
- INA226 reports the MCU-cell rail voltage/current/power. The current calibration defaults to a 100 mΩ shunt and 0.8 A full-scale setting; verify the physical shunt marking and current path before using current for SOC.
- PZEM-017 reports the main 24 V battery measurements. Its configured direction mode is automatic and uses UART2 GPIO6/GPIO7.

The main battery pack is customer-identified as **24 V LiFePO4, 80 Ah (80,000 mAh)**. The rated capacity is exposed to the web telemetry and displayed in the Main Battery page. This capacity value is available for a future coulomb-counting estimator, but it is not itself an SOC estimate: the UI continues to show SOC as unavailable until a trusted initial SOC is provided or a validated pack-specific OCV/SOC curve is configured. No voltage-only percentage is inferred.

## Configuration is intentionally not guessed

Do not enable a generic voltage-to-percentage mapping. Single-cell Li-ion voltage depends on load, temperature, and rest time, and the LR1865LD manufacturer listing does not provide a full OCV/SOC characterization table. Verify INA226 current polarity (discharge must be positive to the estimator) and seed the estimator with a known SOC after the sensor is calibrated. A reversed shunt path must be compensated before enabling coulomb counting.

The estimator/profile component is algorithm infrastructure; it does not claim a live SOC value until a trusted seed and valid current samples are available.
