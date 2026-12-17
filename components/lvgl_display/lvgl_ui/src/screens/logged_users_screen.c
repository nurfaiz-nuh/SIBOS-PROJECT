#include "screens/logged_users_screen.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "web_server.h"
#include "esp_attr.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t session_id;
    uint32_t visitor_id;
    bool administrator;
    char username[WEB_SERVER_CLIENT_USERNAME_LEN];
    char browser[WEB_SERVER_CLIENT_BROWSER_LEN];
    char ip_address[WEB_SERVER_CLIENT_IP_LEN];
} logged_user_action_context_t;

static lv_obj_t *s_users_container;
static lv_obj_t *s_account_label;
static lv_obj_t *s_account_status_dot;
static lv_obj_t *s_summary_label;
static EXT_RAM_BSS_ATTR logged_user_action_context_t s_action_contexts[WEB_SERVER_CLIENT_LIMIT];
static size_t s_action_context_count;

static lv_obj_t *s_action_overlay;
static lv_obj_t *s_action_dialog;
static lv_obj_t *s_action_title;
static lv_obj_t *s_action_target;
static lv_obj_t *s_action_status;
static lv_obj_t *s_revoke_button;
static lv_obj_t *s_delete_button;
static lv_obj_t *s_cancel_button;
static lv_obj_t *s_revoke_label;
static lv_obj_t *s_delete_label;
static lv_obj_t *s_cancel_label;
static lv_timer_t *s_action_result_timer;
static uint32_t s_next_action_request_id = 1U;
static uint32_t s_pending_action_request_id;
static uint32_t s_selected_session_id;
static uint32_t s_selected_visitor_id;
static bool s_selected_administrator;
static bool s_delete_confirmation;

static void clear_user_rows(void)
{
    if (s_users_container == NULL) return;
    lv_obj_t *child = lv_obj_get_child(s_users_container, 0);
    while (child != NULL) {
        lv_obj_delete(child);
        child = lv_obj_get_child(s_users_container, 0);
    }
    memset(s_action_contexts, 0, sizeof(s_action_contexts));
    s_action_context_count = 0U;
}

static void close_action_dialog(void)
{
    if (s_action_overlay != NULL) {
        lv_obj_delete(s_action_overlay);
    }
    s_action_overlay = NULL;
    s_action_dialog = NULL;
    s_action_title = NULL;
    s_action_target = NULL;
    s_action_status = NULL;
    s_revoke_button = NULL;
    s_delete_button = NULL;
    s_cancel_button = NULL;
    s_revoke_label = NULL;
    s_delete_label = NULL;
    s_cancel_label = NULL;
    s_selected_session_id = 0U;
    s_selected_visitor_id = 0U;
    s_selected_administrator = false;
    s_delete_confirmation = false;
}

static lv_obj_t *create_dialog_button(lv_obj_t *parent,
                                      const char *text,
                                      int32_t width,
                                      int32_t height,
                                      lv_event_cb_t callback,
                                      lv_obj_t **label_out,
                                      uint32_t semantic_color)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    lv_obj_set_size(button, width, height);
    if (semantic_color != 0U) {
        ui_button_set_semantic_color(button, semantic_color);
    } else {
        lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_CARD),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(button, ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                      LV_PART_MAIN);
        lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(button, 6, LV_PART_MAIN);
        lv_obj_set_style_pad_all(button, 2, LV_PART_MAIN);
    }
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(button);
    lv_obj_set_clickable(label, false);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(12), LV_PART_MAIN);
    if (semantic_color == 0U) {
        lv_obj_set_style_text_color(label, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
    }
    lv_obj_center(label);
    if (label_out != NULL) *label_out = label;
    return button;
}

static void action_cancel_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED &&
        s_pending_action_request_id == 0U) {
        close_action_dialog();
    }
}

static void set_action_controls_enabled(bool enabled)
{
    if (s_revoke_button != NULL) {
        if (enabled) lv_obj_remove_state(s_revoke_button, LV_STATE_DISABLED);
        else lv_obj_add_state(s_revoke_button, LV_STATE_DISABLED);
    }
    if (s_delete_button != NULL &&
        !s_selected_administrator) {
        if (enabled) lv_obj_remove_state(s_delete_button, LV_STATE_DISABLED);
        else lv_obj_add_state(s_delete_button, LV_STATE_DISABLED);
    }
    if (s_cancel_button != NULL) {
        if (enabled) lv_obj_remove_state(s_cancel_button, LV_STATE_DISABLED);
        else lv_obj_add_state(s_cancel_button, LV_STATE_DISABLED);
    }
}

