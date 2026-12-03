#include "control_manager.h"

#include <stdint.h>

#include "board_config.h"
#include "project_config.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"


#if SIBOS_CFG_CONTROL_MANAGER_ENABLE

static const char *TAG = "control_manager";

#if SIBOS_CONFIG_ENABLED(SIBOS_CFG_CONTROL_BUZZER_ACTIVE_LOW)
#define CONTROL_BUZZER_ACTIVE_LEVEL   0U
#define CONTROL_BUZZER_INACTIVE_LEVEL 1U
#define CONTROL_BUZZER_POLARITY_NAME  "active-low"
#else
#define CONTROL_BUZZER_ACTIVE_LEVEL   1U
#define CONTROL_BUZZER_INACTIVE_LEVEL 0U
#define CONTROL_BUZZER_POLARITY_NAME  "active-high"
#endif

#if SIBOS_CONFIG_ENABLED(SIBOS_CFG_CONTROL_SWITCH_ACTIVE_LOW)
#define CONTROL_SWITCH_ACTIVE_LEVEL  0
#define CONTROL_SWITCH_POLARITY_NAME "active-low"
#else
#define CONTROL_SWITCH_ACTIVE_LEVEL  1
#define CONTROL_SWITCH_POLARITY_NAME "active-high"
#endif

#if SIBOS_CONFIG_ENABLED(SIBOS_CFG_CONTROL_SWITCH_PULL_UP)
#define CONTROL_SWITCH_PULL_UP_ENABLE   GPIO_PULLUP_ENABLE
#define CONTROL_SWITCH_PULL_DOWN_ENABLE GPIO_PULLDOWN_DISABLE
#define CONTROL_SWITCH_PULL_NAME        "pull-up"
#elif SIBOS_CONFIG_ENABLED(SIBOS_CFG_CONTROL_SWITCH_PULL_NONE)
#define CONTROL_SWITCH_PULL_UP_ENABLE   GPIO_PULLUP_DISABLE
#define CONTROL_SWITCH_PULL_DOWN_ENABLE GPIO_PULLDOWN_DISABLE
#define CONTROL_SWITCH_PULL_NAME        "no internal pull"
#else
#define CONTROL_SWITCH_PULL_UP_ENABLE   GPIO_PULLUP_DISABLE
#define CONTROL_SWITCH_PULL_DOWN_ENABLE GPIO_PULLDOWN_ENABLE
#define CONTROL_SWITCH_PULL_NAME        "pull-down"
#endif

#define CONTROL_SWITCH_TASK_STACK_SIZE 3072U
#define CONTROL_BUZZER_TASK_STACK_SIZE 2048U
#define CONTROL_SWITCH_TASK_PRIORITY   5U
#define CONTROL_BUZZER_TASK_PRIORITY   3U

static SemaphoreHandle_t s_control_mutex;
static TaskHandle_t s_switch_task;
static TaskHandle_t s_buzzer_task;
static bool s_initialized;

static control_manager_status_t s_status = {
    .output_on = false,
    .switch_on = false,
    .switch_valid = false,
    .switch_boot_lockout = false,
    .output_source = CONTROL_OUTPUT_SOURCE_BOOT,
};

static portMUX_TYPE s_status_lock = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE s_switch_edge_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_last_switch_edge_us;
static uint32_t s_switch_edge_sequence;
static int64_t s_last_output_command_time_us;

static void notify_buzzer_task(void)
{
    if (s_buzzer_task != NULL) {
        xTaskNotifyGive(s_buzzer_task);
    }
}

static void set_buzzer_active(bool active)
{
    const uint32_t level = active
        ? CONTROL_BUZZER_ACTIVE_LEVEL
        : CONTROL_BUZZER_INACTIVE_LEVEL;
    const esp_err_t error = gpio_set_level(BOARD_BUZZER_SPEAK, level);

    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not drive buzzer GPIO%d %s (%s): %s",
                 (int)BOARD_BUZZER_SPEAK,
                 active ? "active" : "inactive",
                 active ? CONTROL_BUZZER_POLARITY_NAME : "idle",
                 esp_err_to_name(error));
    }
}

static bool switch_input_is_on(int gpio_level)
{
    return gpio_level == CONTROL_SWITCH_ACTIVE_LEVEL;
}

/*
 * Called only while s_control_mutex is held. The buzzer is an active type,
 * so a GPIO pulse at its configured active level is sufficient; no PWM is
 * required.
 */
