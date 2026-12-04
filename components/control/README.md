# Board Control Manager

<div align="center">

![Status](https://img.shields.io/badge/Status-Implemented-success?style=for-the-badge)
![Build](https://img.shields.io/badge/Build-Verified-success?style=for-the-badge)
![ESP--IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue?style=for-the-badge&logo=espressif)
![Target](https://img.shields.io/badge/Target-ESP32--S3-orange?style=for-the-badge&logo=espressif)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?style=for-the-badge&logo=github)](https://github.com/nurfaiz-nuh/SIBOS-PROJECT)
[![ESP-IDF Docs](https://img.shields.io/badge/ESP--IDF-Documentation-E7352C?style=for-the-badge&logo=espressif)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/)

</div>

The `control` component is the single owner of the active-high board output, its physical toggle switch, and the active buzzer. Both the physical switch and the authenticated web dashboard issue commands through this component.

## Hardware assignments

GPIO assignments are defined in `components/common/include/board_config.h`. Electrical behavior is selected separately in **menuconfig → Board control**.

| Signal | GPIO | Mode | Electrical behavior |
|---|---:|---|---|
| `BOARD_OPTO_AND_LED` | GPIO17 | Output | Active-high; HIGH = ON |
| `BOARD_SWITCH_INPUT` | GPIO16 | Input | Active level and internal pull resistor are configurable |
| `BOARD_BUZZER_SPEAK` | GPIO15 | Output | Active-high or active-low is configurable |

**Current defaults:** the buzzer is active-high (HIGH = beep), and the switch is active-high (HIGH = ON) with the internal pull-down enabled. This matches a switch that connects GPIO16 to 3.3 V in the ON position and leaves it LOW when open/OFF.

For an active-low switch that closes to GND, select **LOW = ON** and **internal pull-up**. Select **no internal pull** only when the input has a suitable external bias resistor. A floating input can cause false transitions.

Use a suitable transistor or MOSFET driver if the active buzzer requires more current than an ESP32-S3 GPIO can safely provide; do not power a higher-current buzzer directly from the GPIO.

## Output arbitration

There is one state owner and one output-writing function. The HTTP `/api/output` handler calls `control_manager_set_output()`; the hardware-switch task calls the same internal setter after its debounce interval.

- The latest accepted action wins: a later web request can override the physical switch, and a later stable physical switch transition can override the web request.
- The output state is retained in NVS under namespace `board_control`, key `output_on`. Each successful HIGH/LOW transition is committed before the GPIO change; the last saved state is restored when `control_manager_init()` configures the output after reset. A first boot with no saved key defaults to OFF. This is a software restore after reset, not electrical pin hold during the reset interval.
- The buzzer starts at its configured inactive level, so an active-low buzzer idles HIGH and an active-high buzzer idles LOW.
- The switch's raw GPIO level is converted to a logical ON/OFF value using the selected active level. The status API reports this logical switch state, not the raw voltage.
- If the switch is already logically ON at boot, it is placed in a boot lockout so that the already-held switch does not overwrite the restored output state. The saved output remains unchanged until the user sends a web command, or the physical switch is moved logically OFF and then ON.
- A web command releases the boot lockout. After that, later physical switch transitions are accepted normally.
- Repeating a command that leaves the output at its existing level does not write NVS or cause another buzzer beep. The HTTP output response includes `output_changed`, allowing the website to play a browser-side confirmation sound only after a successful transition.

The HTTP status endpoint reports the output state, logical physical-switch state, whether the boot lockout is active, and the source of the most recent output command.

## Interrupt and debounce

The switch GPIO is configured for `GPIO_INTR_ANYEDGE`. The GPIO ISR service is installed once with `ESP_INTR_FLAG_IRAM`, and the switch handler is declared `IRAM_ATTR`.

The ISR is deliberately small:

1. Read `esp_timer_get_time()` to timestamp the edge.
2. Record the timestamp and edge sequence under an ISR-safe critical section.
3. Notify the switch task with `vTaskNotifyGiveFromISR()`.

No output GPIO writes, buzzer delays, logging, or blocking operations run inside the ISR. The task waits until the input has remained stable for the debounce interval, samples GPIO16, and checks that another edge did not arrive during the sample. It then normalizes the sampled level according to the configured switch polarity.

`CONTROL_MANAGER_ENABLE` selects both `ESP_TIMER_IN_IRAM` and `FREERTOS_IN_IRAM`; the timestamp read and FreeRTOS notification path therefore remain callable while the flash cache is disabled. The control manager is initialized on Core 0 before the Wi-Fi/HTTP server and before the device monitor initializes INA226.

## Independent buzzer diagnostic

The USB Serial/JTAG terminal includes a `buzzer test` command. It requests one pulse from the buzzer task without changing `BOARD_OPTO_AND_LED` or depending on a physical-switch transition.

Run it after the terminal reports that its command console is ready:

```text
device> buzzer test
```

The `control_manager` log reports the GPIO number, commanded active level, polarity, and configured pulse duration. A GPIO write error is now logged explicitly. The command uses the same buzzer task and GPIO output function as normal operation, so it is a focused test of the firmware's buzzer-control path.

For a more easily observed test pulse, temporarily increase the beep duration to **500–1000 ms** in menuconfig, rebuild, and manually flash. The normal default remains 80 ms.

A successful command response only means the test request was queued. A `Buzzer pulse` log confirms the buzzer task ran and attempted the configured GPIO transition; it does not prove that the voltage reaches the external buzzer or that the module's trigger polarity and supply wiring are correct.

## Electrical and timing configuration

Open **menuconfig → Board control**. The options are available when `CONFIG_CONTROL_MANAGER_ENABLE=y` and the project-wide feature gate is enabled.

| Kconfig option | Default | Meaning |
|---|---|---|
| `CONFIG_CONTROL_BUZZER_ACTIVE_HIGH` / `CONFIG_CONTROL_BUZZER_ACTIVE_LOW` | Active-high | Select whether HIGH or LOW energizes the buzzer |
| `CONFIG_CONTROL_SWITCH_ACTIVE_HIGH` / `CONFIG_CONTROL_SWITCH_ACTIVE_LOW` | Active-high | Select which raw input level means logical switch ON |
| `CONFIG_CONTROL_SWITCH_PULL_UP` / `_PULL_DOWN` / `_PULL_NONE` | Pull-down | Enable the internal pull-up, pull-down, or neither |
| `CONFIG_CONTROL_SWITCH_DEBOUNCE_MS` | 40 ms | Stable input time before accepting a switch transition |
| `CONFIG_CONTROL_BUZZER_BEEP_DURATION_MS` | 80 ms | Duration of each active-level buzzer pulse |

The buzzer task generates one pulse at the configured active level for each accepted change of the output state. A short sequence of output changes is played as separate pulses without delaying the HTTP request or switch task. The allowed duration range is 10–1000 ms. The value is converted to FreeRTOS ticks, so actual pulse duration follows the configured tick resolution.

The project-wide master switch is `CONFIG_SIBOS_APPLICATION_FEATURES_ENABLE`, defined in `components/common/Kconfig`. Component-specific settings remain in this component's `Kconfig`; shared configuration macros are provided by `components/common/include/project_config.h`. See [common configuration architecture](../common/README.md).

## Public API

Header: `include/control_manager.h`

- `control_manager_init()` — configure GPIOs, start tasks, and register the switch interrupt.
- `control_manager_set_output(enabled, source)` — set the output through the shared arbiter.
- `control_manager_get_status(status)` — read output, logical switch, and boot-lockout state.
- `control_manager_source_name(source)` — get the source label for status display/logging.

Initialize this component once from task context before calling `web_server_init()`. Do not write `BOARD_OPTO_AND_LED` or `BOARD_BUZZER_SPEAK` directly from other components.

## Validation checklist

- [ ] Active-high buzzer beeps at HIGH and idles LOW.
- [ ] Active-low buzzer beeps at LOW and idles HIGH.
- [ ] Switch active-high + pull-down reports ON when the pin is HIGH.
- [ ] Switch active-low + pull-up reports ON when the pin is LOW.
- [ ] First boot with no saved output key defaults to OFF.
- [ ] Saved HIGH and LOW states are restored after software reset and power cycle.
- [ ] A switch already ON at boot does not overwrite the restored state.
- [ ] Boot-held switch OFF then ON enables the output.
- [ ] Web ON/OFF commands work while the switch is in either position.
- [ ] A newer web or physical-switch action overrides the older action.
- [ ] Contact bounce produces one accepted transition.
- [ ] Each actual output state change produces one buzzer pulse.
- [ ] HTTP status reports switch state, boot lockout, and last command source.

Physical behavior must still be verified with the user's switch, buzzer, board wiring, and power arrangement. A successful firmware build does not verify external wiring or buzzer drive current.

## Related documentation

- [Common project configuration and board pin map](../common/README.md)
- [Wi-Fi manager and HTTP server](../web_server/README.md)
- [Application task ownership](../../main/README.md)
