#ifndef LGFX_CONFIG_HPP_
#define LGFX_CONFIG_HPP_

#pragma once

#include <stdint.h>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

// ============================================================
// Display & touch hardware configuration
//
// 80 MHz SPI wiring (Goouuu Tech ESP32-S3):
//   SCLK 12, MOSI 11, MISO 13, CS 10, DC 46, RST 9, BL 3
//   Touch CS 8
// ============================================================

namespace LGFX_Config
{
    // Landscape, top-near-power
    constexpr uint_fast8_t PANEL_ROT = 6;
    constexpr uint_fast8_t TOUCH_ROT = 1;

    constexpr uint_fast16_t LCD_H_RES = 320;
    constexpr uint_fast16_t LCD_V_RES = 240;

    // ILI9341
    constexpr gpio_num_t TFT_SCLK = GPIO_NUM_12;
    constexpr gpio_num_t TFT_MOSI = GPIO_NUM_11;
    constexpr gpio_num_t TFT_MISO = GPIO_NUM_13;
    constexpr gpio_num_t TFT_CS   = GPIO_NUM_10;
    constexpr gpio_num_t TFT_DC   = GPIO_NUM_46;
    constexpr gpio_num_t TFT_RST  = GPIO_NUM_9;
    constexpr gpio_num_t TFT_BL   = GPIO_NUM_3;

    // XPT2046
    constexpr gpio_num_t TOUCH_CS  = GPIO_NUM_8;
    constexpr gpio_num_t TOUCH_IRQ = GPIO_NUM_18;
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

#endif /* LGFX_CONFIG_HPP_ */