static esp_err_t set_output_locked(bool enabled,
                                   control_output_source_t source)
{
    const bool previous = s_status.output_on;
    const esp_err_t error = gpio_set_level(BOARD_OPTO_AND_LED,
                                           enabled ? 1U : 0U);
    if (error != ESP_OK) {
        return error;
    }

    portENTER_CRITICAL(&s_status_lock);
    s_status.output_on = enabled;
    s_status.output_source = source;
    portEXIT_CRITICAL(&s_status_lock);

    if (previous != enabled) {
        notify_buzzer_task();
        ESP_LOGI(TAG, "BOARD_OPTO_AND_LED -> %s (source=%s)",
                 enabled ? "ON" : "OFF",
                 control_manager_source_name(source));
    }
    return ESP_OK;
}

/*
 * The IRAM ISR only records a timestamp/sequence and wakes the switch task.
 * Debounce sampling and all GPIO output/buzzer work stay out of interrupt
 * context. esp_timer_get_time() is kept in IRAM by the Kconfig selection.
 */
static void IRAM_ATTR switch_gpio_isr(void *argument)
{
    (void)argument;

    const int64_t edge_time_us = esp_timer_get_time();

    portENTER_CRITICAL_ISR(&s_switch_edge_lock);
    s_last_switch_edge_us = edge_time_us;
    s_switch_edge_sequence++;
    portEXIT_CRITICAL_ISR(&s_switch_edge_lock);

    if (s_switch_task != NULL) {
        BaseType_t higher_priority_task_woken = pdFALSE;
        vTaskNotifyGiveFromISR(s_switch_task, &higher_priority_task_woken);
        if (higher_priority_task_woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

static void buzzer_task(void *argument)
{
    (void)argument;

    for (;;) {
        uint32_t pending_beeps =
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        /*
         * Keep one pulse per accepted output transition. Notifications that
         * arrive while a pulse is playing are counted and played sequentially
         * rather than being collapsed into one long tone.
         */
        while (pending_beeps > 0U) {
            ESP_LOGI(TAG, "Buzzer pulse: GPIO%d -> %s (%s, %d ms)",
                     (int)BOARD_BUZZER_SPEAK,
                     CONTROL_BUZZER_ACTIVE_LEVEL ? "HIGH" : "LOW",
                     CONTROL_BUZZER_POLARITY_NAME,
                     SIBOS_CFG_CONTROL_BUZZER_BEEP_DURATION_MS);
            set_buzzer_active(true);

            TickType_t duration =
                pdMS_TO_TICKS(SIBOS_CFG_CONTROL_BUZZER_BEEP_DURATION_MS);
            if (duration == 0U) {
                duration = 1U;
            }
            vTaskDelay(duration);
            set_buzzer_active(false);

            pending_beeps--;
            if (pending_beeps == 0U) {
                pending_beeps = ulTaskNotifyTake(pdTRUE, 0);
            }
        }
    }
}

static bool wait_for_debounced_switch_level(int *stable_level, int64_t *stable_edge_time_us)
{
    if (stable_level == NULL || stable_edge_time_us == NULL) {
        return false;
    }

    for (;;) {
        int64_t last_edge_us;
        uint32_t edge_sequence;

        portENTER_CRITICAL(&s_switch_edge_lock);
        last_edge_us = s_last_switch_edge_us;
        edge_sequence = s_switch_edge_sequence;
        portEXIT_CRITICAL(&s_switch_edge_lock);

        const int64_t debounce_us =
            (int64_t)SIBOS_CFG_CONTROL_SWITCH_DEBOUNCE_MS * 1000LL;
        const int64_t elapsed_us = esp_timer_get_time() - last_edge_us;

        if (elapsed_us < debounce_us) {
            const int64_t remaining_us = debounce_us - elapsed_us;
            uint32_t delay_ms = (uint32_t)((remaining_us + 999LL) / 1000LL);
            if (delay_ms == 0U) {
                delay_ms = 1U;
            }
            TickType_t ticks = pdMS_TO_TICKS(delay_ms);
            if (ticks == 0U) {
                ticks = 1U;
            }
            vTaskDelay(ticks);
            continue;
        }

        const int sampled_level = gpio_get_level(BOARD_SWITCH_INPUT);

        /* Reject the sample if an edge arrived while the GPIO was sampled. */
        portENTER_CRITICAL(&s_switch_edge_lock);
        const bool unchanged = edge_sequence == s_switch_edge_sequence;
        portEXIT_CRITICAL(&s_switch_edge_lock);

        if (unchanged) {
            *stable_level = switch_input_is_on(sampled_level) ? 1 : 0;
            *stable_edge_time_us = last_edge_us;
            return true;
        }
    }
}

static void apply_debounced_switch_level(int level, int64_t edge_time_us)
{
    if (s_control_mutex == NULL ||
        xSemaphoreTake(s_control_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }

    bool previous_switch_level;
    bool switch_valid;
    bool boot_lockout;

    portENTER_CRITICAL(&s_status_lock);
    previous_switch_level = s_status.switch_on;
    switch_valid = s_status.switch_valid;
    boot_lockout = s_status.switch_boot_lockout;
    portEXIT_CRITICAL(&s_status_lock);

    if (!switch_valid || previous_switch_level != (level != 0)) {
        portENTER_CRITICAL(&s_status_lock);
        s_status.switch_on = (level != 0);
        s_status.switch_valid = true;
        portEXIT_CRITICAL(&s_status_lock);

        if (boot_lockout) {
            if (level == 0) {
                /*
                 * The user has explicitly moved the boot-held switch OFF.
                 * Clear the interlock, but keep the output OFF. The next
                 * OFF-to-ON transition is the first accepted ON command.
                 */
                portENTER_CRITICAL(&s_status_lock);
                s_status.switch_boot_lockout = false;
                portEXIT_CRITICAL(&s_status_lock);
                ESP_LOGI(TAG, "Boot switch interlock cleared; output remains OFF until switch ON");
            }
        } else if (edge_time_us >= s_last_output_command_time_us) {
            /*
             * Debouncing delays task processing. Compare the original GPIO
             * edge time against the last browser/switch command so an older
             * physical edge cannot overwrite a newer web action.
             */
            if (set_output_locked(level != 0,
                                  CONTROL_OUTPUT_SOURCE_HARDWARE_SWITCH) == ESP_OK) {
                s_last_output_command_time_us = edge_time_us;
            }
        } else {
            ESP_LOGD(TAG, "Ignoring switch edge older than the latest web command");
        }
    }

    xSemaphoreGive(s_control_mutex);
}

static void switch_task(void *argument)
{
    (void)argument;

    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        int stable_level = 0;
        int64_t stable_edge_time_us = 0;
        if (wait_for_debounced_switch_level(&stable_level,
                                            &stable_edge_time_us)) {
            apply_debounced_switch_level(stable_level, stable_edge_time_us);
        }
    }
}

esp_err_t control_manager_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    if (BOARD_OPTO_AND_LED == BOARD_PIN_NC ||
        BOARD_BUZZER_SPEAK == BOARD_PIN_NC ||
        BOARD_SWITCH_INPUT == BOARD_PIN_NC) {
        ESP_LOGE(TAG, "Output, buzzer, and switch GPIOs must be assigned in board_config.h");
        return ESP_ERR_INVALID_STATE;
    }

    const gpio_config_t output_config = {
        .pin_bit_mask = (1ULL << BOARD_OPTO_AND_LED) |
                        (1ULL << BOARD_BUZZER_SPEAK),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t error = gpio_config(&output_config);
    if (error != ESP_OK) {
        return error;
    }

    error = gpio_set_level(BOARD_OPTO_AND_LED, 0);
    if (error != ESP_OK) {
        return error;
    }
    set_buzzer_active(false);

    const gpio_config_t switch_config = {
        .pin_bit_mask = (1ULL << BOARD_SWITCH_INPUT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = CONTROL_SWITCH_PULL_UP_ENABLE,
        .pull_down_en = CONTROL_SWITCH_PULL_DOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    error = gpio_config(&switch_config);
    if (error != ESP_OK) {
        return error;
    }

    const int initial_switch_level = switch_input_is_on(gpio_get_level(BOARD_SWITCH_INPUT)) ? 1 : 0;
    s_control_mutex = xSemaphoreCreateMutex();
    if (s_control_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    portENTER_CRITICAL(&s_status_lock);
    s_status.output_on = false;
    s_status.switch_on = initial_switch_level != 0;
    s_status.switch_valid = true;
    s_status.switch_boot_lockout = initial_switch_level != 0;
    s_status.output_source = CONTROL_OUTPUT_SOURCE_BOOT;
    portEXIT_CRITICAL(&s_status_lock);

    if (initial_switch_level != 0) {
        ESP_LOGW(TAG, "Hardware switch is ON at boot; output is held OFF until switch goes OFF then ON, or a web command is received");
    }

    if (xTaskCreate(buzzer_task, "board_buzzer",
                    CONTROL_BUZZER_TASK_STACK_SIZE, NULL,
                    CONTROL_BUZZER_TASK_PRIORITY, &s_buzzer_task) != pdPASS) {
        vSemaphoreDelete(s_control_mutex);
        s_control_mutex = NULL;
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(switch_task, "board_switch",
                    CONTROL_SWITCH_TASK_STACK_SIZE, NULL,
                    CONTROL_SWITCH_TASK_PRIORITY, &s_switch_task) != pdPASS) {
        vTaskDelete(s_buzzer_task);
        s_buzzer_task = NULL;
        vSemaphoreDelete(s_control_mutex);
        s_control_mutex = NULL;
        return ESP_ERR_NO_MEM;
    }

    error = gpio_set_intr_type(BOARD_SWITCH_INPUT, GPIO_INTR_ANYEDGE);
    if (error != ESP_OK) {
        goto fail_tasks;
    }

    /*
     * This component installs the shared GPIO ISR service before INA226
     * initialization. INA226 can then add its own per-pin handler to the
     * same service. A pre-installed non-IRAM service cannot be upgraded, so
     * fail rather than silently running this IRAM-dependent ISR incorrectly.
     */
    error = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (error == ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "GPIO ISR service already exists; it must be installed with ESP_INTR_FLAG_IRAM before board control");
        goto fail_tasks;
    }
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not install IRAM GPIO ISR service: %s",
                 esp_err_to_name(error));
        goto fail_tasks;
    }

    error = gpio_isr_handler_add(BOARD_SWITCH_INPUT, switch_gpio_isr, NULL);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not attach hardware-switch ISR: %s",
                 esp_err_to_name(error));
        goto fail_tasks;
    }

    s_initialized = true;

    /*
     * Catch a switch transition that happened between the initial GPIO sample
     * and ISR registration. The task applies the same debounce before using it.
     */
    const int post_attach_level = switch_input_is_on(gpio_get_level(BOARD_SWITCH_INPUT)) ? 1 : 0;
    if (post_attach_level != initial_switch_level) {
        portENTER_CRITICAL(&s_switch_edge_lock);
        s_last_switch_edge_us = esp_timer_get_time();
        s_switch_edge_sequence++;
        portEXIT_CRITICAL(&s_switch_edge_lock);
        xTaskNotifyGive(s_switch_task);
    }

    ESP_LOGI(TAG,
             "Board control ready: output GPIO%d, switch GPIO%d (%s, %s, any-edge, debounce=%d ms), buzzer GPIO%d (%s, %d ms)",
             (int)BOARD_OPTO_AND_LED, (int)BOARD_SWITCH_INPUT,
             CONTROL_SWITCH_POLARITY_NAME, CONTROL_SWITCH_PULL_NAME,
             SIBOS_CFG_CONTROL_SWITCH_DEBOUNCE_MS,
             (int)BOARD_BUZZER_SPEAK, CONTROL_BUZZER_POLARITY_NAME,
             SIBOS_CFG_CONTROL_BUZZER_BEEP_DURATION_MS);
    return ESP_OK;

fail_tasks:
    (void)gpio_set_intr_type(BOARD_SWITCH_INPUT, GPIO_INTR_DISABLE);
    if (s_switch_task != NULL) {
        vTaskDelete(s_switch_task);
        s_switch_task = NULL;
    }
    if (s_buzzer_task != NULL) {
        vTaskDelete(s_buzzer_task);
        s_buzzer_task = NULL;
    }
    if (s_control_mutex != NULL) {
        vSemaphoreDelete(s_control_mutex);
        s_control_mutex = NULL;
    }
    (void)gpio_set_level(BOARD_OPTO_AND_LED, 0);
    set_buzzer_active(false);
    return error;
}

esp_err_t control_manager_set_output(bool enabled,
                                     control_output_source_t source)
{
    if (!s_initialized || s_control_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (source != CONTROL_OUTPUT_SOURCE_WEB &&
        source != CONTROL_OUTPUT_SOURCE_HARDWARE_SWITCH) {
        return ESP_ERR_INVALID_ARG;
    }

    if (xSemaphoreTake(s_control_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    const int64_t command_time_us = esp_timer_get_time();
    const esp_err_t error = set_output_locked(enabled, source);
    if (error == ESP_OK) {
        s_last_output_command_time_us = command_time_us;
        if (source == CONTROL_OUTPUT_SOURCE_WEB) {
            /* An explicit browser action releases the boot-held switch interlock. */
            portENTER_CRITICAL(&s_status_lock);
            s_status.switch_boot_lockout = false;
            portEXIT_CRITICAL(&s_status_lock);
        }
    }

    xSemaphoreGive(s_control_mutex);
    return error;
}

esp_err_t control_manager_test_buzzer(void)
{
    if (!s_initialized || s_buzzer_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    notify_buzzer_task();
    return ESP_OK;
}

esp_err_t control_manager_get_status(control_manager_status_t *status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    portENTER_CRITICAL(&s_status_lock);
    *status = s_status;
    portEXIT_CRITICAL(&s_status_lock);
    return ESP_OK;
}

#else

esp_err_t control_manager_init(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t control_manager_set_output(bool enabled,
                                     control_output_source_t source)
{
    (void)enabled;
    (void)source;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t control_manager_test_buzzer(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t control_manager_get_status(control_manager_status_t *status)
{
    (void)status;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif

const char *control_manager_source_name(control_output_source_t source)
{
    switch (source) {
    case CONTROL_OUTPUT_SOURCE_HARDWARE_SWITCH:
        return "hardware";
    case CONTROL_OUTPUT_SOURCE_WEB:
        return "web";
    case CONTROL_OUTPUT_SOURCE_BOOT:
    default:
        return "boot";
    }
}
