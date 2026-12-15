#include "widgets/status_bar.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_components.h"
#include "widgets/ui_language.h"
#include "widgets/ui_theme.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"

#define STATUS_BAR_HEIGHT       25
#define STATUS_BAR_WIFI_AP_BLUE  0x60A5FA
#define PULL_TAB_WIDTH          72
#define PULL_TAB_HEIGHT         STATUS_BAR_HEIGHT
#define PULL_TAB_BOTTOM_CLEARANCE 3

static lv_obj_t *s_bar;
static lv_obj_t *s_pull_tab;
static lv_obj_t *s_datetime_label;
static lv_obj_t *s_wifi_label;
static lv_obj_t *s_wifi_icon_label;
static lv_obj_t *s_temperature_label;
static lv_obj_t *s_pull_tab_canvas;
static lv_obj_t *s_pull_tab_outline;
static lv_obj_t *s_pull_tab_gear;

static bool s_wifi_connected;
static bool s_wifi_connecting;
static bool s_wifi_ap_mode;

static bool s_datetime_override_active;
static char s_datetime_time_override[16] = "--:--";
static char s_datetime_date_override[20] = "-- ---";
static char s_datetime_fallback_time[16] = "--:--";
static char s_datetime_fallback_date[20] = "-- ---";

static bool s_temperature_override_active;
static bool s_temperature_override_valid;
static float s_temperature_override_c;
static bool s_temperature_display_valid;

static EXT_RAM_BSS_ATTR uint8_t s_pull_tab_mask[LV_CANVAS_BUF_SIZE(PULL_TAB_WIDTH,
                                                   PULL_TAB_HEIGHT, 8, 1)];
static EXT_RAM_BSS_ATTR uint8_t s_pull_tab_border_mask[LV_CANVAS_BUF_SIZE(PULL_TAB_WIDTH,
                                                          PULL_TAB_HEIGHT, 8, 1)];

static void status_bar_set_text_color_if_changed(lv_obj_t *label,
                                                  lv_color_t color)
{
    if (label == NULL) {
        return;
    }

    const lv_color_t current = lv_obj_get_style_text_color(label, LV_PART_MAIN);
    if (!lv_color_eq(current, color)) {
        lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    }
}

static void status_bar_apply_wifi_mode(bool connected, bool connecting, bool ap_mode);

static void status_bar_refresh_temperature_color(void)
{
    const ui_theme_color_t palette_color = s_temperature_display_valid
        ? UI_THEME_COLOR_TEXT
        : UI_THEME_COLOR_MUTED;
    status_bar_set_text_color_if_changed(
        s_temperature_label, ui_theme_get_color(palette_color));
}

static void status_bar_set_label_text_if_changed(lv_obj_t *label,
                                                 const char *text)
{
    if (label == NULL) {
        return;
    }

    const char *current = lv_label_get_text(label);
    const char *next = text != NULL ? text : "";
    if (current == NULL || strcmp(current, next) != 0) {
        lv_label_set_text(label, next);
    }
}

