#include "screens/firmware_screen.h"

#include "widgets/ui_components.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "web_auth.h"
#include "project_config.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"

#define FIRMWARE_VERIFY_ATTEMPTS          5U
#define FIRMWARE_VERIFY_LOCKOUT_MS    30000U
#define FIRMWARE_VERIFY_TASK_STACK_SIZE 4096U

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
 * credential is isolated to QEMU so the verification UI remains testable. */
#if defined(CONFIG_DISPLAY_PORT_BACKEND_QEMU) && CONFIG_DISPLAY_PORT_BACKEND_QEMU
#define FIRMWARE_QEMU_PIN_TEST_MODE 1
#define FIRMWARE_QEMU_TEST_PIN      "123456"
#else
#define FIRMWARE_QEMU_PIN_TEST_MODE 0
#endif

static lv_obj_t *s_page;
static lv_obj_t *s_pin_textarea;
static lv_obj_t *s_pin_keypad;
static lv_obj_t *s_verify_button;
static lv_obj_t *s_status_label;
static lv_obj_t *s_info_label;
static lv_obj_t *s_verified_label;
static lv_timer_t *s_verify_timer;

static bool s_active;
static bool s_pin_available;
static bool s_verified;
static bool s_verify_pending;
static bool s_lockout_active;
static bool s_verify_uses_psram_stack;
static unsigned s_failed_attempts;
static uint32_t s_lockout_started;

static TaskHandle_t s_verify_worker_task;
static volatile bool s_verify_cancelled;
static volatile bool s_worker_cancelled;
static volatile bool s_worker_done;
static volatile bool s_worker_result;
static char s_verify_pin[WEB_AUTH_NVS_PIN_LENGTH + 1U];

static void firmware_screen_update_controls(void);
static void firmware_screen_refresh_pin_availability(void);

static void firmware_screen_set_status(const char *english, lv_color_t color)
{
    if (s_status_label == NULL || english == NULL) return;

    const char *translated = ui_language_translate_text(english);
    lv_label_set_text(s_status_label,
                      translated != NULL ? translated : english);
    lv_obj_set_style_text_color(s_status_label, color, LV_PART_MAIN);
}

static void firmware_screen_show_form(bool visible)
{
    if (s_pin_textarea != NULL) {
        lv_obj_set_hidden(s_pin_textarea, !visible);
    }
    if (s_pin_keypad != NULL) {
        lv_obj_set_hidden(s_pin_keypad, !visible);
    }
    if (s_verify_button != NULL) {
        lv_obj_set_hidden(s_verify_button, !visible);
    }
    if (s_verified_label != NULL) {
        lv_obj_set_hidden(s_verified_label, visible);
    }
}

static void firmware_screen_update_controls(void)
{
    const bool enabled = s_active && s_pin_available &&
                         s_verify_timer != NULL &&
                         !s_verify_pending && !s_lockout_active &&
                         !s_verified;

    if (s_pin_textarea != NULL) {
        if (enabled) lv_obj_remove_state(s_pin_textarea, LV_STATE_DISABLED);
        else lv_obj_add_state(s_pin_textarea, LV_STATE_DISABLED);
    }
    if (s_pin_keypad != NULL) {
        if (enabled) lv_obj_remove_state(s_pin_keypad, LV_STATE_DISABLED);
        else lv_obj_add_state(s_pin_keypad, LV_STATE_DISABLED);
    }
    if (s_verify_button != NULL) {
        if (enabled) lv_obj_remove_state(s_verify_button, LV_STATE_DISABLED);
        else lv_obj_add_state(s_verify_button, LV_STATE_DISABLED);
    }
}

