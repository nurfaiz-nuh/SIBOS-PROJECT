#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

/**
 * @file board_config.h
 * @brief Board pin map - single source of truth for external wiring.
 *
 * Target board: Goouuu Tech ESP32-S3 (ESP32-S3-WROOM-1)
 *
 * Rules for this file:
 *  - Every external signal is declared here exactly once.
 *  - Drivers, tasks and components include this header instead of hard-coding
 *    GPIO numbers.
 *  - Signals that are not wired yet use BOARD_PIN_NC and can be assigned
 *    later without touching driver code.
 *
 * Bus status:
 *  - SPI2 : display (ILI9341) and touch (XPT2046) - in use.
 *  - SPI3 : reserved for future peripherals.
 *  - I2C  : reserved for future peripherals.
 *  - UART : reserved for future peripherals / external devices.
 */

#include <soc/gpio_num.h>

/** Signal is not connected or has not been assigned yet (GPIO_NUM_NC, -1). */
#define BOARD_PIN_NC GPIO_NUM_NC

/* ==========================================================================
 * SPI2 - display and touch (in use, 80 MHz write clock)
 *
 * The ILI9341 panel and the XPT2046 touch controller share this bus.
 * ========================================================================== */

#define BOARD_SPI2_SCLK GPIO_NUM_12
#define BOARD_SPI2_MOSI GPIO_NUM_11
#define BOARD_SPI2_MISO GPIO_NUM_13

/* ILI9341 display */
#define BOARD_LCD_CS  GPIO_NUM_10
#define BOARD_LCD_DC  GPIO_NUM_46
#define BOARD_LCD_RST GPIO_NUM_9
/* The former backlight GPIO is now assigned to BOARD_DALLAS_SENSE. */
#define BOARD_LCD_BL  BOARD_PIN_NC

/* XPT2046 touch controller */
#define BOARD_TOUCH_CS  GPIO_NUM_8
#define BOARD_TOUCH_IRQ GPIO_NUM_18

/*
 * NOTE: LovyanGFX currently polls the touch controller, so the IRQ line is
 * declared for reference but not attached in lgfx_config.cpp (pin_int = -1).
 * Set cfg.pin_int to BOARD_TOUCH_IRQ there to enable interrupt-driven touch.
 */

/* ==========================================================================
 * SPI3 - reserved
 *
 * Not wired on the current board. Assign real GPIOs here before enabling an
 * SPI3 device; the matching host is SPI3_HOST (see lgfx_config.cpp for SPI2).
 * ========================================================================== */

#define BOARD_SPI3_SCLK  GPIO_NUM_47
#define BOARD_SPI3_MOSI  GPIO_NUM_21
#define BOARD_SPI3_MISO  GPIO_NUM_14
#define BOARD_SD_CARD_CS GPIO_NUM_48

/* ==========================================================================
 * I2C - reserved
 *
 * Not wired on the current board. Assign real GPIOs here before enabling an
 * I2C master.
 * ========================================================================== */

#define BOARD_I2C_SDA GPIO_NUM_1
#define BOARD_I2C_SCL GPIO_NUM_2
#define BOARD_INA_ALR GPIO_NUM_38
#define BOARD_RTC_SQW GPIO_NUM_45

/* ==========================================================================
 * UART - reserved
 *
 * UART0 is the default USB-serial console on the ESP32-S3. These aliases are
 * for an external device on a spare UART.
 * ========================================================================== */

#define BOARD_UART_TX1 GPIO_NUM_4
#define BOARD_UART_RX1 GPIO_NUM_5
#define BOARD_UART_TX2 GPIO_NUM_6
#define BOARD_UART_RX2 GPIO_NUM_7
#define BOARD_UART_CTS BOARD_PIN_NC
#define BOARD_UART_RTS BOARD_PIN_NC

/* ==========================================================================
 * Digital I/O
 * ========================================================================== */

/* On-board BOOT button / strapping pin (active low). */
#define BOARD_BUTTON_BOOT GPIO_NUM_0

/* Free GPIOs broken out on the board headers; assign when used. */
#define BOARD_BUZZER_SPEAK GPIO_NUM_15
#define BOARD_OPTO_AND_LED GPIO_NUM_16
#define BOARD_SWITCH_INPUT GPIO_NUM_17
#define BOARD_DALLAS_SENSE GPIO_NUM_3

#endif /* BOARD_CONFIG_H */
