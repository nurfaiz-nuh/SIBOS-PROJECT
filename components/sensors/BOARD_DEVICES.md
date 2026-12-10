# Board Sensors and Peripheral Drivers

ESP-IDF 6.1 component for the board's INA226, DS3231, PZEM-004T
(V3.0 TTL) and PZEM-017 (RS485). All board GPIO assignments are read from
`components/common/include/board_config.h`; this component does not duplicate GPIO numbers.

## Public headers

- `devices_bus.h`: shared I2C0 bus lifecycle.
- `ina226_device.h`: INA226 measurements, calibration and ALERT callback.
- `ds3231_device.h`: RTC time/temperature and optional 1 Hz SQW.
- SD-card support is provided by `components/storage/include/sd_card.h`
  (SPI3 SDSPI/FATFS mount and unmount); the sensor component consumes its
  mounted-state API for system monitoring.
- `pzem004t.h`: PZEM-004T V3.0 TTL UART.
- `pzem017.h`: PZEM-017 Modbus RTU over MAX485.
- `pzem_common.h`: shared Modbus RTU CRC and transaction helpers.

## Important board prerequisites

1. **UART1 pins:** the current board map assigns UART1 TX/RX to GPIO19/GPIO20.
   The current sdkconfig enables ESP32-S3 USB Serial/JTAG, which also uses
   GPIO19/GPIO20. `pzem004t_init()` therefore rejects those pins while that
   console is enabled. Assign UART1 to two genuinely unused board pins in
   `board_config.h` before connecting the TTL PZEM-004T.
2. **MAX485 direction:** `BOARD_UART_RTS` is currently NC. Assign a free GPIO
   before calling `pzem017_init()`. Connect MAX485 DE and /RE together to that
   RTS GPIO; connect MAX485 DI/RO to UART2 TX/RX as appropriate. The driver
   uses ESP-IDF RS485 half-duplex mode.
3. **Logic voltage:** ESP32-S3 GPIOs are not 5 V tolerant. Verify the PZEM TTL
   TX and MAX485 RO output levels; use a suitable level shifter/divider if
   either can output 5 V. Cross TTL TX/RX and share GND.
4. **I2C and open-drain signals:** provide external SDA/SCL pull-ups to 3.3 V.
   INA226 ALERT and DS3231 SQW/INT are open-drain outputs; ensure their pull-ups
   are also to 3.3 V, never 5 V. The DS3231 SQW GPIO is configured as an input.
5. **INA226 calibration:** set `shunt_resistance_ohms` and
   `maximum_current_amps` to the actual shunt and intended range. Do not copy
   the example shunt value blindly.
6. **DS3231 SQW:** `ds3231_device_init(true)` selects/enables 1 Hz SQW.
   DS3231 INT/SQW is shared with alarm output; enabling SQW disables alarm
   interrupts on that pin.
7. **SPI3:** SPI3 and SD CS pins must be wired as declared in `board_config.h`.
   Mounting uses the mount path supplied to `sd_card_mount()`. Verify the SD
   breakout's signal levels are 3.3 V compatible.

## PZEM protocol notes

PZEM-004T V3.0 TTL and PZEM-017 both use Modbus RTU function 0x04 for their
measurement registers, but they are not electrically the same interface.
They use separate UART controllers here: UART1 for TTL PZEM-004T and UART2
for PZEM-017 through MAX485. They can be polled independently and even from
separate tasks. Each Modbus transaction on a given UART remains sequential.

Default serial settings are 9600 baud, 8 data bits, no parity, 1 stop bit.
PZEM-017's `stop_bits` is configurable because some module/firmware manuals
and listings differ; use the setting specified for the exact hardware revision.

PZEM-004T V3.0 defaults to the general address 0xF8 for a single device.
PZEM-017 defaults to address 0x01. If changing addresses, ensure they match
the values configured in the driver structs.

## Initialization sketch

