#include "screens/firmware_screen.h"

#include "widgets/ui_components.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "web_auth.h"
#include "web_ota.h"
#include "project_config.h"
#include "lvgl_port.hpp"

#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_log.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"

static const char *TAG = "firmware_screen";

#define FIRMWARE_VERIFY_ATTEMPTS          5U
#define FIRMWARE_VERIFY_LOCKOUT_MS    30000U
#define FIRMWARE_HANDSHAKE_SCAN_TIMEOUT_MS 15000U
#define FIRMWARE_VERIFY_TASK_STACK_SIZE 4096U

#define FIRMWARE_VERIFY_EYE_ALIGN       LV_ALIGN_RIGHT_MID
#define FIRMWARE_VERIFY_EYE_OFFSET_X   (-5)
#define FIRMWARE_VERIFY_EYE_OFFSET_Y   (0)

#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM && \
    defined(CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM) && \
    CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM && \
    defined(CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION) && \
    CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION
#define FIRMWARE_VERIFY_PSRAM_STACK_SUPPORTED 1
#else
#define FIRMWARE_VERIFY_PSRAM_STACK_SUPPORTED 0
#endif

/* QEMU has no running web-auth service or configured Owner PIN. This fixed
 * credential is isolated to QEMU so the OTA verification UI remains testable. */
#if defined(CONFIG_DISPLAY_PORT_BACKEND_QEMU) && CONFIG_DISPLAY_PORT_BACKEND_QEMU
#define FIRMWARE_QEMU_PIN_TEST_MODE 1
#define FIRMWARE_QEMU_TEST_PIN      "123456"
#else
#define FIRMWARE_QEMU_PIN_TEST_MODE 0
#endif

static lv_obj_t *s_page;
static lv_obj_t *s_verify_button;
static lv_obj_t *s_page_status_label;
static lv_obj_t *s_flash_progress_bar;
static lv_obj_t *s_flash_spinner;
static ui_metric_card_t s_running_version_card;
static ui_metric_card_t s_running_partition_card;
static ui_metric_card_t s_update_partition_card;

static lv_obj_t *s_install_overlay;
static lv_obj_t *s_pin_textarea;
static lv_obj_t *s_pin_prefix_label;
static lv_obj_t *s_pin_keypad;
static lv_obj_t *s_install_action_button;
static lv_obj_t *s_cancel_button;
static lv_obj_t *s_eye_button;
static lv_obj_t *s_spinner;
static lv_obj_t *s_modal_status_label;

static lv_timer_t *s_verify_timer;

static bool s_ota_snapshot_valid;
static web_ota_progress_state_t s_last_ota_state;
static unsigned s_last_ota_percent;
static esp_err_t s_last_ota_error;

static bool s_active;
static bool s_touch_locked;
static bool s_pin_available;
static bool s_verify_pending;
static bool s_handshake_scan_active;
static bool s_handshake_claimed;
static uint32_t s_handshake_scan_started;
static bool s_lockout_active;
static bool s_pin_visible;
static bool s_verify_uses_psram_stack;
static unsigned s_failed_attempts;
static uint32_t s_lockout_started;

static TaskHandle_t s_verify_worker_task;
static volatile bool s_verify_cancelled;
static volatile bool s_worker_cancelled;
static volatile bool s_worker_done;
static volatile bool s_worker_result;
static esp_err_t s_worker_handshake_error;
static web_ota_handshake_status_t s_worker_handshake_status;
static char s_verify_pin[WEB_AUTH_NVS_PIN_LENGTH + 1U];

static void firmware_screen_update_modal_controls(void);
static void firmware_screen_refresh_pin_availability(void);
static void firmware_screen_close_install_popup(void);
static void firmware_screen_open_install_popup(void);

static void firmware_screen_set_modal_status(const char *english,
                                              lv_color_t color)
{
    if (s_modal_status_label == NULL || english == NULL) return;

    const char *translated = ui_language_translate_text(english);
    lv_label_set_text(s_modal_status_label,
                      translated != NULL ? translated : english);
    lv_obj_set_style_text_color(s_modal_status_label, color, LV_PART_MAIN);
}

static void firmware_screen_set_touch_locked(bool locked)
{
    s_touch_locked = locked;
    /* Gate the input backend itself so no gesture or scroll reaches LVGL. */
    lvgl_port_set_touch_enabled(!locked);
}

bool firmware_screen_is_touch_locked(void)
{
    return s_touch_locked;
}

static void firmware_screen_set_page_status(const char *english,
                                             lv_color_t color)
{
    if (s_page_status_label == NULL || english == NULL) return;

    const char *translated = ui_language_translate_text(english);
    lv_label_set_text(s_page_status_label,
                      translated != NULL ? translated : english);
    lv_obj_set_style_text_color(s_page_status_label, color, LV_PART_MAIN);
}

