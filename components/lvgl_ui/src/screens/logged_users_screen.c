#include "screens/logged_users_screen.h"
#include "widgets/ui_components.h"

#include <stdio.h>

static lv_obj_t *s_users_container;

static void clear_user_rows(void)
{
    if (s_users_container == NULL) {
        return;
    }

    lv_obj_t *child = lv_obj_get_child(s_users_container, 0);
    while (child != NULL) {
        lv_obj_delete(child);
        child = lv_obj_get_child(s_users_container, 0);
    }
}

static void add_user_row(const lvgl_master_user_entry_t *user)
{
    lv_obj_t *row = lv_obj_create(s_users_container);
    lv_obj_set_size(row, lv_pct(100), 38);
    lv_obj_set_style_bg_color(row, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(row, false);

    lv_obj_t *status = lv_label_create(row);
    lv_label_set_text(status, user->active ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_font(status, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(status,
                                lv_color_hex(user->active ? UI_COLOR_GREEN : UI_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_align(status, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *name = lv_label_create(row);
    lv_label_set_text(name, user->username != NULL ? user->username : "Unknown user");
    lv_obj_set_style_text_font(name, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(name, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 20, 0);

    char details[64];
    (void)snprintf(details, sizeof(details), "%s%s%s",
                   user->role != NULL ? user->role : "User",
                   user->since_text != NULL ? "  |  " : "",
                   user->since_text != NULL ? user->since_text : "");
    lv_obj_t *meta = lv_label_create(row);
    lv_label_set_text(meta, details);
    lv_obj_set_style_text_font(meta, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(meta, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(meta, LV_ALIGN_BOTTOM_LEFT, 20, 0);
}

lv_obj_t *logged_users_screen_create(lv_obj_t *parent)
{
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) {
        return NULL;
    }

    /* Wi-Fi login/session monitoring is not integrated yet: keep RED. */
    ui_page_add_header(page, "Logged In Users", "Active accounts and session information", UI_DEVICE_SOURCE_NONE);

    s_users_container = lv_obj_create(page);
    lv_obj_set_size(s_users_container, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(s_users_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_users_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_users_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_users_container, 5, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_users_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(s_users_container, false);

    lv_obj_t *empty = lv_label_create(s_users_container);
    lv_label_set_text(empty, "No authenticated sessions are registered.");
    lv_obj_set_style_text_font(empty, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    return page;
}

void logged_users_screen_set_users(const lvgl_master_user_entry_t *users, size_t count)
{
    if (s_users_container == NULL) {
        return;
    }

    clear_user_rows();
    if (users == NULL || count == 0U) {
        lv_obj_t *empty = lv_label_create(s_users_container);
        lv_label_set_text(empty, "No authenticated sessions are registered.");
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        add_user_row(&users[i]);
    }
}
