#include <LovyanGFX.hpp>

#include "lgfx_config.hpp"

// ============================================================
// LGFX constructor
// ============================================================

LGFX::LGFX()
{
    // -------------------------
    // Display SPI bus
    // -------------------------
    {
        auto cfg = _bus_instance.config();
        cfg.spi_host = SPI2_HOST;
        cfg.spi_mode = 0;
        cfg.spi_3wire = false;
        cfg.dma_channel = SPI_DMA_CH_AUTO;
        cfg.freq_write = 80000000;
        // cfg.freq_read = 8000000;
        cfg.pin_sclk = LGFX_Config::TFT_SCLK;
        cfg.pin_mosi = LGFX_Config::TFT_MOSI;
        cfg.pin_miso = LGFX_Config::TFT_MISO;  // Required for XPT2046 touch reads
        cfg.pin_dc   = LGFX_Config::TFT_DC;
        _bus_instance.config(cfg);
        _panel_instance.setBus(&_bus_instance);
    }

    // -------------------------
    // PWM backlight
    // -------------------------
    {
        // auto cfg = _light_instance.config();
        // cfg.pin_bl = LGFX_Config::TFT_BL;
        // cfg.invert = false;
        // cfg.freq   = 44100;
        // cfg.pwm_channel = 7;
        // _light_instance.config(cfg);
        // _panel_instance.setLight(&_light_instance);
    }

    // -------------------------
    // ILI9341 panel
    // -------------------------
    {
        auto cfg = _panel_instance.config();
        cfg.pin_cs   = LGFX_Config::TFT_CS;
        cfg.pin_rst  = LGFX_Config::TFT_RST;
        cfg.pin_busy = -1;
        cfg.memory_width  = LGFX_Config::LCD_H_RES;
        cfg.memory_height = LGFX_Config::LCD_V_RES;
        cfg.panel_width   = LGFX_Config::LCD_H_RES;
        cfg.panel_height  = LGFX_Config::LCD_V_RES;
        cfg.offset_x = 0;
        cfg.offset_y = 0;
        cfg.offset_rotation = LGFX_Config::PANEL_ROT;
        cfg.dummy_read_pixel = 8;
        // ILI9341 readback was validated on ESP32-S3 without an extra dummy bit.
        cfg.dummy_read_bits = 0;
        cfg.readable = true;
        cfg.invert = false;
        cfg.rgb_order = true;
        cfg.dlen_16bit = false;
        cfg.bus_shared = true;
        _panel_instance.config(cfg);
    }

    // -------------------------
    // XPT2046 touch
    // -------------------------
    {
        auto cfg = _touch_instance.config();
        cfg.pin_sclk = LGFX_Config::TFT_SCLK;
        cfg.pin_mosi = LGFX_Config::TFT_MOSI;
        cfg.pin_miso = LGFX_Config::TFT_MISO;
        cfg.pin_cs  = LGFX_Config::TOUCH_CS;
        cfg.pin_int = -1;
        cfg.spi_host = SPI2_HOST;
        cfg.freq = 2500000;
        cfg.offset_rotation = LGFX_Config::TOUCH_ROT;
        cfg.x_min = 300;
        cfg.x_max = 3900;
        cfg.y_min = 200;
        cfg.y_max = 3700;
        cfg.bus_shared = true;
        _touch_instance.config(cfg);
        _panel_instance.setTouch(&_touch_instance);
    }

    setPanel(&_panel_instance);
}