static void firmware_screen_refresh_page_status(void)
{
    /* PIN/lockout changes may replace this line; refresh OTA text on next poll. */
    s_ota_snapshot_valid = false;
#if !FIRMWARE_QEMU_PIN_TEST_MODE
    if (!web_auth_is_configured()) {
        firmware_screen_set_page_status(
            "Owner account is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else if (!s_pin_available) {
        firmware_screen_set_page_status(
            "OTA PIN is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else {
        firmware_screen_set_page_status(
            "OTA PIN verification is ready.",
            ui_theme_get_color(UI_THEME_COLOR_MUTED));
    }
#else
    if (!s_pin_available) {
        firmware_screen_set_page_status(
            "OTA PIN verification is unavailable.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else {
        firmware_screen_set_page_status(
            "OTA PIN verification is ready.",
            ui_theme_get_color(UI_THEME_COLOR_MUTED));
    }
#endif
}

static void firmware_screen_release_worker_task(void)
{
    if (s_verify_worker_task == NULL) return;

    if (s_verify_uses_psram_stack) {
#if FIRMWARE_VERIFY_PSRAM_STACK_SUPPORTED
        vTaskDeleteWithCaps(s_verify_worker_task);
#else
        vTaskDelete(s_verify_worker_task);
#endif
    } else {
        vTaskDelete(s_verify_worker_task);
    }

    s_verify_worker_task = NULL;
    s_verify_uses_psram_stack = false;
}

static void firmware_screen_verify_worker(void *argument)
{
    (void)argument;

#if FIRMWARE_QEMU_PIN_TEST_MODE
    bool verified =
        s_verify_pin[0] != '\0' &&
        strcmp(s_verify_pin, FIRMWARE_QEMU_TEST_PIN) == 0;
    s_worker_handshake_error = ESP_OK;
    memset(&s_worker_handshake_status, 0,
           sizeof(s_worker_handshake_status));
#else
    /* OTA authorization reuses the existing Owner PIN verifier. The UI calls
     * this credential an OTA PIN; the stored verifier remains unchanged. */
    bool verified = web_auth_verify_nvs_pin(s_verify_pin);
    s_worker_handshake_error = ESP_OK;
    memset(&s_worker_handshake_status, 0,
           sizeof(s_worker_handshake_status));
    if (!s_verify_cancelled) {
        s_worker_handshake_error = web_ota_handshake_submit_pin(
            verified, &s_worker_handshake_status);
        if (s_worker_handshake_error != ESP_OK) {
            verified = false;
        }
    }
#endif

    s_worker_result = verified;
    memset(s_verify_pin, 0, sizeof(s_verify_pin));
    if (s_verify_cancelled) {
        s_worker_cancelled = true;
    }
    s_worker_done = true;

    /* Leave task reclamation to the LVGL timer, which owns the UI state. */
    for (;;) {
        vTaskSuspend(NULL);
    }
}

static void firmware_screen_update_modal_controls(void)
{
    const bool handshake_ready =
#if FIRMWARE_QEMU_PIN_TEST_MODE
        true;
#else
        s_handshake_claimed;
#endif
    const bool enabled = s_active && s_pin_available && handshake_ready &&
                         s_install_overlay != NULL &&
                         !s_verify_pending && !s_lockout_active;

    if (s_pin_textarea != NULL) {
        if (enabled) lv_obj_remove_state(s_pin_textarea, LV_STATE_DISABLED);
        else lv_obj_add_state(s_pin_textarea, LV_STATE_DISABLED);
    }
    if (s_pin_keypad != NULL) {
        if (enabled) lv_obj_remove_state(s_pin_keypad, LV_STATE_DISABLED);
        else lv_obj_add_state(s_pin_keypad, LV_STATE_DISABLED);
    }
    if (s_install_action_button != NULL) {
        if (enabled) {
            lv_obj_remove_state(s_install_action_button, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(s_install_action_button, LV_STATE_DISABLED);
        }
    }
    if (s_eye_button != NULL) {
        if (s_verify_pending || !s_pin_available) {
            lv_obj_add_state(s_eye_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_eye_button, LV_STATE_DISABLED);
        }
    }
    if (s_cancel_button != NULL) {
        if (s_verify_pending) {
            lv_obj_add_state(s_cancel_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_cancel_button, LV_STATE_DISABLED);
        }
    }
}

static void firmware_screen_refresh_pin_availability(void)
{
    s_pin_available = (s_verify_timer != NULL);

#if !FIRMWARE_QEMU_PIN_TEST_MODE
    if (!web_auth_is_configured() || !web_auth_nvs_pin_is_configured()) {
        s_pin_available = false;
    }
#endif

    firmware_screen_refresh_page_status();
    if (s_install_overlay == NULL) return;

#if !FIRMWARE_QEMU_PIN_TEST_MODE
    if (!web_auth_is_configured()) {
        firmware_screen_set_modal_status(
            "Owner account is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else if (!s_pin_available) {
        firmware_screen_set_modal_status(
            "OTA PIN is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else if (!s_lockout_active) {
        firmware_screen_set_modal_status(
            "Enter the six-digit OTA PIN.",
            ui_theme_get_color(UI_THEME_COLOR_MUTED));
    }
#else
    if (!s_pin_available) {
        firmware_screen_set_modal_status(
            "OTA PIN verification is unavailable.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else if (!s_lockout_active) {
        firmware_screen_set_modal_status(
            "Enter the six-digit OTA PIN.",
            ui_theme_get_color(UI_THEME_COLOR_MUTED));
    }
#endif

    firmware_screen_update_modal_controls();
}

static void firmware_screen_close_overlay_object(lv_obj_t **overlay)
{
    if (overlay == NULL || *overlay == NULL) return;

    lv_obj_t *object = *overlay;
    *overlay = NULL;
    lv_obj_delete(object);
}

static void firmware_screen_close_install_popup(void)
{
    if (s_verify_pending) {
        s_verify_cancelled = true;
    }
    if (s_install_overlay != NULL && s_handshake_claimed) {
        web_ota_handshake_cancel();
        s_handshake_claimed = false;
    }

    firmware_screen_close_overlay_object(&s_install_overlay);
    s_pin_textarea = NULL;
    s_pin_prefix_label = NULL;
    s_pin_keypad = NULL;
    s_install_action_button = NULL;
    s_cancel_button = NULL;
    s_eye_button = NULL;
    s_spinner = NULL;
    s_modal_status_label = NULL;
    s_pin_visible = false;
}

static lv_obj_t *firmware_screen_create_dialog_button(
    lv_obj_t *parent,
    const char *text,
    lv_event_cb_t callback,
    uint32_t semantic_color)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    if (semantic_color != 0U) {
        ui_button_set_semantic_color(button, semantic_color);
    } else {
        lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_CARD),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(button,
                                      ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                      LV_PART_MAIN);
        lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(button, 5, LV_PART_MAIN);
        lv_obj_set_style_pad_all(button, 1, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);
    }

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text != NULL ? text : "");
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    if (semantic_color == 0U) {
        lv_obj_set_style_text_color(label,
                                    ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
    }
    lv_obj_center(label);

    if (callback != NULL) {
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);
    }
    return button;
}

static void firmware_screen_overlay_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        lv_event_get_target_obj(event) != s_install_overlay ||
        s_verify_pending) {
        return;
    }

    firmware_screen_close_install_popup();
}

static void firmware_screen_cancel_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED && !s_verify_pending) {
        firmware_screen_close_install_popup();
        firmware_screen_set_page_status(
            "OTA handshake cancelled.",
            ui_theme_get_color(UI_THEME_COLOR_MUTED));
    }
}

