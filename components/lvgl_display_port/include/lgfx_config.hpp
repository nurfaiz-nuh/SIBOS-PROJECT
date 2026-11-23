#ifndef LGFX_CONFIG_HPP_
#define LGFX_CONFIG_HPP_

#pragma once

#include <stdint.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "main.h"

// ============================================================
// Display & touch hardware configuration
//
// Pin assignments come from main/include/main.h (board pin map).
// The ILI9341 panel and XPT2046 touch controller share the 80 MHz SPI2 bus.
// ============================================================

namespace LGFX_Config
{
    // Landscape, top-near-power
    constexpr uint_fast8_t PANEL_ROT = 6;
    constexpr uint_fast8_t TOUCH_ROT = 1;

    constexpr uint_fast16_t LCD_H_RES = 320;
    constexpr uint_fast16_t LCD_V_RES = 240;

    // ILI9341
    constexpr gpio_num_t TFT_SCLK = BOARD_SPI2_SCLK;
    constexpr gpio_num_t TFT_MOSI = BOARD_SPI2_MOSI;
    constexpr gpio_num_t TFT_MISO = BOARD_SPI2_MISO;
    constexpr gpio_num_t TFT_CS   = BOARD_LCD_CS;
    constexpr gpio_num_t TFT_DC   = BOARD_LCD_DC;
    constexpr gpio_num_t TFT_RST  = BOARD_LCD_RST;
    constexpr gpio_num_t TFT_BL   = BOARD_LCD_BL;

    // XPT2046
    constexpr gpio_num_t TOUCH_CS  = BOARD_TOUCH_CS;
    constexpr gpio_num_t TOUCH_IRQ = BOARD_TOUCH_IRQ;
}

/**
 * @brief LGFX device used by LVGL's built-in LovyanGFX driver.
 *
 * LVGL creates its own instance with `new LGFX()` and owns it, so no global
 * display object is exported here.
 */
class LGFX : public lgfx::LGFX_Device
{
private:
    lgfx::Panel_ILI9341 _panel_instance;
    lgfx::Bus_SPI       _bus_instance;
    lgfx::Light_PWM     _light_instance;
    lgfx::Touch_XPT2046 _touch_instance;

public:
    LGFX();
};

// Global LCD instance (defined in lgfx_config.cpp)
extern LGFX lcd;

#endif /* LGFX_CONFIG_HPP_ */