```c
#include "devices_bus.h"
#include "ina226_device.h"
#include "ds3231_device.h"
#include "sd_card.h"
#include "pzem004t.h"
#include "pzem017.h"

// INA226 and DS3231 share the I2C master created by devices_i2c_init().
// INA226 calibration values must match the actual hardware.
ina226_device_config_t ina_cfg = {
    .address = INA226_I2C_ADDRESS_DEFAULT,
    .shunt_resistance_ohms = /* actual shunt in ohms */,
    .maximum_current_amps = /* intended measurement range */,
};

ESP_ERROR_CHECK(ina226_device_init(&ina_cfg));
ESP_ERROR_CHECK(ds3231_device_init(true)); // 1 Hz SQW
ESP_ERROR_CHECK(sd_card_mount("/sdcard", false));

pzem004t_config_t ac_cfg = pzem004t_default_config();
// Replace TX/RX with the valid UART1 GPIO assignments in board_config.h.
ESP_ERROR_CHECK(pzem004t_init(&ac_cfg));

pzem017_config_t dc_cfg = pzem017_default_config();
// BOARD_UART_RTS must be assigned and wired to MAX485 DE+/RE.
ESP_ERROR_CHECK(pzem017_init(&dc_cfg));
```

The sketch is illustrative; fill in the hardware-specific GPIOs and shunt
calibration before enabling the devices. The component does not initialize
these peripherals automatically from `app_main()`.

## Cross-core measurement data

`device_data.h` exposes a normalized `device_data_snapshot_t` containing:

- DS3231 calendar date/time, RTC temperature and validity/error flags.
- INA226 bus voltage, shunt voltage, current and power.
- PZEM-004T AC voltage, current, active power, energy, frequency, power factor and alarm.
- PZEM-017 DC voltage, current, power, energy and voltage alarms.
- A monotonically increasing sequence number and monotonic sample timestamp.

Two independent access methods are available:

1. **Direct shared snapshot:** call `device_data_get_snapshot(&snapshot, wait_ticks)`
   from either core. A FreeRTOS mutex protects the copy. Prefer zero wait ticks
   from time-sensitive code; handle `ESP_ERR_NOT_FOUND` before first publish.
2. **Queue delivery:** call `device_data_receive(&snapshot, wait_ticks)`.
   This consumes one item from the shared queue. The queue is single-consumer,
   not broadcast. When full, the publisher discards the oldest sample to keep
   the queue current.

Core 0 owns device polling and publishes a combined snapshot once per second.
Core 1 drains the queue without blocking its LVGL loop. LVGL widgets can map
these snapshot fields to labels/gauges; do not perform I2C/UART transactions
inside LVGL callbacks.

Example direct access from either core:

```c
#include "device_data.h"

device_data_snapshot_t values;
if (device_data_get_snapshot(&values, 0) == ESP_OK) {
    if (values.pzem017_valid) {
        float dc_voltage = values.pzem017.voltage_v;
        float dc_power = values.pzem017.power_w;
    }
    if (values.rtc_time_valid) {
        int year = values.date_time.tm_year + 1900;
    }
}
```

## Default startup policy and hardware-specific setup

The Core-0 monitor currently enables DS3231 with 1 Hz SQW, INA226, and both
PZEM drivers. The PZEM-017 defaults to automatic direction mode for the pictured
four-UART-pin adapter; no RTS pin is required. Manual RTS half-duplex remains
available by selecting `PZEM017_DIRECTION_MANUAL_RTS`.

PZEM-004T remains protected from GPIO19/20 whenever
`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED` or
`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG` is enabled. The current board map still
assigns GPIO19/20 to UART1, so its init is expected to be rejected until UART1
is moved to unused GPIOs.

INA226 is enabled in the monitor's default configuration for the reported R100
shunt: 0.100 ohm with a 0.8 A calibration range. This is the INA226
measurement/calibration span, not a board safety rating. Confirm the shunt
resistor wattage and module current rating before applying sustained load. If
the fitted shunt or module specification differs, update both calibration
values in `device_monitor_default_config()`.

The SD card driver is available but is not auto-mounted by the monitor. Select
a mount path and call `sd_card_mount()` after confirming the SPI3 wiring.