static void firmware_screen_keypad_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED ||
        s_pin_textarea == NULL || s_verify_pending ||
        s_lockout_active || !s_pin_available) {
        return;
    }

    lv_obj_t *keypad = lv_event_get_target_obj(event);
    const uint32_t button_id =
        lv_buttonmatrix_get_selected_button(keypad);
    if (button_id == LV_BUTTONMATRIX_BUTTON_NONE) return;

    const char *key = lv_buttonmatrix_get_button_text(keypad, button_id);
    if (key == NULL) return;

    if (strcmp(key, "DEL") == 0) {
        lv_textarea_delete_char(s_pin_textarea);
    } else if (strcmp(key, "CLR") == 0) {
        lv_textarea_set_text(s_pin_textarea, "");
    } else if (key[0] >= '0' && key[0] <= '9' && key[1] == '\0' &&
               strlen(lv_textarea_get_text(s_pin_textarea)) <
                   WEB_AUTH_NVS_PIN_LENGTH) {
        lv_textarea_add_text(s_pin_textarea, key);
    }
}

static void firmware_screen_eye_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_pin_textarea == NULL || s_eye_button == NULL ||
        s_verify_pending || !s_pin_available) {
        return;
    }

    s_pin_visible = !s_pin_visible;
    lv_textarea_set_password_mode(s_pin_textarea, !s_pin_visible);

    lv_obj_t *label = lv_obj_get_child(s_eye_button, 0);
    if (label != NULL) {
        lv_label_set_text(label, s_pin_visible
                                   ? LV_SYMBOL_EYE_CLOSE
                                   : LV_SYMBOL_EYE_OPEN);
    }
}

static void firmware_screen_set_verifying(bool verifying)
{
    if (s_eye_button != NULL) {
        lv_obj_set_hidden(s_eye_button, verifying);
    }
    if (s_spinner != NULL) {
        lv_obj_set_hidden(s_spinner, !verifying);
    }
    if (s_pin_keypad != NULL) {
        if (verifying || s_lockout_active || !s_pin_available) {
            lv_obj_add_state(s_pin_keypad, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_pin_keypad, LV_STATE_DISABLED);
        }
    }
    if (s_install_action_button != NULL) {
        if (verifying || s_lockout_active || !s_pin_available) {
            lv_obj_add_state(s_install_action_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_install_action_button, LV_STATE_DISABLED);
        }
    }
    if (s_cancel_button != NULL) {
        if (verifying) {
            lv_obj_add_state(s_cancel_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_cancel_button, LV_STATE_DISABLED);
        }
    }
}

static void firmware_screen_install_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_pin_textarea == NULL || s_verify_pending ||
        s_lockout_active || !s_pin_available || !s_active) {
        return;
    }

    const char *pin = lv_textarea_get_text(s_pin_textarea);
    if (pin == NULL ||
        strnlen(pin, WEB_AUTH_NVS_PIN_LENGTH + 1U) !=
            WEB_AUTH_NVS_PIN_LENGTH) {
        firmware_screen_set_modal_status(
            "Enter all six PIN digits.",
            lv_color_hex(UI_COLOR_ORANGE));
        return;
    }

    (void)strlcpy(s_verify_pin, pin, sizeof(s_verify_pin));
    lv_textarea_set_text(s_pin_textarea, "");
    lv_textarea_set_password_mode(s_pin_textarea, true);
    s_pin_visible = false;
    if (s_eye_button != NULL) {
        lv_obj_t *eye_label = lv_obj_get_child(s_eye_button, 0);
        if (eye_label != NULL) {
            lv_label_set_text(eye_label, LV_SYMBOL_EYE_OPEN);
        }
    }

    s_verify_pending = true;
    s_worker_done = false;
    s_worker_result = false;
    s_worker_cancelled = false;
    s_verify_cancelled = false;
    firmware_screen_set_modal_status(
        "VERIFYING OTA PIN...",
        ui_theme_get_color(UI_THEME_COLOR_ACCENT));
    firmware_screen_set_verifying(true);
    firmware_screen_update_modal_controls();

    BaseType_t created = pdFAIL;
    s_verify_worker_task = NULL;
    s_verify_uses_psram_stack = false;