static void submit_admin_action(web_server_admin_action_type_t type)
{
    if (s_pending_action_request_id != 0U || s_action_status == NULL) return;

    web_server_admin_action_request_t request = {0};
    request.request_id = s_next_action_request_id++;
    if (request.request_id == 0U) {
        request.request_id = s_next_action_request_id++;
    }
    request.type = type;
    request.session_id = s_selected_session_id;
    if (type == WEB_SERVER_ADMIN_ACTION_DELETE_USER) {
        const char *target = lv_label_get_text(s_action_target);
        if (target == NULL || target[0] == '\0') {
            lv_label_set_text(s_action_status, "The selected account is unavailable.");
            return;
        }
        /* The target label contains username first, followed by browser info. */
        size_t length = strcspn(target, " |");
        if (length == 0U || length >= sizeof(request.username)) {
            lv_label_set_text(s_action_status, "Invalid username.");
            return;
        }
        memcpy(request.username, target, length);
        request.username[length] = '\0';
    }

    const esp_err_t error = web_server_queue_admin_action(&request);
    if (error != ESP_OK) {
        lv_label_set_text(s_action_status,
                          error == ESP_ERR_INVALID_STATE
                              ? "Web server is not running."
                              : error == ESP_ERR_NO_MEM
                                    ? "Not enough memory to queue this action."
                                    : "Could not queue the administrator action.");
        return;
    }

    s_pending_action_request_id = request.request_id;
    lv_label_set_text(s_action_status, "PROCESSING...");
    set_action_controls_enabled(false);
}

static void action_revoke_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        submit_admin_action(WEB_SERVER_ADMIN_ACTION_REVOKE_SESSION);
    }
}

static void action_nudge_visitor_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_selected_visitor_id == 0U || s_action_status == NULL) {
        return;
    }

    const esp_err_t result = web_server_nudge_visitor(s_selected_visitor_id);
    if (result == ESP_OK) {
        if (s_action_title != NULL) {
            lv_label_set_text(s_action_title, "VISITOR NOTIFIED");
        }
        lv_label_set_text(s_action_status,
                          "A sound cue was sent to the visitor's login page.");
        if (s_revoke_button != NULL) lv_obj_set_hidden(s_revoke_button, true);
        if (s_cancel_label != NULL) lv_label_set_text(s_cancel_label, "CLOSE");
    } else {
        lv_label_set_text(s_action_status,
            result == ESP_ERR_NOT_FOUND
                ? "The visitor is no longer active. Refresh the list."
                : "Could not send the visitor notification.");
    }
}

static void action_delete_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_selected_administrator || s_pending_action_request_id != 0U) {
        return;
    }

    if (!s_delete_confirmation) {
        s_delete_confirmation = true;
        if (s_action_title != NULL) {
            lv_label_set_text(s_action_title, "CONFIRM USER DELETION");
        }
        if (s_action_status != NULL) {
            lv_label_set_text(s_action_status,
                              "This also revokes every session for this user.");
        }
        if (s_revoke_button != NULL) lv_obj_set_hidden(s_revoke_button, true);
        if (s_delete_label != NULL) {
            lv_label_set_text(s_delete_label, LV_SYMBOL_TRASH " CONFIRM DELETE");
        }
        if (s_cancel_label != NULL) lv_label_set_text(s_cancel_label, "KEEP USER");
        return;
    }

    submit_admin_action(WEB_SERVER_ADMIN_ACTION_DELETE_USER);
}

