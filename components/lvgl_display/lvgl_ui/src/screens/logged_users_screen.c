#include "screens/logged_users_screen.h"
#include "widgets/ui_components.h"
#include <stdio.h>

static lv_obj_t *s_users_container;
static lv_obj_t *s_account_label;
static lv_obj_t *s_summary_label;

static void clear_user_rows(void)
{
    if (s_users_container == NULL) return;
    lv_obj_t *child = lv_obj_get_child(s_users_container, 0);
    while (child != NULL) {
        lv_obj_delete(child);
        child = lv_obj_get_child(s_users_container, 0);
    }
}

static void add_user_row(const lvgl_master_user_entry_t *user)
{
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
    lv_obj_set_style_text_font(status, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(status, lv_color_hex(user->active ? UI_COLOR_GREEN : UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(status, LV_ALIGN_LEFT_MID, 0, 0);

    char title[64];
    (void)snprintf(title, sizeof(title), "%s  %s",
        user->authenticated ? (user->username ? user->username : "Admin") : "Visitor",
        user->authenticated ? "[LOGIN]" : "[GUEST]");
    lv_obj_t *name = lv_label_create(row);
    lv_label_set_text(name, title);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(name, lv_color_hex(user->authenticated ? UI_COLOR_GREEN : UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 17, -1);

    char details[96];
    (void)snprintf(details, sizeof(details), "%s | %s | %lus | %lu req",
        user->ip_address ? user->ip_address : "Unknown IP",
        user->browser ? user->browser : "Unknown",
        (unsigned long)user->last_seen_seconds,
        (unsigned long)user->request_count);
    lv_obj_t *meta = lv_label_create(row);
    lv_label_set_text(meta, details);
    lv_obj_set_style_text_font(meta, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(meta, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(meta, LV_ALIGN_BOTTOM_LEFT, 17, 1);
}

lv_obj_t *logged_users_screen_create(lv_obj_t *parent)
{
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) return NULL;

    ui_page_add_header(page, "Web Clients", "Visitors and authenticated sessions", UI_DEVICE_SOURCE_NONE);

    s_account_label = lv_label_create(page);
    lv_label_set_text(s_account_label, "ADMIN ACCOUNT: CHECKING");
    lv_obj_set_style_text_font(s_account_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_account_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    s_summary_label = lv_label_create(page);
    lv_label_set_text(s_summary_label, "Waiting for HTTP client activity...");
    lv_obj_set_style_text_font(s_summary_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_summary_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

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
    lv_obj_set_style_text_font(empty, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    return page;
}

void logged_users_screen_set_account_status(bool available, bool configured)
{
    if (s_account_label == NULL) return;

    if (!available) {
        lv_label_set_text(s_account_label, "ADMIN ACCOUNT: STATUS UNAVAILABLE");
        lv_obj_set_style_text_color(s_account_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    } else if (configured) {
        lv_label_set_text(s_account_label, "ADMIN ACCOUNT: CONFIGURED");
        lv_obj_set_style_text_color(s_account_label, lv_color_hex(UI_COLOR_GREEN), LV_PART_MAIN);
    } else {
        lv_label_set_text(s_account_label, "ADMIN ACCOUNT: SETUP REQUIRED");
        lv_obj_set_style_text_color(s_account_label, lv_color_hex(UI_COLOR_ORANGE), LV_PART_MAIN);
    }
}

void logged_users_screen_set_users(const lvgl_master_user_entry_t *users, size_t count)
{
    if (s_users_container == NULL) return;
    clear_user_rows();

    size_t authenticated = 0U, active = 0U;
    for (size_t i = 0; users != NULL && i < count; ++i) {
        if (users[i].authenticated) authenticated++;
        if (users[i].active) active++;
    }
    char summary[96];
    (void)snprintf(summary, sizeof(summary), "%u clients | %u active | %u logged in",
        (unsigned)count, (unsigned)active, (unsigned)authenticated);
    if (s_summary_label != NULL) lv_label_set_text(s_summary_label, summary);

    if (users == NULL || count == 0U) {
        lv_obj_t *empty = lv_label_create(s_users_container);
        lv_label_set_text(empty, "No web clients observed yet.");
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
        return;
    }
    for (size_t i = 0; i < count; ++i) add_user_row(&users[i]);
}