#if FIRMWARE_VERIFY_PSRAM_STACK_SUPPORTED
    s_verify_uses_psram_stack = true;
    created = xTaskCreateWithCaps(
        firmware_screen_verify_worker, "ota_pin_verify",
        FIRMWARE_VERIFY_TASK_STACK_SIZE, NULL, 3U,
        &s_verify_worker_task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (created != pdPASS) {
        s_verify_worker_task = NULL;
        s_verify_uses_psram_stack = false;
    }
#endif
    if (created != pdPASS) {
        created = xTaskCreate(
            firmware_screen_verify_worker, "ota_pin_verify",
            FIRMWARE_VERIFY_TASK_STACK_SIZE, NULL, 3U,
            &s_verify_worker_task);
    }
    if (created != pdPASS) {
        memset(s_verify_pin, 0, sizeof(s_verify_pin));
        s_verify_pending = false;
        s_verify_worker_task = NULL;
        s_verify_uses_psram_stack = false;
        firmware_screen_set_modal_status(
            "Could not start verification task.",
            lv_color_hex(UI_COLOR_RED));
        firmware_screen_set_page_status(
            "Could not start verification task.",
            lv_color_hex(UI_COLOR_RED));
        firmware_screen_set_verifying(false);
        firmware_screen_update_modal_controls();
    }
}

static void firmware_screen_poll_ota_progress(void)
{
    web_ota_progress_t progress = {0};
    if (web_ota_get_progress(&progress) != ESP_OK) return;

    const bool changed = !s_ota_snapshot_valid ||
                         progress.state != s_last_ota_state ||
                         progress.percent != s_last_ota_percent ||
                         progress.last_error != s_last_ota_error;
    if (!changed) return;

    switch (progress.state) {
    case WEB_OTA_PROGRESS_WRITING:
        firmware_screen_set_touch_locked(true);
        firmware_screen_set_flash_progress(progress.percent);
        firmware_screen_set_flash_busy(true);
        firmware_screen_set_page_status(
            "Writing firmware. Touch locked until restart.",
            ui_theme_get_color(UI_THEME_COLOR_ACCENT));
        break;

    case WEB_OTA_PROGRESS_VALIDATING:
        firmware_screen_set_touch_locked(true);
        firmware_screen_set_flash_progress(100U);
        firmware_screen_set_flash_busy(true);
        firmware_screen_set_page_status(
            "Validating firmware. Touch locked until restart.",
            ui_theme_get_color(UI_THEME_COLOR_ACCENT));
        break;

    case WEB_OTA_PROGRESS_RESTARTING:
        firmware_screen_set_touch_locked(true);
        firmware_screen_set_flash_progress(100U);
        firmware_screen_set_flash_busy(true);
        firmware_screen_set_page_status(
            "Restarting. Touch locked until reboot.",
            ui_theme_get_color(UI_THEME_COLOR_ACCENT));
        break;

    case WEB_OTA_PROGRESS_FAILED:
        firmware_screen_set_touch_locked(false);
        firmware_screen_set_flash_progress(progress.percent);
        firmware_screen_set_flash_busy(false);
        firmware_screen_set_page_status(
            "Firmware update failed.",
            lv_color_hex(UI_COLOR_RED));
        break;

    case WEB_OTA_PROGRESS_IDLE:
    default:
        firmware_screen_set_touch_locked(false);
        firmware_screen_set_flash_progress(0U);
        firmware_screen_set_flash_busy(false);
        firmware_screen_refresh_page_status();
        break;
    }

    s_last_ota_state = progress.state;
    s_last_ota_percent = progress.percent;
    s_last_ota_error = progress.last_error;
    s_ota_snapshot_valid = true;
}