static void firmware_screen_refresh_pin_availability(void)
{
    s_pin_available = (s_verify_timer != NULL);
    if (!s_pin_available) {
        firmware_screen_set_status(
            "Firmware PIN verification is unavailable.",
            lv_color_hex(UI_COLOR_ORANGE));
        firmware_screen_update_controls();
        return;
    }

#if !FIRMWARE_QEMU_PIN_TEST_MODE
    if (!web_auth_is_configured()) {
        s_pin_available = false;
        firmware_screen_set_status(
            "Owner account is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else if (!web_auth_nvs_pin_is_configured()) {
        s_pin_available = false;
        firmware_screen_set_status(
            "NVS PIN is not configured.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else {
        firmware_screen_set_status(
            "Enter the six-digit NVS PIN.",
            ui_theme_get_color(UI_THEME_COLOR_MUTED));
    }
#else
    firmware_screen_set_status(
        "Enter the six-digit NVS PIN.",
        ui_theme_get_color(UI_THEME_COLOR_MUTED));
#endif

    firmware_screen_update_controls();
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
    const bool verified =
        s_verify_pin[0] != '\0' &&
        strcmp(s_verify_pin, FIRMWARE_QEMU_TEST_PIN) == 0;
#else
    /* Use the same salted NVS PIN verifier as the protected File Manager.
     * This verifies the credential only; it does not unlock NVS storage. */
    const bool verified = web_auth_verify_nvs_pin(s_verify_pin);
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

static void firmware_screen_verify_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    if (s_lockout_active &&
        lv_tick_elaps(s_lockout_started) >= FIRMWARE_VERIFY_LOCKOUT_MS) {
        s_lockout_active = false;
        s_failed_attempts = 0U;
        if (s_active && !s_verified) {
            firmware_screen_refresh_pin_availability();
        }
    }

    if (!s_worker_done) return;

    s_worker_done = false;
    firmware_screen_release_worker_task();
    s_verify_pending = false;

    if (s_worker_cancelled || s_verify_cancelled) {
        s_worker_cancelled = false;
        s_verify_cancelled = false;
        if (s_active && !s_verified) {
            firmware_screen_set_status(
                "Firmware verification cancelled.",
                ui_theme_get_color(UI_THEME_COLOR_MUTED));
            firmware_screen_refresh_pin_availability();
        } else if (s_verify_timer != NULL) {
            lv_timer_pause(s_verify_timer);
        }
        return;
    }

    if (s_worker_result) {
        s_verified = true;
        s_failed_attempts = 0U;
        firmware_screen_show_form(false);
        if (s_verified_label != NULL) {
            const char *message = ui_language_translate_text(
                "Firmware access verified. OTA installation controls can be added here next.");
            lv_label_set_text(
                s_verified_label,
                message != NULL
                    ? message
                    : "Firmware access verified. OTA installation controls can be added here next.");
        }
        firmware_screen_set_status(
            "Firmware access verified.",
            ui_theme_get_color(UI_THEME_COLOR_GREEN));
        firmware_screen_update_controls();
        return;
    }

    ++s_failed_attempts;
    if (s_pin_textarea != NULL) {
        lv_textarea_set_text(s_pin_textarea, "");
        lv_textarea_set_password_mode(s_pin_textarea, true);
    }

    if (s_failed_attempts >= FIRMWARE_VERIFY_ATTEMPTS) {
        s_lockout_active = true;
        s_lockout_started = lv_tick_get();
        firmware_screen_set_status(
            "Too many attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
    } else {
        firmware_screen_set_status(
            "Incorrect PIN. Try again.",
            lv_color_hex(UI_COLOR_RED));
    }
    firmware_screen_update_controls();
}

static void firmware_screen_keypad_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED ||
        s_pin_textarea == NULL || s_verify_pending ||
        s_lockout_active || !s_pin_available || s_verified) {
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

static void firmware_screen_verify_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_pin_textarea == NULL || !s_active || !s_pin_available ||
        s_verify_pending || s_lockout_active || s_verified ||
        s_verify_timer == NULL) {
        return;
    }

    const char *pin = lv_textarea_get_text(s_pin_textarea);
    if (pin == NULL ||
        strnlen(pin, WEB_AUTH_NVS_PIN_LENGTH + 1U) !=
            WEB_AUTH_NVS_PIN_LENGTH) {
        firmware_screen_set_status(
            "Enter all six PIN digits.",
            lv_color_hex(UI_COLOR_ORANGE));
        return;
    }

    (void)strlcpy(s_verify_pin, pin, sizeof(s_verify_pin));
    lv_textarea_set_text(s_pin_textarea, "");
    lv_textarea_set_password_mode(s_pin_textarea, true);

    s_verify_pending = true;
    s_worker_done = false;
    s_worker_result = false;
    s_worker_cancelled = false;
    s_verify_cancelled = false;
    firmware_screen_set_status(
        "VERIFYING NVS PIN...",
        ui_theme_get_color(UI_THEME_COLOR_ACCENT));
    firmware_screen_update_controls();

    BaseType_t created = pdFAIL;
    s_verify_worker_task = NULL;
    s_verify_uses_psram_stack = false;
#if FIRMWARE_VERIFY_PSRAM_STACK_SUPPORTED
    s_verify_uses_psram_stack = true;
    created = xTaskCreateWithCaps(
        firmware_screen_verify_worker, "fw_pin_verify",
        FIRMWARE_VERIFY_TASK_STACK_SIZE, NULL, 3U,
        &s_verify_worker_task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (created != pdPASS) {
        s_verify_worker_task = NULL;
        s_verify_uses_psram_stack = false;
    }
#endif
    if (created != pdPASS) {
        created = xTaskCreate(
            firmware_screen_verify_worker, "fw_pin_verify",
            FIRMWARE_VERIFY_TASK_STACK_SIZE, NULL, 3U,
            &s_verify_worker_task);
    }
    if (created != pdPASS) {
        memset(s_verify_pin, 0, sizeof(s_verify_pin));
        s_verify_pending = false;
        s_verify_worker_task = NULL;
        s_verify_uses_psram_stack = false;
        firmware_screen_set_status(
            "Could not start verification task.",
            lv_color_hex(UI_COLOR_RED));
        firmware_screen_update_controls();
    }
}

static lv_obj_t *firmware_screen_create_verify_button(lv_obj_t *parent)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    lv_obj_set_size(button, 80, 22);
    lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(button, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 2, LV_PART_MAIN);
    lv_obj_add_event_cb(button, firmware_screen_verify_event_cb,
                        LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, ui_language_translate_text("VERIFY"));
    lv_obj_set_style_text_font(label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(label, ui_theme_get_color(UI_THEME_COLOR_CARD),
                                LV_PART_MAIN);
    lv_obj_center(label);
    return button;
}

lv_obj_t *firmware_screen_create(lv_obj_t *parent)
{
    if (parent == NULL) return NULL;

    s_page = ui_page_create(parent);
    if (s_page == NULL) return NULL;

    (void)ui_page_add_header(
        s_page, "Firmware", "OTA access verification",
        UI_DEVICE_SOURCE_NONE);

    lv_obj_t *panel = lv_obj_create(s_page);
    if (panel == NULL) return s_page;
    lv_obj_set_size(panel, lv_pct(100), 160);
    lv_obj_set_style_bg_color(panel, ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(panel, ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(panel, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(panel, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(panel, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(panel, false);

    s_info_label = lv_label_create(panel);
    lv_label_set_text(
        s_info_label,
        ui_language_translate_text(
            "Enter the six-digit NVS PIN to verify firmware access."));
    lv_obj_set_width(s_info_label, lv_pct(100));
    lv_label_set_long_mode(s_info_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_info_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_info_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_set_pos(s_info_label, 2, 2);

    s_pin_textarea = lv_textarea_create(panel);
    lv_obj_set_size(s_pin_textarea, lv_pct(100), 27);
    lv_obj_set_pos(s_pin_textarea, 2, 19);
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
    lv_obj_set_style_radius(s_pin_textarea, 5, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(s_pin_textarea, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_pin_textarea, 2, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_pin_textarea, LV_TEXT_ALIGN_CENTER,
                                LV_PART_MAIN);
    lv_obj_set_style_text_font(s_pin_textarea, UI_FONT_SEMIBOLD(12),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_pin_textarea,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_textarea_set_one_line(s_pin_textarea, true);
    lv_textarea_set_password_mode(s_pin_textarea, true);
    lv_textarea_set_max_length(s_pin_textarea, WEB_AUTH_NVS_PIN_LENGTH);
    lv_textarea_set_accepted_chars(s_pin_textarea, "0123456789");
    lv_textarea_set_placeholder_text(s_pin_textarea, "6-digit PIN");
    lv_obj_add_state(s_pin_textarea, LV_STATE_FOCUSED);

    static const char *pin_keypad_map[] = {
        "1", "2", "3", "\n",
        "4", "5", "6", "\n",
        "7", "8", "9", "\n",
        "DEL", "0", "CLR", NULL
    };
    s_pin_keypad = lv_buttonmatrix_create(panel);
    lv_obj_set_size(s_pin_keypad, lv_pct(100), 78);
    lv_obj_set_pos(s_pin_keypad, 2, 49);
    lv_buttonmatrix_set_map(s_pin_keypad, pin_keypad_map);
    lv_obj_set_click_focusable(s_pin_keypad, false);
    lv_obj_add_event_cb(s_pin_keypad, firmware_screen_keypad_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_style_bg_color(s_pin_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_border_width(s_pin_keypad, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_pin_keypad, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(s_pin_keypad, 5, LV_PART_MAIN);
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
    lv_obj_set_style_text_font(s_pin_keypad, UI_FONT_SEMIBOLD(9),
                               LV_PART_ITEMS);
    lv_obj_set_style_bg_color(s_pin_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_set_style_text_color(s_pin_keypad,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_ITEMS | LV_STATE_DISABLED);

    s_status_label = lv_label_create(panel);
    lv_obj_set_width(s_status_label, lv_pct(66));
    lv_obj_set_height(s_status_label, 22);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_status_label, UI_FONT_SEMIBOLD(7),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_set_pos(s_status_label, 3, 132);

    s_verify_button = firmware_screen_create_verify_button(panel);
    if (s_verify_button != NULL) {
        lv_obj_align(s_verify_button, LV_ALIGN_BOTTOM_RIGHT, -1, -2);
    }

    s_verified_label = lv_label_create(panel);
    lv_obj_set_size(s_verified_label, lv_pct(92), 72);
    lv_obj_set_style_text_font(s_verified_label, UI_FONT_SEMIBOLD(10),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_verified_label,
                                ui_theme_get_color(UI_THEME_COLOR_GREEN),
                                LV_PART_MAIN);
    lv_obj_set_style_text_align(s_verified_label, LV_TEXT_ALIGN_CENTER,
                                LV_PART_MAIN);
    lv_label_set_long_mode(s_verified_label, LV_LABEL_LONG_WRAP);
    lv_obj_center(s_verified_label);
    lv_obj_set_hidden(s_verified_label, true);

    s_active = false;
    s_verified = false;
    s_verify_pending = false;
    s_lockout_active = false;
    s_failed_attempts = 0U;
    s_verify_cancelled = false;
    s_worker_cancelled = false;
    s_worker_done = false;
    s_verify_worker_task = NULL;
    s_verify_uses_psram_stack = false;
    s_verify_timer = lv_timer_create(firmware_screen_verify_timer_cb, 100U, NULL);
    if (s_verify_timer != NULL) lv_timer_pause(s_verify_timer);

    firmware_screen_show_form(true);
    firmware_screen_refresh_pin_availability();
    return s_page;
}

void firmware_screen_set_active(bool active)
{
    if (s_page == NULL || s_active == active) return;
    s_active = active;

    if (!active) {
        if (s_verify_pending) {
            /* Keep the timer alive until the worker returns so it can be
             * reclaimed safely by the LVGL task. */
            s_verify_cancelled = true;
        } else {
            s_verify_cancelled = false;
            if (s_verify_timer != NULL) lv_timer_pause(s_verify_timer);
        }
        s_verified = false;
        if (s_pin_textarea != NULL) {
            lv_textarea_set_text(s_pin_textarea, "");
        }
        firmware_screen_show_form(true);
        firmware_screen_update_controls();
        if (s_status_label != NULL) {
            firmware_screen_set_status(
                "Firmware access locked.",
                ui_theme_get_color(UI_THEME_COLOR_MUTED));
        }
        return;
    }

    if (s_verify_timer != NULL) lv_timer_resume(s_verify_timer);
    s_verified = false;
    firmware_screen_show_form(true);
    if (!s_verify_pending) {
        s_verify_cancelled = false;
        firmware_screen_refresh_pin_availability();
    } else {
        firmware_screen_set_status(
            "VERIFYING NVS PIN...",
            ui_theme_get_color(UI_THEME_COLOR_ACCENT));
        firmware_screen_update_controls();
    }

    if (s_lockout_active) {
        firmware_screen_set_status(
            "Too many attempts. Wait 30 seconds.",
            lv_color_hex(UI_COLOR_ORANGE));
    }
}
