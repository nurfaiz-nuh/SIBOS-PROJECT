#include "display_port.h"

#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_DISPLAY_PORT_BACKEND_QEMU
#include "display_port_qemu.h"
#elif CONFIG_DISPLAY_PORT_BACKEND_LGFX
#include "display_port_lgfx.h"
#endif

static const char *TAG = "display_port";

lv_display_t *display_port_init(const display_port_config_t *config)
{
    if (config == NULL) {
        ESP_LOGE(TAG, "Display configuration is NULL");
        return NULL;
    }

#if CONFIG_DISPLAY_PORT_BACKEND_QEMU
    ESP_LOGI(TAG, "Using QEMU display backend");
    return display_port_qemu_init(config);
#elif CONFIG_DISPLAY_PORT_BACKEND_LGFX
    ESP_LOGI(TAG, "Using LovyanGFX display backend");
    return display_port_lgfx_init(config);
#else
    ESP_LOGE(TAG, "No display backend selected in Kconfig");
    return NULL;
#endif
}