static void configure_status_group(lv_obj_t *group, int32_t width)
{
    lv_obj_set_size(group, width, STATUS_BAR_HEIGHT);
    lv_obj_set_style_bg_opa(group, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(group, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(group, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(group, 3, LV_PART_MAIN);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(group,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(group, false);
}

static float pull_bezier_coordinate(float p0, float p1, float p2, float p3, float t)
{
    const float u = 1.0f - t;
    return (u * u * u * p0) +
           (3.0f * u * u * t * p1) +
           (3.0f * u * t * t * p2) +
           (t * t * t * p3);
}

static float pull_bezier_y_at_x(float x,
                                float x0, float y0,
                                float x1, float y1,
                                float x2, float y2,
                                float x3, float y3)
{
    float low = 0.0f;
    float high = 1.0f;

    for (int i = 0; i < 16; ++i) {
        const float t = (low + high) * 0.5f;
        if (pull_bezier_coordinate(x0, x1, x2, x3, t) < x) {
            low = t;
        } else {
            high = t;
        }
    }

    return pull_bezier_coordinate(y0, y1, y2, y3, (low + high) * 0.5f);
}

/* Original 220 x 34 cubic profile, scaled into the 72 x 25 status-bar slot. */
static float pull_tab_lower_edge_raw(float x)
{
    if (x < 55.0f || x > 165.0f) {
        return 4.0f;
    }
    if (x < 64.0f) {
        return pull_bezier_y_at_x(x, 55.0f, 4.0f, 55.0f, 4.0f,
                                  60.0f, 4.0f, 64.0f, 12.0f);
    }
    if (x < 84.0f) {
        return pull_bezier_y_at_x(x, 64.0f, 12.0f, 69.0f, 22.0f,
                                  74.0f, 30.0f, 84.0f, 30.0f);
    }
    if (x <= 136.0f) {
        return 30.0f;
    }
    if (x < 156.0f) {
        return pull_bezier_y_at_x(x, 136.0f, 30.0f, 146.0f, 30.0f,
                                  151.0f, 22.0f, 156.0f, 12.0f);
    }
    return pull_bezier_y_at_x(x, 156.0f, 12.0f, 160.0f, 4.0f,
                              165.0f, 4.0f, 165.0f, 4.0f);
}

/* Keep a small gap below the curve while retaining the top edge at y=0. */
static float pull_tab_lower_edge(float x)
{
    const float profile_height =
        (float)(PULL_TAB_HEIGHT - UI_BORDER_WIDTH - PULL_TAB_BOTTOM_CLEARANCE) *
        (34.0f / (float)PULL_TAB_HEIGHT);
    return (pull_tab_lower_edge_raw(x) - 4.0f) * (profile_height / 26.0f);
}

static bool pull_tab_source_inside(float x, float y)
{
    const float lower_edge = pull_tab_lower_edge(x);
    const float top_stroke_height = (34.0f / (float)PULL_TAB_HEIGHT) * (float)UI_BORDER_WIDTH;
    const bool top_stroke = y >= 0.0f && y <= top_stroke_height;
    const bool bump_fill = x >= 54.0f && x <= 166.0f &&
                           y >= 0.0f && y <= lower_edge + 1.0f;
    return top_stroke || bump_fill;
}

static void draw_pull_tab_border_mask(lv_obj_t *canvas)
{
    if (canvas == NULL) {
        return;
    }

    /* Mark the inner edge pixels of the existing silhouette. Sampling one
     * display pixel in each direction keeps the outline close to 1px while
     * following the custom Bezier profile rather than a circular/rectangular
     * approximation. */
    const float border_offset_x =
        (float)UI_BORDER_WIDTH * (220.0f / (float)PULL_TAB_WIDTH);
    const float border_offset_y =
        (float)UI_BORDER_WIDTH * (34.0f / (float)PULL_TAB_HEIGHT);

    for (int32_t y = 0; y < PULL_TAB_HEIGHT; ++y) {
        for (int32_t x = 0; x < PULL_TAB_WIDTH; ++x) {
            unsigned covered = 0;
            for (int sy = 0; sy < 4; ++sy) {
                const float sample_y = (float)y + ((float)sy + 0.5f) * 0.25f;
                const float source_y = sample_y * (34.0f / (float)PULL_TAB_HEIGHT);
                for (int sx = 0; sx < 4; ++sx) {
                    const float sample_x = (float)x + ((float)sx + 0.5f) * 0.25f;
                    const float source_x = sample_x * (220.0f / (float)PULL_TAB_WIDTH);
                    const bool inside = pull_tab_source_inside(source_x, source_y);
                    const bool edge = inside &&
                        (!pull_tab_source_inside(source_x - border_offset_x, source_y) ||
                         !pull_tab_source_inside(source_x + border_offset_x, source_y) ||
                         !pull_tab_source_inside(source_x, source_y - border_offset_y) ||
                         !pull_tab_source_inside(source_x, source_y + border_offset_y));
                    if (edge) {
                        ++covered;
                    }
                }
            }
            if (covered != 0) {
                const lv_opa_t opacity = (lv_opa_t)((covered * 255U + 8U) / 16U);
                lv_canvas_set_px(canvas, x, y, lv_color_white(), opacity);
            }
        }
    }
}

static void draw_pull_tab_mask(lv_obj_t *canvas)
{
    if (canvas == NULL) {
        return;
    }

    for (int32_t y = 0; y < PULL_TAB_HEIGHT; ++y) {
        for (int32_t x = 0; x < PULL_TAB_WIDTH; ++x) {
            unsigned covered = 0;

            for (int sy = 0; sy < 4; ++sy) {
                const float sample_y = (float)y + ((float)sy + 0.5f) * 0.25f;
                const float source_y = sample_y * (34.0f / (float)PULL_TAB_HEIGHT);

                for (int sx = 0; sx < 4; ++sx) {
                    const float sample_x = (float)x + ((float)sx + 0.5f) * 0.25f;
                    const float source_x = sample_x * (220.0f / (float)PULL_TAB_WIDTH);
                    const float lower_edge = pull_tab_lower_edge(source_x);

                    const float top_stroke_height = (34.0f / (float)PULL_TAB_HEIGHT) * (float)UI_BORDER_WIDTH;
                    const bool top_stroke = source_y >= 0.0f &&
                                             source_y <= top_stroke_height;
                    const bool bump_fill = source_x >= 54.0f && source_x <= 166.0f &&
                                           source_y >= 0.0f && source_y <= lower_edge + 1.0f;
                    if (top_stroke || bump_fill) {
                        ++covered;
                    }
                }
            }

            if (covered != 0) {
                const lv_opa_t opacity = (lv_opa_t)((covered * 255U + 8U) / 16U);
                lv_canvas_set_px(canvas, x, y, lv_color_white(), opacity);
            }
        }
    }
}

static lv_obj_t *create_pull_tab(lv_obj_t *parent)
{
    lv_obj_t *button = ui_pull_action_button_create(parent);
    lv_obj_set_size(button, PULL_TAB_WIDTH, PULL_TAB_HEIGHT);
    lv_obj_align(button, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP,
                            LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 0,
                                  LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 0,
                                  LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(button, false);

    s_pull_tab_canvas = lv_canvas_create(button);
    lv_canvas_set_buffer(s_pull_tab_canvas, s_pull_tab_mask,
                         PULL_TAB_WIDTH, PULL_TAB_HEIGHT,
                         LV_COLOR_FORMAT_A8);
    lv_obj_set_size(s_pull_tab_canvas, PULL_TAB_WIDTH, PULL_TAB_HEIGHT);
    lv_obj_set_pos(s_pull_tab_canvas, 0, 0);
    lv_obj_set_style_bg_opa(s_pull_tab_canvas, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_pull_tab_canvas, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_pull_tab_canvas, 0, LV_PART_MAIN);
    lv_obj_set_style_image_recolor(s_pull_tab_canvas,
                                   ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(s_pull_tab_canvas, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_clickable(s_pull_tab_canvas, false);
    lv_obj_set_scrollable(s_pull_tab_canvas, false);
    draw_pull_tab_mask(s_pull_tab_canvas);

    /* Draw a theme-aware outline over the actual curved pull-tab silhouette. */
    s_pull_tab_outline = lv_canvas_create(button);
    lv_canvas_set_buffer(s_pull_tab_outline, s_pull_tab_border_mask,
                         PULL_TAB_WIDTH, PULL_TAB_HEIGHT,
                         LV_COLOR_FORMAT_A8);
    lv_obj_set_size(s_pull_tab_outline, PULL_TAB_WIDTH, PULL_TAB_HEIGHT);
    lv_obj_set_pos(s_pull_tab_outline, 0, 0);
    lv_obj_set_style_bg_opa(s_pull_tab_outline, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_pull_tab_outline, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_pull_tab_outline, 0, LV_PART_MAIN);
    lv_obj_set_style_image_recolor(s_pull_tab_outline,
                                   ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                   LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(s_pull_tab_outline, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_clickable(s_pull_tab_outline, false);
    lv_obj_set_scrollable(s_pull_tab_outline, false);
    draw_pull_tab_border_mask(s_pull_tab_outline);

    s_pull_tab_gear = lv_label_create(button);
    lv_label_set_text(s_pull_tab_gear, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_font(s_pull_tab_gear, UI_FONT_REGULAR(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_pull_tab_gear,
        ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_pull_tab_gear, LV_ALIGN_CENTER, 0, -2);

    return button;
}

void status_bar_create(lv_obj_t *parent)
{
    if (parent == NULL || s_bar != NULL) {
        return;
    }

    s_bar = lv_obj_create(parent);
    lv_obj_set_size(s_bar, lv_pct(100), STATUS_BAR_HEIGHT);
    lv_obj_set_pos(s_bar, 0, 0);
    lv_obj_set_style_bg_color(s_bar, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_bar, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_bar, false);

    /* Left: time and date. Keep the field narrow enough to leave the
     * center pull-tab and the right-side connectivity/temperature group clear. */
    s_datetime_label = lv_label_create(s_bar);
    ui_language_mark_dynamic_label(s_datetime_label);
    lv_label_set_text(s_datetime_label, "--:--  -- ---");
    lv_obj_set_width(s_datetime_label, 116);
    lv_obj_set_style_text_font(s_datetime_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_datetime_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_datetime_label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    lv_obj_align(s_datetime_label, LV_ALIGN_LEFT_MID, 4, 0);

    /* Center: compact, clickable SVG-like pull-tab. */
    s_pull_tab = create_pull_tab(s_bar);

    /* Right: mode label + LVGL Wi-Fi symbol + selected temperature. */
    lv_obj_t *wifi_group = lv_obj_create(s_bar);
    configure_status_group(wifi_group, 62);
    lv_obj_align(wifi_group, LV_ALIGN_RIGHT_MID, -53, 0);

    s_wifi_label = lv_label_create(wifi_group);
    ui_language_mark_dynamic_label(s_wifi_label);
    lv_label_set_text(s_wifi_label, "OFF");
    lv_obj_set_width(s_wifi_label, 34);
    lv_obj_set_style_text_font(s_wifi_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_wifi_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);

    s_wifi_icon_label = lv_label_create(wifi_group);
    lv_label_set_text(s_wifi_icon_label, LV_SYMBOL_WIFI);
    lv_obj_set_width(s_wifi_icon_label, 14);
    lv_obj_set_style_text_font(s_wifi_icon_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_icon_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_wifi_icon_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    s_temperature_label = lv_label_create(s_bar);
    ui_language_mark_dynamic_label(s_temperature_label);
    lv_label_set_text(s_temperature_label, "--.-°C");
    lv_obj_set_width(s_temperature_label, 45);
    lv_obj_set_style_text_font(s_temperature_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_temperature_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_temperature_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(s_temperature_label, LV_ALIGN_RIGHT_MID, -4, 0);
}

lv_obj_t *status_bar_get_root(void)
{
    return s_bar;
}

lv_obj_t *status_bar_get_pull_tab(void)
{
    return s_pull_tab;
}

void status_bar_set_theme(bool dark)
{
    (void)dark;

    /* This bar is hidden while the settings drawer is open, so the
     * visible-tree theme refresh deliberately skips it. Update it
     * explicitly without rebuilding or traversing the LVGL theme. */
    if (s_bar != NULL) {
        lv_obj_set_style_bg_color(s_bar,
            ui_theme_get_color(UI_THEME_COLOR_PANEL), LV_PART_MAIN);
    }
    if (s_datetime_label != NULL) {
        status_bar_set_text_color_if_changed(s_datetime_label,
            ui_theme_get_color(UI_THEME_COLOR_TEXT));
    }
    if (s_pull_tab_canvas != NULL) {
        lv_obj_set_style_image_recolor(s_pull_tab_canvas,
            ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    }
    if (s_pull_tab_outline != NULL) {
        lv_obj_set_style_image_recolor(s_pull_tab_outline,
            ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    }
    if (s_pull_tab_gear != NULL) {
        status_bar_set_text_color_if_changed(s_pull_tab_gear,
            ui_theme_get_color(UI_THEME_COLOR_TEXT));
    }

    /* Preserve the current STA/AP/connecting state and semantic colors. */
    status_bar_apply_wifi_mode(s_wifi_connected, s_wifi_connecting,
                               s_wifi_ap_mode);
    status_bar_refresh_temperature_color();
}

void status_bar_set_datetime(const char *time_text, const char *date_text)
{
    s_datetime_override_active = true;
    (void)snprintf(s_datetime_time_override, sizeof(s_datetime_time_override),
                   "%s", time_text != NULL ? time_text : "--:--");
    (void)snprintf(s_datetime_date_override, sizeof(s_datetime_date_override),
                   "%s", date_text != NULL ? date_text : "-- ---");

    if (s_datetime_label != NULL) {
        char datetime[48];
        (void)snprintf(datetime, sizeof(datetime), "%s  %s",
                       s_datetime_time_override, s_datetime_date_override);
        status_bar_set_label_text_if_changed(s_datetime_label, datetime);
    }
}

void status_bar_clear_datetime_override(void)
{
    s_datetime_override_active = false;

    if (s_datetime_label != NULL) {
        char datetime[48];
        (void)snprintf(datetime, sizeof(datetime), "%s  %s",
                       s_datetime_fallback_time, s_datetime_fallback_date);
        status_bar_set_label_text_if_changed(s_datetime_label, datetime);
    }
}

void status_bar_set_temperature(bool valid, float temperature_c)
{
    s_temperature_override_active = true;
    s_temperature_override_valid = valid;
    s_temperature_override_c = temperature_c;
    s_temperature_display_valid = valid;

    if (s_temperature_label != NULL) {
        char temperature[20];
        if (valid) {
            (void)snprintf(temperature, sizeof(temperature), "%.1f°C",
                           (double)temperature_c);
            status_bar_refresh_temperature_color();
        } else {
            (void)snprintf(temperature, sizeof(temperature), "--.-°C");
            status_bar_refresh_temperature_color();
        }
        status_bar_set_label_text_if_changed(s_temperature_label, temperature);
    }
}

static void status_bar_apply_wifi_mode(bool connected, bool connecting, bool ap_mode)
{
    if (s_wifi_label == NULL || s_wifi_icon_label == NULL) {
        return;
    }

    /* In AP+STA mode the recovery AP remains active while STA is online.
     * Show the usable STA connection first; AP is the fallback state. */
    const char *mode = connected ? "STA"
                      : ap_mode ? "AP"
                      : connecting ? "..."
                                   : "OFF";
    const lv_color_t text_color = connected
        ? ui_theme_get_color(UI_THEME_COLOR_BRIGHT_GREEN)
        : ap_mode ? lv_color_hex(STATUS_BAR_WIFI_AP_BLUE)
        : connecting ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                     : ui_theme_get_color(UI_THEME_COLOR_MUTED);

    status_bar_set_label_text_if_changed(s_wifi_label,
                                          ui_language_translate_text(mode));
    status_bar_set_text_color_if_changed(s_wifi_label, text_color);
    status_bar_set_text_color_if_changed(s_wifi_icon_label, text_color);
}

void status_bar_set_wifi_mode(bool connected, bool connecting, bool ap_active)
{
    s_wifi_connected = connected;
    s_wifi_connecting = connecting && !connected;
    s_wifi_ap_mode = ap_active;
    status_bar_apply_wifi_mode(s_wifi_connected, s_wifi_connecting, s_wifi_ap_mode);
}

void status_bar_set_wifi_state(bool connected, bool connecting)
{
    status_bar_set_wifi_mode(connected, connecting, false);
}

void status_bar_update(const lvgl_master_status_t *status)
{
    if (s_datetime_label == NULL || s_wifi_label == NULL ||
        s_wifi_icon_label == NULL || s_temperature_label == NULL) {
        return;
    }

    char datetime[48];
    char temperature[20];

    if (status != NULL && status->time_text != NULL) {
        (void)snprintf(s_datetime_fallback_time,
                       sizeof(s_datetime_fallback_time), "%s", status->time_text);
    }
    if (status != NULL && status->date_text != NULL) {
        (void)snprintf(s_datetime_fallback_date,
                       sizeof(s_datetime_fallback_date), "%s", status->date_text);
    }

    const char *time_text = s_datetime_override_active
                                 ? s_datetime_time_override
                                 : s_datetime_fallback_time;
    const char *date_text = s_datetime_override_active
                                 ? s_datetime_date_override
                                 : s_datetime_fallback_date;
    (void)snprintf(datetime, sizeof(datetime), "%s  %s", time_text, date_text);

    if (status != NULL) {
        s_wifi_ap_mode = status->wifi_ap_mode;
        s_wifi_connected = status->wifi_connected;
        if (s_wifi_connected) {
            s_wifi_connecting = false;
        }
    }

    const bool temperature_valid = s_temperature_override_active
                                       ? s_temperature_override_valid
                                       : (status != NULL && status->temperature_valid);
    const float temperature_c = s_temperature_override_active
                                    ? s_temperature_override_c
                                    : (status != NULL ? status->temperature_c : 0.0f);
    if (temperature_valid) {
        (void)snprintf(temperature, sizeof(temperature), "%.1f°C",
                       (double)temperature_c);
    } else {
        (void)snprintf(temperature, sizeof(temperature), "--.-°C");
    }

    status_bar_set_label_text_if_changed(s_datetime_label, datetime);
    status_bar_set_label_text_if_changed(s_temperature_label, temperature);

    s_temperature_display_valid = temperature_valid;
    status_bar_refresh_temperature_color();

    status_bar_apply_wifi_mode(s_wifi_connected, s_wifi_connecting, s_wifi_ap_mode);
}