static void firmware_screen_poll_handshake_scan(void)
{
#if !FIRMWARE_QEMU_PIN_TEST_MODE
    if (!s_handshake_scan_active || !s_active) return;

    web_ota_handshake_status_t status = {0};
    const esp_err_t status_error = web_ota_handshake_get_status(&status);
    if (status_error != ESP_OK) {
        s_handshake_scan_active = false;
        firmware_screen_set_flash_busy(false);
        firmware_screen_set_page_status(
            "The web handshake service is unavailable.",
            lv_color_hex(UI_COLOR_RED));
        return;
    }

    if (status.state == WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY) {
        const esp_err_t claim_error = web_ota_handshake_claim_display();
        if (claim_error == ESP_OK) {
            s_handshake_scan_active = false;
            s_handshake_claimed = true;
            firmware_screen_set_flash_busy(false);
            firmware_screen_open_install_popup();
            return;
        }
        if (claim_error != ESP_ERR_NOT_FOUND) {
            s_handshake_scan_active = false;
            firmware_screen_set_flash_busy(false);
            firmware_screen_set_page_status(
                "The web handshake expired. Start again from the dashboard.",
                lv_color_hex(UI_COLOR_ORANGE));
            return;
        }
    } else if (status.state == WEB_OTA_HANDSHAKE_LOCKED) {
        s_handshake_scan_active = false;
        s_failed_attempts = status.failed_attempts;
        s_lockout_active = true;
        s_lockout_started = lv_tick_get();
        firmware_screen_set_flash_busy(false);
        firmware_screen_set_page_status(
            "Too many OTA PIN attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
        return;
    } else if (status.state == WEB_OTA_HANDSHAKE_EXPIRED ||
               status.state == WEB_OTA_HANDSHAKE_CANCELLED ||
               status.state == WEB_OTA_HANDSHAKE_FAILED) {
        s_handshake_scan_active = false;
        firmware_screen_set_flash_busy(false);
        firmware_screen_set_page_status(
            "The web handshake expired. Start again from the dashboard.",
            lv_color_hex(UI_COLOR_ORANGE));
        return;
    }

    if (lv_tick_elaps(s_handshake_scan_started) >=
        FIRMWARE_HANDSHAKE_SCAN_TIMEOUT_MS) {
        s_handshake_scan_active = false;
        firmware_screen_set_flash_busy(false);
        firmware_screen_set_page_status(
            "No web handshake detected. Start from the dashboard.",
            lv_color_hex(UI_COLOR_ORANGE));
    }
#endif
}

static void firmware_screen_verify_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    if (s_active) {
        firmware_screen_poll_ota_progress();
        firmware_screen_poll_handshake_scan();
    }

    if (s_lockout_active &&
        lv_tick_elaps(s_lockout_started) >= FIRMWARE_VERIFY_LOCKOUT_MS) {
        s_lockout_active = false;
        s_failed_attempts = 0U;
        firmware_screen_refresh_page_status();
        if (s_install_overlay != NULL && s_active) {
            firmware_screen_set_modal_status(
                "Enter the six-digit OTA PIN.",
                ui_theme_get_color(UI_THEME_COLOR_MUTED));
            firmware_screen_update_modal_controls();
        }
    }

    if (!s_worker_done) return;

    s_worker_done = false;
    firmware_screen_release_worker_task();
    s_verify_pending = false;

    if (s_worker_cancelled || s_verify_cancelled) {
        s_worker_cancelled = false;
        s_verify_cancelled = false;
        if (s_active && s_install_overlay != NULL) {
            firmware_screen_set_modal_status(
                "OTA verification cancelled.",
                ui_theme_get_color(UI_THEME_COLOR_MUTED));
            firmware_screen_refresh_pin_availability();
        } else if (s_verify_timer != NULL) {
            lv_timer_pause(s_verify_timer);
        }
        return;
    }

    if (s_worker_handshake_error != ESP_OK) {
        s_handshake_claimed = false;
        firmware_screen_set_modal_status(
            "The OTA handshake expired. Start again from the dashboard.",
            lv_color_hex(UI_COLOR_ORANGE));
        firmware_screen_close_install_popup();
        firmware_screen_set_page_status(
            "The OTA handshake expired. Start again from the dashboard.",
            lv_color_hex(UI_COLOR_ORANGE));
        firmware_screen_set_verifying(false);
        firmware_screen_update_modal_controls();
        return;
    }

    if (s_worker_result) {
        s_handshake_claimed = false;
        s_failed_attempts = 0U;
        firmware_screen_close_install_popup();
        firmware_screen_set_page_status(
            "OTA PIN accepted. Waiting for firmware upload...",
            lv_color_hex(UI_COLOR_GREEN));
        return;
    }

    s_failed_attempts = s_worker_handshake_status.failed_attempts;
    if (s_pin_textarea != NULL) {
        lv_textarea_set_text(s_pin_textarea, "");
        lv_textarea_set_password_mode(s_pin_textarea, true);
    }
    s_pin_visible = false;
    if (s_eye_button != NULL) {
        lv_obj_t *eye_label = lv_obj_get_child(s_eye_button, 0);
        if (eye_label != NULL) {
            lv_label_set_text(eye_label, LV_SYMBOL_EYE_OPEN);
        }
    }

    if (s_worker_handshake_status.state == WEB_OTA_HANDSHAKE_LOCKED ||
        s_failed_attempts >= FIRMWARE_VERIFY_ATTEMPTS) {
        s_lockout_active = true;
        s_lockout_started = lv_tick_get();
        firmware_screen_set_modal_status(
            "Too many attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
        firmware_screen_close_install_popup();
        firmware_screen_set_page_status(
            "Too many attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else {
        firmware_screen_set_modal_status(
            "Incorrect PIN. Try again.",
            lv_color_hex(UI_COLOR_RED));
        firmware_screen_set_page_status(
            "Incorrect PIN. Try again.",
            lv_color_hex(UI_COLOR_RED));
    }
    firmware_screen_set_verifying(false);
    firmware_screen_update_modal_controls();
}

static void firmware_screen_open_install_popup(void)
{
    if (s_verify_pending || !s_active) return;
#if !FIRMWARE_QEMU_PIN_TEST_MODE
    if (!s_handshake_claimed) return;
#endif

    firmware_screen_close_install_popup();
    firmware_screen_refresh_pin_availability();

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) return;

    lv_obj_t *top = lv_display_get_layer_top(display);
    s_install_overlay = lv_obj_create(top);
    lv_obj_set_size(s_install_overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(s_install_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_install_overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_install_overlay, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_install_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_install_overlay, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(s_install_overlay, firmware_screen_overlay_event_cb,
                        LV_EVENT_CLICKED, NULL);

    /* Match the existing Owner PIN modal: same dim layer, dialog size,
     * input field, eye control, keypad, spinner and action-button placement. */
    lv_obj_t *dialog = lv_obj_create(s_install_overlay);
    lv_obj_set_size(dialog, 302, 228);
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, ui_theme_get_color(UI_THEME_COLOR_PANEL),
                               LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(dialog, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(dialog, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dialog, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(dialog, false);

    s_pin_visible = false;

    s_pin_textarea = lv_textarea_create(dialog);
    lv_obj_set_size(s_pin_textarea, 280, 32);
    lv_obj_set_pos(s_pin_textarea, 2, 4);
    lv_obj_set_style_bg_color(s_pin_textarea,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_pin_textarea, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_pin_textarea,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_color(s_pin_textarea,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(s_pin_textarea, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_pin_textarea, 6, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(s_pin_textarea, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_left(s_pin_textarea, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_right(s_pin_textarea, 3, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_pin_textarea, LV_TEXT_ALIGN_CENTER,
                                LV_PART_MAIN);
    lv_obj_set_style_text_align(s_pin_textarea, LV_TEXT_ALIGN_CENTER,
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_color(s_pin_textarea,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_style_text_color(s_pin_textarea,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_textarea_set_one_line(s_pin_textarea, true);
    lv_textarea_set_password_mode(s_pin_textarea, true);
    lv_textarea_set_max_length(s_pin_textarea, WEB_AUTH_NVS_PIN_LENGTH);
    lv_textarea_set_accepted_chars(s_pin_textarea, "0123456789");
    lv_textarea_set_placeholder_text(
        s_pin_textarea, "6-digit");
    lv_obj_add_state(s_pin_textarea, LV_STATE_FOCUSED);

    s_pin_prefix_label = lv_label_create(dialog);
    lv_label_set_text(s_pin_prefix_label,
                      ui_language_translate_text("OTA PIN:"));
    lv_obj_set_style_text_font(s_pin_prefix_label, UI_FONT_REGULAR(10),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_pin_prefix_label,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_align_to(s_pin_prefix_label, s_pin_textarea,
                    LV_ALIGN_LEFT_MID, 9, 0);
    lv_obj_set_clickable(s_pin_prefix_label, false);

    s_eye_button = ui_button_create_cancelable(dialog);
    lv_obj_set_size(s_eye_button, 26, 26);
    lv_obj_set_style_pad_all(s_eye_button, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_eye_button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(s_eye_button, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_eye_button, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_align_to(s_eye_button, s_pin_textarea,
                    FIRMWARE_VERIFY_EYE_ALIGN,
                    FIRMWARE_VERIFY_EYE_OFFSET_X,
                    FIRMWARE_VERIFY_EYE_OFFSET_Y);
    lv_obj_add_event_cb(s_eye_button, firmware_screen_eye_event_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_t *eye_label = lv_label_create(s_eye_button);
    lv_label_set_text(eye_label, LV_SYMBOL_EYE_OPEN);
    lv_obj_set_style_text_font(eye_label, UI_FONT_REGULAR(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(eye_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_center(eye_label);

    s_modal_status_label = lv_label_create(dialog);
    lv_label_set_text(
        s_modal_status_label,
        ui_language_translate_text("Enter the six-digit OTA PIN."));
    lv_obj_set_width(s_modal_status_label, 280);
    lv_label_set_long_mode(s_modal_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_modal_status_label, UI_FONT_SEMIBOLD(8),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_modal_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_align(s_modal_status_label, LV_ALIGN_BOTTOM_LEFT, 0, -27);

    s_spinner = lv_spinner_create(dialog);
    lv_obj_set_size(s_spinner, 18, 18);
    lv_spinner_set_anim_duration(s_spinner, 1000);
    lv_spinner_set_arc_sweep(s_spinner, 180);
    lv_obj_set_style_arc_width(s_spinner, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_spinner,
                               ui_theme_get_color(UI_THEME_COLOR_BORDER),
                               LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_spinner, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_spinner,
                               ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                               LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_spinner, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_opa(s_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_clickable(s_spinner, false);
    lv_obj_align_to(s_spinner, s_eye_button, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_hidden(s_spinner, true);

    char cancel_text[24];
    (void)snprintf(cancel_text, sizeof(cancel_text), "%s %s",
                   LV_SYMBOL_CLOSE,
                   ui_language_translate_text("CANCEL"));
    s_cancel_button = firmware_screen_create_dialog_button(
        dialog, cancel_text, firmware_screen_cancel_event_cb, UI_COLOR_RED);
    lv_obj_set_size(s_cancel_button, 88, 22);
    lv_obj_align(s_cancel_button, LV_ALIGN_BOTTOM_LEFT, 24, 0);

    char install_text[24];
    (void)snprintf(install_text, sizeof(install_text), "%s %s",
                   LV_SYMBOL_OK,
                   ui_language_translate_text("INSTALL"));
    s_install_action_button = firmware_screen_create_dialog_button(
        dialog, install_text, firmware_screen_install_event_cb, UI_COLOR_GREEN);
    lv_obj_set_size(s_install_action_button, 88, 22);
    lv_obj_align(s_install_action_button, LV_ALIGN_BOTTOM_RIGHT, -24, 0);

    static const char *pin_keypad_map[] = {
        "1", "2", "3", "\n",
        "4", "5", "6", "\n",
        "7", "8", "9", "\n",
        "DEL", "0", "CLR", NULL
    };
    s_pin_keypad = lv_buttonmatrix_create(dialog);
    lv_obj_set_size(s_pin_keypad, 275, 124);
    lv_obj_set_pos(s_pin_keypad, 4, 45);
    lv_buttonmatrix_set_map(s_pin_keypad, pin_keypad_map);
    lv_obj_set_click_focusable(s_pin_keypad, false);
    lv_obj_add_event_cb(s_pin_keypad, firmware_screen_keypad_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_style_bg_color(s_pin_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_border_width(s_pin_keypad, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_pin_keypad, 1, LV_PART_MAIN);
    /* Preserve the File Manager keypad's bottom inset so the final row
     * shadows remain inside the button-matrix clip area. */
    lv_obj_set_style_pad_bottom(s_pin_keypad, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_pin_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS);
    lv_obj_set_style_text_color(s_pin_keypad,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_ITEMS);
    lv_obj_set_style_border_color(s_pin_keypad,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_ITEMS);
    lv_obj_set_style_bg_color(s_pin_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                              LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_font(s_pin_keypad, UI_FONT_REGULAR(10),
                               LV_PART_ITEMS);
    lv_obj_set_style_bg_color(s_pin_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_set_style_text_color(s_pin_keypad,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_ITEMS | LV_STATE_DISABLED);

    if (s_lockout_active) {
        firmware_screen_set_modal_status(
            "Too many attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else if (!s_pin_available) {
#if !FIRMWARE_QEMU_PIN_TEST_MODE
        firmware_screen_set_modal_status(
            !web_auth_is_configured()
                ? "Owner account is not configured."
                : "OTA PIN is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
#else
        firmware_screen_set_modal_status(
            "OTA PIN verification is unavailable.",
            lv_color_hex(UI_COLOR_ORANGE));
#endif
    }

    firmware_screen_update_modal_controls();
}

static void firmware_screen_verify_button_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        !s_active || s_verify_pending || s_handshake_scan_active) {
        return;
    }

    firmware_screen_refresh_pin_availability();
    if (!s_pin_available) {
        /* Do not claim a web request when the local Owner PIN cannot be checked. */
        return;
    }
    if (s_lockout_active) {
        firmware_screen_set_page_status(
            "Too many OTA PIN attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
        return;
    }

#if FIRMWARE_QEMU_PIN_TEST_MODE
    /* Preserve the offline QEMU-only test PIN path. */
    firmware_screen_set_flash_busy(true);
    firmware_screen_open_install_popup();
    firmware_screen_set_flash_busy(false);
#else
    s_handshake_scan_active = true;
    s_handshake_scan_started = lv_tick_get();
    firmware_screen_set_flash_busy(true);
    firmware_screen_set_page_status(
        "Searching for a web handshake...",
        ui_theme_get_color(UI_THEME_COLOR_ACCENT));
#endif
}

static void firmware_screen_set_metric_value(ui_metric_card_t *card,
                                              const char *value,
                                              uint8_t font_size)
{
    if (card == NULL || card->value_label == NULL) return;

    lv_label_set_text(card->value_label, value != NULL ? value : "Unknown");
    lv_obj_set_style_text_font(
        card->value_label, UI_FONT_SEMIBOLD(font_size), LV_PART_MAIN);

    if (card->unit_label != NULL) {
        lv_obj_set_hidden(card->unit_label, true);
    }
}

static lv_obj_t *firmware_screen_create_metrics(lv_obj_t *parent)
{
    lv_obj_t *metrics = lv_obj_create(parent);
    if (metrics == NULL) return NULL;

    lv_obj_set_size(metrics, lv_pct(100), 120);
    lv_obj_set_style_bg_opa(metrics, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(metrics, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_column(metrics, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(metrics, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(metrics, false);

    ui_metric_card_create(metrics, "RUNNING VERSION", "",
                          &s_running_version_card);
    ui_metric_card_create(metrics, "RUNNING PARTITION", "",
                          &s_running_partition_card);
    ui_metric_card_create(metrics, "UPDATE PARTITION", "",
                          &s_update_partition_card);

    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *update = esp_ota_get_next_update_partition(NULL);

    const char *version = (app != NULL && app->version[0] != '\0')
                              ? app->version : "Unknown";
    const char *running_label = running != NULL ? running->label : "Unknown";
    const char *update_label = update != NULL ? update->label : "Unavailable";

    /* Keep long build identifiers readable inside the standard 48%-width card. */
    firmware_screen_set_metric_value(&s_running_version_card, version, 16U);
    firmware_screen_set_metric_value(&s_running_partition_card,
                                     running_label, 16U);
    firmware_screen_set_metric_value(&s_update_partition_card,
                                     update_label, 16U);

    return metrics;
}

static lv_obj_t *firmware_screen_create_verify_button(lv_obj_t *parent)
{
    /* Invisible layout reference: keep the same two-column card footprint,
     * but expose only the inset native LVGL button to the user. */
    lv_obj_t *card = lv_obj_create(parent);
    if (card == NULL) return NULL;

    lv_obj_set_size(card, lv_pct(48), 57);
    lv_obj_set_style_bg_opa(card, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(card, 7, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(card, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(card, false);

    lv_obj_t *button = ui_button_create_cancelable(card);
    if (button == NULL) {
        lv_obj_delete(card);
        return NULL;
    }

    /* Keep the inset dimensions; leave appearance entirely to the LVGL theme. */
    lv_obj_set_size(button, lv_pct(100), lv_pct(100));
    lv_obj_center(button);
    lv_obj_add_event_cb(button, firmware_screen_verify_button_event_cb,
                        LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(button);
    if (label != NULL) {
        lv_label_set_text(label, ui_language_translate_text("VERIFY"));
        lv_obj_set_style_text_font(label, UI_FONT_BOLD(10), LV_PART_MAIN);
        lv_obj_center(label);
        lv_obj_set_clickable(label, false);
    }
    return button;
}

static lv_obj_t *firmware_screen_create_page_status(lv_obj_t *parent)
{
    /*
     * Keep the status row content-sized so it occupies the same vertical
     * space as the original label. The spinner ignores the row layout and
     * is overlaid at the right, so it cannot push the progress bar down.
     */
    lv_obj_t *row = lv_obj_create(parent);
    if (row == NULL) return NULL;

    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);
    /* Visual-only offset: move status text/spinner closer to the progress bar. */
    lv_obj_set_style_translate_y(row, 3, LV_PART_MAIN);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_overflow_visible(row, true);

    lv_obj_t *label = lv_label_create(row);
    if (label == NULL) return NULL;

    lv_label_set_text(label, "OTA PIN verification is ready.");
    lv_obj_set_width(label, lv_pct(92));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_set_clickable(label, false);

    s_flash_spinner = lv_spinner_create(row);
    if (s_flash_spinner != NULL) {
        lv_obj_set_size(s_flash_spinner, 18, 18);
        lv_spinner_set_anim_duration(s_flash_spinner, 1000);
        lv_spinner_set_arc_sweep(s_flash_spinner, 180);
        lv_obj_set_style_arc_width(s_flash_spinner, 3, LV_PART_MAIN);
        lv_obj_set_style_arc_color(s_flash_spinner,
                                   ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                   LV_PART_MAIN);
        lv_obj_set_style_arc_width(s_flash_spinner, 3, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(s_flash_spinner,
                                   ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                   LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(s_flash_spinner, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(s_flash_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_style_border_opa(s_flash_spinner, LV_OPA_TRANSP,
                                    LV_PART_KNOB);
        lv_obj_set_clickable(s_flash_spinner, false);

        /* Overlay at the right of the status line without affecting its size. */
        lv_obj_set_ignore_layout(s_flash_spinner, true);
        lv_obj_align(s_flash_spinner, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_set_hidden(s_flash_spinner, true);
        lv_obj_move_foreground(s_flash_spinner);
    }

    return label;
}

static lv_obj_t *firmware_screen_create_flash_progress(lv_obj_t *parent)
{
    /* Keep the original progress-bar geometry and page position unchanged. */
    lv_obj_t *bar = lv_bar_create(parent);
    if (bar == NULL) return NULL;

    lv_obj_set_size(bar, lv_pct(100), 7);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar, ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(bar,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_clickable(bar, false);
    return bar;
}

lv_obj_t *firmware_screen_create(lv_obj_t *parent)
{
    if (parent == NULL) return NULL;

    s_page = ui_page_create(parent);
    if (s_page == NULL) return NULL;

    (void)ui_page_add_header(
        s_page, "Firmware", "OTA access verification",
        UI_DEVICE_SOURCE_NONE);

    lv_obj_t *metrics = firmware_screen_create_metrics(s_page);
    if (metrics != NULL) {
        s_verify_button = firmware_screen_create_verify_button(metrics);
    }
    s_page_status_label = firmware_screen_create_page_status(s_page);
    s_flash_progress_bar = firmware_screen_create_flash_progress(s_page);

    s_active = false;
    s_touch_locked = false;
    s_pin_available = false;
    s_verify_pending = false;
    s_handshake_scan_active = false;
    s_handshake_claimed = false;
    s_handshake_scan_started = 0U;
    s_lockout_active = false;
    s_pin_visible = false;
    s_failed_attempts = 0U;
    s_verify_cancelled = false;
    s_worker_cancelled = false;
    s_worker_done = false;
    s_worker_result = false;
    s_worker_handshake_error = ESP_OK;
    memset(&s_worker_handshake_status, 0,
           sizeof(s_worker_handshake_status));
    s_verify_worker_task = NULL;
    s_verify_uses_psram_stack = false;
    s_ota_snapshot_valid = false;
    s_last_ota_state = WEB_OTA_PROGRESS_IDLE;
    s_last_ota_percent = 0U;
    s_last_ota_error = ESP_OK;
    firmware_screen_set_flash_busy(false);

    s_verify_timer = lv_timer_create(firmware_screen_verify_timer_cb, 100U, NULL);
    if (s_verify_timer != NULL) lv_timer_pause(s_verify_timer);

    return s_page;
}

void firmware_screen_set_flash_progress(unsigned percent)
{
    if (s_flash_progress_bar == NULL) return;

    if (percent > 100U) percent = 100U;
    lv_bar_set_value(s_flash_progress_bar, (int32_t)percent, LV_ANIM_OFF);
}

void firmware_screen_set_flash_busy(bool busy)
{
    if (s_flash_spinner == NULL) return;

    lv_obj_set_hidden(s_flash_spinner, !busy);
}

void firmware_screen_set_active(bool active)
{
    if (s_page == NULL || s_active == active) return;
    s_active = active;

    ESP_LOGI(TAG, "Firmware page activation: %s", active ? "enter" : "leave");

    if (!active) {
        s_handshake_scan_active = false;
        firmware_screen_set_flash_busy(false);
        if (s_verify_pending) {
            /* Keep the timer alive until the worker returns so it can be
             * reclaimed safely by the LVGL task. */
            s_verify_cancelled = true;
        } else {
            s_verify_cancelled = false;
            if (s_verify_timer != NULL) lv_timer_pause(s_verify_timer);
        }

        firmware_screen_close_install_popup();
        /* The verification worker owns the PIN buffer while it is running.
         * It clears the credential before publishing its completion flag. */
        if (!s_verify_pending) {
            memset(s_verify_pin, 0, sizeof(s_verify_pin));
        }
        return;
    }

    if (s_verify_timer != NULL) lv_timer_resume(s_verify_timer);
    ESP_LOGI(TAG, "Refreshing OTA PIN availability on Core 1");
    firmware_screen_refresh_pin_availability();
    ESP_LOGI(TAG, "Firmware page ready: pin_available=%s timer=%s overlay=%s",
             s_pin_available ? "yes" : "no",
             s_verify_timer != NULL ? "ready" : "missing",
             s_install_overlay != NULL ? "open" : "closed");

    if (s_lockout_active && s_install_overlay != NULL) {
        firmware_screen_set_modal_status(
            "Too many attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
    }
}