static void action_result_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_pending_action_request_id == 0U) return;

    web_server_admin_action_result_t result = {0};
    if (!web_server_take_admin_action_result(&result) ||
        result.request_id != s_pending_action_request_id) {
        return;
    }

    s_pending_action_request_id = 0U;
    set_action_controls_enabled(false);
    if (result.result == ESP_OK) {
        if (s_action_title != NULL) {
            lv_label_set_text(s_action_title,
                s_delete_confirmation ? "USER ACCOUNT DELETED" : "SESSION REVOKED");
        }
        if (s_action_status != NULL) {
            lv_label_set_text(s_action_status,
                s_delete_confirmation
                    ? "The account and all its sessions were removed."
                    : "The selected browser session has been revoked.");
        }
        if (s_revoke_button != NULL) lv_obj_set_hidden(s_revoke_button, true);
        if (s_delete_button != NULL) lv_obj_set_hidden(s_delete_button, true);
        if (s_cancel_label != NULL) lv_label_set_text(s_cancel_label, "CLOSE");
        if (s_cancel_button != NULL) lv_obj_remove_state(s_cancel_button, LV_STATE_DISABLED);
    } else {
        if (s_action_status != NULL) {
            lv_label_set_text(s_action_status,
                result.result == ESP_ERR_NOT_FOUND
                    ? "Session or account was not found. Refresh the list."
                    : result.result == ESP_ERR_INVALID_STATE
                        ? "Privileged accounts cannot be deleted from this screen."
                        : "Action failed. Check NVS and server status.");
        }
        if (s_cancel_label != NULL) lv_label_set_text(s_cancel_label, "CLOSE");
        if (s_cancel_button != NULL) lv_obj_remove_state(s_cancel_button, LV_STATE_DISABLED);
    }
}

