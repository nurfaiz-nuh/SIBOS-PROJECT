#ifndef LGFX_CONFIG_HPP_
#define LGFX_CONFIG_HPP_

#pragma once

// ============================================================
// Display & touch hardware configuration
//
// Panel/touch rotation can be overridden from the build (-DLAGFX_PANEL_ROT=6
// etc.). If not defined, the default below matches "Landscape top-near-power".
//
// The old project (espidfs/test-lvgl/components/my_configs/include/lgfx_config.hpp)
// documented four board orientations:
//   Landscape top-near-power   : PANEL_ROT=6, TOUCH_ROT=1  (default)
//   Portrait  top-near-cable   : PANEL_ROT=5, TOUCH_ROT=3
//   Landscape top-far-power    : PANEL_ROT=4, TOUCH_ROT=1
//   Portrait  top-far-cable    : PANEL_ROT=7, TOUCH_ROT=3
//
// Rotation values are LGFX rotation codes (0-7). Values 4-7 are upside-down
// variants of 0-3.
// ============================================================

#ifndef LGFX_PANEL_ROT
#define LGFX_PANEL_ROT 6  // Landscape, top-near-power
#endif

#ifndef LGFX_TOUCH_ROT
#define LGFX_TOUCH_ROT 1
#endif

#include <stdint.h>
#include "sdkconfig.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "board_config.h"

// ============================================================
// Display & touch hardware configuration
//
// Pin assignments come from components/common/include/board_config.h (board pin map).
// The ILI9341 panel and XPT2046 touch controller share the 80 MHz SPI2 bus.
// ============================================================

namespace LGFX_Config
{
    // Rotation (overridable via -DLGFX_PANEL_ROT / -DLGFX_TOUCH_ROT)
    constexpr uint_fast8_t PANEL_ROT = LGFX_PANEL_ROT;
    constexpr uint_fast8_t TOUCH_ROT = LGFX_TOUCH_ROT;

    constexpr uint_fast16_t LCD_H_RES = CONFIG_DISPLAY_PORT_H_RES;
    constexpr uint_fast16_t LCD_V_RES = CONFIG_DISPLAY_PORT_V_RES;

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
