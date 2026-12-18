#include "qemu_mouse_input.hpp"

#include <algorithm>
#include <stddef.h>
#include <stdint.h>
#include <atomic>

#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

static const char *TAG = "qemu_mouse";
static constexpr uart_port_t MOUSE_UART = UART_NUM_1;
static constexpr uint8_t FRAME_SYNC_0 = 0xA5;
static constexpr uint8_t FRAME_SYNC_1 = 0x5A;
static constexpr size_t FRAME_SIZE = 8;
static constexpr int64_t INPUT_TIMEOUT_US = 350000;

static portMUX_TYPE s_state_mux = portMUX_INITIALIZER_UNLOCKED;
static uint16_t s_x = 0;
static uint16_t s_y = 0;
static uint16_t s_h_res = 320;
static uint16_t s_v_res = 240;
static bool s_pressed = false;
static std::atomic<bool> s_touch_enabled{true};
static lv_indev_t *s_indev = nullptr;

static void publish_pointer_state(uint16_t x, uint16_t y, bool pressed)
{
    portENTER_CRITICAL(&s_state_mux);
    s_x = x;
    s_y = y;
    s_pressed = pressed;
    portEXIT_CRITICAL(&s_state_mux);
}

static void lvgl_pointer_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;

    if (!s_touch_enabled.load(std::memory_order_relaxed)) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    uint16_t x;
    uint16_t y;
    bool pressed;

    portENTER_CRITICAL(&s_state_mux);
    x = s_x;
    y = s_y;
    pressed = s_pressed;
    portEXIT_CRITICAL(&s_state_mux);

    data->point.x = x;
    data->point.y = y;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void accept_frame(const uint8_t *frame, int64_t *last_packet_us)
{
    uint8_t checksum = 0;
    for (size_t i = 2; i <= 6; ++i) {
        checksum ^= frame[i];
    }

    if (checksum != frame[7]) {
        return;
    }

    const uint16_t raw_x = static_cast<uint16_t>(frame[2]) |
                           (static_cast<uint16_t>(frame[3]) << 8);
    const uint16_t raw_y = static_cast<uint16_t>(frame[4]) |
                           (static_cast<uint16_t>(frame[5]) << 8);

    const uint16_t x = std::min<uint16_t>(raw_x, s_h_res - 1);
    const uint16_t y = std::min<uint16_t>(raw_y, s_v_res - 1);
    const bool pressed = (frame[6] & 0x01) != 0;

    publish_pointer_state(x, y, pressed);
    *last_packet_us = esp_timer_get_time();
}

static void qemu_mouse_uart_task(void *arg)
{
    (void)arg;

    uint8_t rx[64];
    uint8_t frame[FRAME_SIZE] = {};
    size_t frame_len = 0;
    int64_t last_packet_us = esp_timer_get_time();

    while (true) {
        const int count = uart_read_bytes(MOUSE_UART, rx, sizeof(rx), pdMS_TO_TICKS(20));

        for (int i = 0; i < count; ++i) {
            const uint8_t byte = rx[i];

            if (frame_len == 0) {
                if (byte == FRAME_SYNC_0) {
                    frame[frame_len++] = byte;
                }
                continue;
            }

            if (frame_len == 1) {
                if (byte == FRAME_SYNC_1) {
                    frame[frame_len++] = byte;
                } else {
                    frame_len = (byte == FRAME_SYNC_0) ? 1 : 0;
                    if (frame_len == 1) {
                        frame[0] = FRAME_SYNC_0;
                    }
                }
                continue;
            }

            frame[frame_len++] = byte;
            if (frame_len == FRAME_SIZE) {
                accept_frame(frame, &last_packet_us);
                frame_len = 0;
            }
        }

        /* A missing host bridge or a lost release packet must not leave a
         * widget permanently pressed. The sender emits a heartbeat every
         * 100 ms while the QEMU window is under the pointer. */
        if (esp_timer_get_time() - last_packet_us > INPUT_TIMEOUT_US) {
            portENTER_CRITICAL(&s_state_mux);
            s_pressed = false;
            portEXIT_CRITICAL(&s_state_mux);
        }
    }
}

} // namespace

extern "C" bool qemu_mouse_input_init(lv_display_t *display,
                                       uint16_t h_res,
                                       uint16_t v_res)
{
    if (display == nullptr || h_res == 0 || v_res == 0) {
        ESP_LOGE(TAG, "Invalid display or resolution");
        return false;
    }

    s_h_res = h_res;
    s_v_res = v_res;
    publish_pointer_state(0, 0, false);

    // Zero-initialize the complete structure first. Newer ESP-IDF releases
    // add fields to uart_config_t (for example rx_glitch_filt_thresh and
    // flags); leaving those fields implicit triggers -Wmissing-field-initializers
    // when warnings are treated as errors.
    uart_config_t uart_config{};
    uart_config.baud_rate = 115200;
    uart_config.data_bits = UART_DATA_8_BITS;
    uart_config.parity = UART_PARITY_DISABLE;
    uart_config.stop_bits = UART_STOP_BITS_1;
    uart_config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_config.rx_flow_ctrl_thresh = 0;
    uart_config.source_clk = UART_SCLK_DEFAULT;

    esp_err_t err = uart_param_config(MOUSE_UART, &uart_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART1 configuration failed: %s", esp_err_to_name(err));
        return false;
    }

    err = uart_driver_install(MOUSE_UART, 512, 0, 0, nullptr, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART1 driver install failed: %s", esp_err_to_name(err));
        return false;
    }
    uart_flush_input(MOUSE_UART);

    s_indev = lv_indev_create();
    if (s_indev == nullptr) {
        ESP_LOGE(TAG, "Could not create LVGL input device");
        uart_driver_delete(MOUSE_UART);
        return false;
    }

    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(s_indev, display);
    lv_indev_set_read_cb(s_indev, lvgl_pointer_read_cb);

    if (xTaskCreate(qemu_mouse_uart_task, "qemu_mouse_uart", 3072, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Could not start UART1 mouse receiver task");
        lv_indev_delete(s_indev);
        s_indev = nullptr;
        uart_driver_delete(MOUSE_UART);
        return false;
    }

    ESP_LOGI(TAG, "QEMU mouse input ready on UART1 (%ux%u)", h_res, v_res);
    return true;
}

extern "C" void lvgl_port_set_touch_enabled(bool enabled)
{
    s_touch_enabled.store(enabled, std::memory_order_relaxed);
    ESP_LOGI(TAG, "QEMU pointer input %s", enabled ? "enabled" : "suppressed");
}