## INA226 R100 shunt configuration

The board's R100 marking is treated as a nominal 0.100 ohm (100 mΩ) shunt.
The device monitor now enables INA226 by default with:

- `ina226_shunt_resistance_ohms = 0.100f`
- `ina226_maximum_current_amps = 0.8f`

The 0.8 A value is the driver calibration range, selected just below the
INA226's ±81.92 mV shunt-input span. At 0.100 ohm, the theoretical IC input
span corresponds to ±0.8192 A. This is not a certified safe continuous-current
rating for the module: confirm the shunt resistor's wattage, module PCB/trace
rating, terminal rating and cooling before applying load. At 0.8 A the shunt
would dissipate approximately 0.064 W (I²R), assuming exactly 0.100 ohm.

The INA226 bus-voltage input itself is rated for a maximum 36 V common-mode
bus voltage per the TI device datasheet. Do not exceed that rating or the
module's own limits. If the actual R100 component is a different part/value
or a different shunt is fitted, update calibration accordingly.

## Independent connection checks and recovery

The Core-0 monitor does not require all sensors to be connected. Each enabled
device has its own lifecycle state: `UNINITIALIZED`, `READY`, `RECOVERING`,
or `UNAVAILABLE`. Disabled devices report `DISABLED`.

On the first polling cycle, each enabled device is initialized independently.
A failed initialization affects only that device. The other devices continue
initializing and polling normally. An unavailable device is retried every
3 seconds without restarting the ESP32.

Ready devices are polled every `poll_interval_ms` (default 10000 ms). A failed
read changes that device to `RECOVERING`; subsequent polls continue trying
its read operation. Three consecutive failed polls trigger deinitialization
and move it to `UNAVAILABLE`. After its independent 3-second retry interval,
the monitor attempts a fresh initialization. A successful poll returns its
state to `READY`.

Connectivity state, init attempt count, consecutive failures, last-success
monotonic timestamp, next retry timestamp, and last error are copied into
`device_data_snapshot_t` and are therefore visible through both the
mutex-protected direct API and the FreeRTOS queue. State changes are logged;
repeated failures between state transitions are not logged on every poll.

The current PZEM-004T GPIO19/20 USB Serial/JTAG protection remains in place.
While those pins are assigned to UART1 and the protected USB peripheral is
enabled, its initialization attempts will continue to fail independently
until UART1 is moved to safe GPIOs. This does not prevent other devices from
running.

## Project-local INA226 and DS3231 drivers

INA226 and DS3231 are implemented directly in this component using the ESP-IDF
I2C master API. They do not use ESP Component Registry packages, vendored
third-party source, or additional I2C helper components. Their public APIs are
provided by `ina226_device.h` and `ds3231_device.h`; implementation details
remain inside this component.

The INA226 implementation supports:
- Shunt/bus continuous conversion with 16-sample averaging and 588 us
  conversion times.
- Calibration from the configured shunt resistance and maximum current.
- Bus voltage, shunt voltage, current and power readings.
- The six hardware comparator modes exposed by `ina226_alert_t`, including
  active-high/active-low and transparent/latched alert output.
- Optional GPIO ALERT callback. A callback runs in GPIO ISR context and must
  therefore be ISR-safe.

The DS3231 implementation supports:
- Coherent seven-register time reads and seven-register time writes.
- 24-hour writes and both 12-hour and 24-hour reads.
- `struct tm` weekday/year-day fields and UTC-style `tm_isdst = 0`.
- Signed 0.25-degree temperature readings.
- Optional 1 Hz square-wave output. Since INT/SQW is shared, enabling SQW
  disables the alarm interrupt outputs.

Both devices add their own 7-bit I2C device handle to the shared I2C0 master
bus. Each device currently uses 100 kHz. Deinitializing one device removes
only that device handle; it does not tear down the shared bus.

The implementations are project-local code written against the register
descriptions in the official TI INA226 and Analog Devices DS3231 datasheets.
They intentionally implement only the features used by this project rather
than copying the complete API surface of the upstream component packages.
