#include "devices_bus.h"
#include "board_config.h"
#include "driver/i2c_master.h"

static i2c_master_bus_handle_t s_i2c_bus;

esp_err_t devices_i2c_init(void)
{
    if (s_i2c_bus) return ESP_OK;
    if (BOARD_I2C_SDA == BOARD_PIN_NC || BOARD_I2C_SCL == BOARD_PIN_NC)
        return ESP_ERR_INVALID_STATE;

    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .intr_priority = 0,
        .trans_queue_depth = 0,
        .flags.enable_internal_pullup = false,
    };
    return i2c_new_master_bus(&cfg, &s_i2c_bus);
}

esp_err_t devices_i2c_deinit(void)
{
    if (!s_i2c_bus) return ESP_OK;
    esp_err_t err = i2c_del_master_bus(s_i2c_bus);
    if (err == ESP_OK) s_i2c_bus = NULL;
    return err;
}

i2c_master_bus_handle_t devices_i2c_get_handle(void)
{
    return s_i2c_bus;
}