static void open_action_dialog(const logged_user_action_context_t *context)
{
    if (context == NULL || context->session_id == 0U) return;
    close_action_dialog();

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) return;
    lv_obj_t *top = lv_display_get_layer_top(display);
    if (top == NULL) return;

    s_selected_session_id = context->session_id;
    s_selected_administrator = context->administrator;
    s_delete_confirmation = false;

    s_action_overlay = lv_obj_create(top);
    if (s_action_overlay == NULL) return;
    lv_obj_set_size(s_action_overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(s_action_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_action_overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_action_overlay, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_action_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_action_overlay, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_action_overlay, false);

    s_action_dialog = lv_obj_create(s_action_overlay);
    lv_obj_set_size(s_action_dialog, 280, 178);
    lv_obj_center(s_action_dialog);
    lv_obj_set_style_bg_color(s_action_dialog,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_action_dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_action_dialog,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_action_dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_action_dialog, 9, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_action_dialog, 8, LV_PART_MAIN);
    lv_obj_set_scrollable(s_action_dialog, false);

    s_action_title = lv_label_create(s_action_dialog);
    lv_label_set_text(s_action_title, "MANAGE WEB SESSION");
    lv_obj_set_width(s_action_title, 260);
    lv_obj_set_style_text_font(s_action_title, UI_FONT_SEMIBOLD(14), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_action_title,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_action_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_action_target = lv_label_create(s_action_dialog);
    ui_language_mark_dynamic_label(s_action_target);
    lv_obj_set_width(s_action_target, 260);
    lv_label_set_long_mode(s_action_target, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_action_target, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_action_target,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    char target[88];
    (void)snprintf(target, sizeof(target), "%s | %s",
                   context->username[0] != '\0' ? context->username : "Unknown",
                   context->browser[0] != '\0' ? context->browser : "Browser");
    lv_label_set_text(s_action_target, target);
    lv_obj_align(s_action_target, LV_ALIGN_TOP_LEFT, 0, 23);

    s_revoke_button = create_dialog_button(
        s_action_dialog, LV_SYMBOL_POWER " REVOKE SESSION",
        244, 28, action_revoke_event_cb, &s_revoke_label, 0U);
    lv_obj_align(s_revoke_button, LV_ALIGN_TOP_MID, 0, 48);

    s_delete_button = create_dialog_button(
        s_action_dialog, LV_SYMBOL_TRASH " DELETE USER",
        244, 28, action_delete_event_cb, &s_delete_label, 0U);
    lv_obj_align(s_delete_button, LV_ALIGN_TOP_MID, 0, 81);

    s_action_status = lv_label_create(s_action_dialog);
    lv_obj_set_width(s_action_status, 260);
    lv_label_set_long_mode(s_action_status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_action_status, UI_FONT_SEMIBOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_action_status,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_label_set_text(s_action_status,
        context->administrator
            ? "Owner/Admin accounts cannot be deleted from this screen."
            : "Delete account also revokes every active session.");
    lv_obj_align(s_action_status, LV_ALIGN_BOTTOM_LEFT, 0, -25);

    s_cancel_button = create_dialog_button(
        s_action_dialog, "CANCEL", 96, 22,
        action_cancel_event_cb, &s_cancel_label, UI_COLOR_RED);
    lv_obj_align(s_cancel_button, LV_ALIGN_BOTTOM_MID, 0, 0);

    if (context->administrator) {
        lv_obj_add_state(s_delete_button, LV_STATE_DISABLED);
    }
}

static void open_visitor_nudge_dialog(const logged_user_action_context_t *context)
{
    if (context == NULL || context->visitor_id == 0U) return;
    close_action_dialog();

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) return;
    lv_obj_t *top = lv_display_get_layer_top(display);
    if (top == NULL) return;

    s_selected_visitor_id = context->visitor_id;
    s_action_overlay = lv_obj_create(top);
    if (s_action_overlay == NULL) return;
    lv_obj_set_size(s_action_overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(s_action_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_action_overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_action_overlay, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_action_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_action_overlay, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_action_overlay, false);

    s_action_dialog = lv_obj_create(s_action_overlay);
    lv_obj_set_size(s_action_dialog, 280, 166);
    lv_obj_center(s_action_dialog);
    lv_obj_set_style_bg_color(s_action_dialog,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_action_dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_action_dialog,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_action_dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_action_dialog, 9, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_action_dialog, 8, LV_PART_MAIN);
    lv_obj_set_scrollable(s_action_dialog, false);

    s_action_title = lv_label_create(s_action_dialog);
    lv_label_set_text(s_action_title, "NUDGE VISITOR");
    lv_obj_set_width(s_action_title, 260);
    lv_obj_set_style_text_font(s_action_title, UI_FONT_SEMIBOLD(14), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_action_title,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_action_title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_action_target = lv_label_create(s_action_dialog);
    ui_language_mark_dynamic_label(s_action_target);
    lv_obj_set_width(s_action_target, 260);
    lv_label_set_long_mode(s_action_target, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_action_target, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_action_target,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    char target[88];
    (void)snprintf(target, sizeof(target), "%s | %s",
                   context->ip_address[0] != '\0' ? context->ip_address : "Unknown IP",
                   context->browser[0] != '\0' ? context->browser : "Browser");
    lv_label_set_text(s_action_target, target);
    lv_obj_align(s_action_target, LV_ALIGN_TOP_LEFT, 0, 23);

    s_revoke_button = create_dialog_button(
        s_action_dialog, "NOTIFY", 244, 48,
        action_nudge_visitor_event_cb, &s_revoke_label, 0U);
    lv_obj_align(s_revoke_button, LV_ALIGN_TOP_MID, 0, 48);
    lv_obj_set_style_bg_color(s_revoke_button,
                              ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);

    s_action_status = lv_label_create(s_action_dialog);
    lv_obj_set_width(s_action_status, 260);
    lv_label_set_long_mode(s_action_status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_action_status, UI_FONT_SEMIBOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_action_status,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_label_set_text(s_action_status,
                      "Send a sound cue to the visitor's login page.");
    lv_obj_align(s_action_status, LV_ALIGN_BOTTOM_LEFT, 0, -25);

    s_cancel_button = create_dialog_button(
        s_action_dialog, "CANCEL", 96, 22,
        action_cancel_event_cb, &s_cancel_label, UI_COLOR_RED);
    lv_obj_align(s_cancel_button, LV_ALIGN_BOTTOM_MID, 0, 0);
}

static void user_action_button_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const logged_user_action_context_t *context =
        (const logged_user_action_context_t *)lv_event_get_user_data(event);
    if (context != NULL && context->visitor_id != 0U && context->session_id == 0U) {
        open_visitor_nudge_dialog(context);
    } else {
        open_action_dialog(context);
    }
}

static void add_user_row(const lvgl_master_user_entry_t *user)
{
    if (user == NULL || s_users_container == NULL) return;

    lv_obj_t *row = lv_obj_create(s_users_container);
    lv_obj_set_size(row, lv_pct(100), 43);
    lv_obj_set_style_bg_color(row, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 4, LV_PART_MAIN);
    lv_obj_set_scrollable(row, false);

    lv_obj_t *status = lv_label_create(row);
    lv_label_set_text(status, user->active ? LV_SYMBOL_OK : LV_SYMBOL_MINUS);
    lv_obj_set_style_text_font(status, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(status,
        user->active ? ui_theme_get_color(UI_THEME_COLOR_GREEN)
                     : lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(status, LV_ALIGN_LEFT_MID, 0, 0);

    const bool has_action =
        ((user->authenticated && user->session_id != 0U) ||
         (!user->authenticated && user->active && user->visitor_id != 0U)) &&
        s_action_context_count < WEB_SERVER_CLIENT_LIMIT;
    const lv_coord_t text_width = lv_pct(has_action ? 78 : 92);

    char title[64];
    const char *role_label = "MEMBER";
    if (user->role != NULL && strcmp(user->role, "owner") == 0) {
        role_label = "OWNER";
    } else if (user->role != NULL && strcmp(user->role, "co-owner") == 0) {
        role_label = "CO-OWNER";
    } else if (user->role != NULL && strcmp(user->role, "admin") == 0) {
        role_label = "ADMIN";
    }
    (void)snprintf(title, sizeof(title), "%s  [%s]",
        user->authenticated
            ? (user->username != NULL ? user->username : "User")
            : "Visitor",
        user->authenticated ? role_label : "GUEST");
    lv_obj_t *name = lv_label_create(row);
    ui_language_mark_dynamic_label(name);
    lv_label_set_text(name, title);
    lv_obj_set_width(name, text_width);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(name, UI_FONT_REGULAR(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(name,
        user->authenticated ? ui_theme_get_color(UI_THEME_COLOR_GREEN)
                             : lv_color_hex(UI_COLOR_TEXT),
        LV_PART_MAIN);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 17, -1);

    char details[96];
    (void)snprintf(details, sizeof(details), "%s | %s | %lus | %lu req",
        user->ip_address != NULL ? user->ip_address : "Unknown IP",
        user->browser != NULL ? user->browser : "Unknown",
        (unsigned long)user->last_seen_seconds,
        (unsigned long)user->request_count);
    lv_obj_t *meta = lv_label_create(row);
    ui_language_mark_dynamic_label(meta);
    lv_label_set_text(meta, details);
    lv_obj_set_width(meta, text_width);
    lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(meta, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(meta, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(meta, LV_ALIGN_BOTTOM_LEFT, 17, 1);

    if (has_action) {
        logged_user_action_context_t *context =
            &s_action_contexts[s_action_context_count++];
        memset(context, 0, sizeof(*context));
        context->session_id = user->session_id;
        context->visitor_id = user->visitor_id;
        context->administrator = user->administrator;
        (void)strlcpy(context->username,
                      user->username != NULL ? user->username : "",
                      sizeof(context->username));
        (void)strlcpy(context->browser,
                      user->browser != NULL ? user->browser : "",
                      sizeof(context->browser));
        (void)strlcpy(context->ip_address,
                      user->ip_address != NULL ? user->ip_address : "",
                      sizeof(context->ip_address));

        lv_obj_t *edit = ui_button_create_cancelable(row);
        lv_obj_set_size(edit, 28, 28);
        lv_obj_align(edit, LV_ALIGN_RIGHT_MID, -2, 0);
        lv_obj_set_style_bg_color(edit, ui_theme_get_color(UI_THEME_COLOR_PANEL),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(edit, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(edit, ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                      LV_PART_MAIN);
        lv_obj_set_style_border_width(edit, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(edit, 5, LV_PART_MAIN);
        lv_obj_set_style_pad_all(edit, 0, LV_PART_MAIN);
        lv_obj_add_event_cb(edit, user_action_button_event_cb,
                            LV_EVENT_CLICKED, context);

        lv_obj_t *edit_icon = lv_label_create(edit);
        lv_obj_set_clickable(edit_icon, false);
        lv_label_set_text(edit_icon,
                          user->authenticated ? LV_SYMBOL_EDIT : LV_SYMBOL_BELL);
        lv_obj_set_style_text_font(edit_icon, UI_FONT_REGULAR(14), LV_PART_MAIN);
        lv_obj_set_style_text_color(edit_icon,
                                    ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
        lv_obj_center(edit_icon);
    }
}

lv_obj_t *logged_users_screen_create(lv_obj_t *parent)
{
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) return NULL;

    s_account_status_dot = ui_page_add_header(
        page, "Web Clients", "Visitors and authenticated sessions",
        UI_DEVICE_SOURCE_NONE);

    s_account_label = lv_label_create(page);
    lv_label_set_text(s_account_label,
                      ui_language_translate_label_text(s_account_label,
                                                       "OWNER ACCOUNT: CHECKING"));
    lv_obj_set_style_text_font(s_account_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_account_label,
                                lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    s_summary_label = lv_label_create(page);
    ui_language_mark_dynamic_label(s_summary_label);
    lv_label_set_text(s_summary_label, "Waiting for HTTP client activity...");
    lv_obj_set_style_text_font(s_summary_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_summary_label,
                                lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    s_users_container = lv_obj_create(page);
    lv_obj_set_size(s_users_container, lv_pct(100), lv_pct(55));
    lv_obj_set_style_bg_opa(s_users_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_users_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_users_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_users_container, 4, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_users_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(s_users_container, true);
    lv_obj_set_scrollbar_mode(s_users_container, LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *empty = lv_label_create(s_users_container);
    lv_label_set_text(empty, "No web clients observed yet.");
    lv_obj_set_style_text_font(empty, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    if (s_action_result_timer == NULL) {
        s_action_result_timer = lv_timer_create(action_result_timer_cb, 100U, NULL);
    }
    return page;
}

void logged_users_screen_set_account_status(bool available, bool configured)
{
    if (s_account_status_dot != NULL) {
        ui_page_set_header_status_dot(
            s_account_status_dot,
            !available ? UI_DEVICE_STATUS_MUTED
                       : (configured ? UI_DEVICE_STATUS_GREEN
                                     : UI_DEVICE_STATUS_RED));
    }
    if (s_account_label == NULL) return;

    if (!available) {
        lv_label_set_text(s_account_label,
                          ui_language_translate_label_text(s_account_label,
                                                           "OWNER ACCOUNT: STATUS UNAVAILABLE"));
        lv_obj_set_style_text_color(s_account_label,
                                    lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    } else if (configured) {
        lv_label_set_text(s_account_label,
                          ui_language_translate_label_text(s_account_label,
                                                           "OWNER ACCOUNT: CONFIGURED"));
        lv_obj_set_style_text_color(s_account_label,
                                    ui_theme_get_color(UI_THEME_COLOR_GREEN), LV_PART_MAIN);
    } else {
        lv_label_set_text(s_account_label,
                          ui_language_translate_label_text(s_account_label,
                                                           "OWNER ACCOUNT: SETUP REQUIRED"));
        lv_obj_set_style_text_color(s_account_label,
                                    lv_color_hex(UI_COLOR_ORANGE), LV_PART_MAIN);
    }
}

void logged_users_screen_set_users(const lvgl_master_user_entry_t *users, size_t count)
{
    if (s_users_container == NULL) return;
    clear_user_rows();

    size_t authenticated = 0U;
    size_t active = 0U;
    for (size_t i = 0U; users != NULL && i < count; ++i) {
        if (users[i].authenticated) authenticated++;
        if (users[i].active) active++;
    }

    char summary[96];
    if (ui_language_get() == UI_LANGUAGE_INDONESIAN) {
        (void)snprintf(summary, sizeof(summary), "%u klien | %u aktif | %u masuk",
            (unsigned)count, (unsigned)active, (unsigned)authenticated);
    } else {
        (void)snprintf(summary, sizeof(summary), "%u clients | %u active | %u logged in",
            (unsigned)count, (unsigned)active, (unsigned)authenticated);
    }
    if (s_summary_label != NULL) lv_label_set_text(s_summary_label, summary);

    if (users == NULL || count == 0U) {
        lv_obj_t *empty = lv_label_create(s_users_container);
        lv_label_set_text(empty, "No web clients observed yet.");
        lv_obj_set_style_text_font(empty, UI_FONT_REGULAR(10), LV_PART_MAIN);
        lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
        return;
    }

    const size_t visible_count = count > WEB_SERVER_CLIENT_LIMIT
        ? WEB_SERVER_CLIENT_LIMIT : count;
    for (size_t i = 0U; i < visible_count; ++i) {
        add_user_row(&users[i]);
    }
}
