#include "widgets/chart_gradient.h"

/*
 * LVGL 9 area gradient, following lv_example_chart_area_gradient:
 * each line segment gets a gradient triangle and rectangle beneath it.
 * Segments containing LV_CHART_POINT_NONE are skipped, preserving gaps.
 */
static void add_faded_area(lv_event_t *event)
{
    lv_draw_task_t *task = lv_event_get_draw_task(event);
    if (task == NULL) return;

    lv_draw_dsc_base_t *base =
        (lv_draw_dsc_base_t *)lv_draw_task_get_draw_dsc(task);
    if (base == NULL || base->layer == NULL) return;

    lv_obj_t *chart = lv_event_get_target_obj(event);
    lv_draw_line_dsc_t *line = lv_draw_task_get_line_dsc(task);
    if (chart == NULL || line == NULL || line->points == NULL ||
        line->point_cnt < 2) return;

    const lv_chart_series_t *series = lv_chart_get_series_next(chart, NULL);
    if (series == NULL) return;

    const lv_color_t color = lv_chart_get_series_color(chart, series);
    lv_area_t chart_area;
    lv_obj_get_coords(chart, &chart_area);

    const int32_t chart_height = lv_obj_get_height(chart);
    if (chart_height <= 0) return;

    lv_draw_triangle_dsc_t triangle;
    lv_draw_triangle_dsc_init(&triangle);
    triangle.grad.dir = LV_GRAD_DIR_VER;

    for (int32_t i = 0; i < line->point_cnt - 1; ++i) {
        const lv_point_precise_t p1 = line->points[i];
        const lv_point_precise_t p2 = line->points[i + 1];

        if (p1.x == LV_DRAW_LINE_POINT_NONE ||
            p1.y == LV_DRAW_LINE_POINT_NONE ||
            p2.x == LV_DRAW_LINE_POINT_NONE ||
            p2.y == LV_DRAW_LINE_POINT_NONE) continue;

        const int32_t x1 = (int32_t)p1.x;
        const int32_t x2 = (int32_t)p2.x - 1;
        const int32_t top_y = (int32_t)LV_MIN(p1.y, p2.y);
        const int32_t bottom_y = (int32_t)LV_MAX(p1.y, p2.y);
        if (x2 < x1 || bottom_y > chart_area.y2) continue;

        int32_t top_fraction =
            (top_y - chart_area.y1) * 255 / chart_height;
        int32_t bottom_fraction =
            (bottom_y - chart_area.y1) * 255 / chart_height;
        if (top_fraction < 0) top_fraction = 0;
        if (top_fraction > 255) top_fraction = 255;
        if (bottom_fraction < 0) bottom_fraction = 0;
        if (bottom_fraction > 255) bottom_fraction = 255;

        triangle.p[0] = p1;
        triangle.p[1] = p2;
        triangle.p[2].x = p1.y < p2.y ? p1.x : p2.x;
        triangle.p[2].y = bottom_y;
        triangle.grad.stops[0].color = color;
        triangle.grad.stops[0].frac = 0;
        triangle.grad.stops[0].opa = (lv_opa_t)(255 - top_fraction);
        triangle.grad.stops[1].color = color;
        triangle.grad.stops[1].frac = 255;
        triangle.grad.stops[1].opa = (lv_opa_t)(255 - bottom_fraction);
        lv_draw_triangle(base->layer, &triangle);

        lv_draw_rect_dsc_t rect;
        lv_draw_rect_dsc_init(&rect);
        rect.bg_grad.dir = LV_GRAD_DIR_VER;
        rect.bg_grad.stops[0].color = color;
        rect.bg_grad.stops[0].frac = 0;
        rect.bg_grad.stops[0].opa = (lv_opa_t)(255 - bottom_fraction);
        rect.bg_grad.stops[1].color = color;
        rect.bg_grad.stops[1].frac = 255;
        rect.bg_grad.stops[1].opa = LV_OPA_TRANSP;

        const lv_area_t fill = {
            .x1 = x1,
            .x2 = x2,
            .y1 = bottom_y,
            .y2 = chart_area.y2,
        };
        if (fill.y1 <= fill.y2) {
            lv_draw_rect(base->layer, &rect, &fill);
        }
    }
}

static void chart_draw_event_cb(lv_event_t *event)
{
    lv_draw_task_t *task = lv_event_get_draw_task(event);
    if (task == NULL) return;

    lv_draw_dsc_base_t *base =
        (lv_draw_dsc_base_t *)lv_draw_task_get_draw_dsc(task);
    if (base == NULL || base->part != LV_PART_ITEMS) return;

    if (lv_draw_task_get_type(task) == LV_DRAW_TASK_TYPE_LINE) {
        add_faded_area(event);
    }
}

void ui_chart_gradient_enable(lv_obj_t *chart)
{
    if (chart == NULL) return;
    lv_obj_add_event_cb(chart, chart_draw_event_cb,
                        LV_EVENT_DRAW_TASK_ADDED, NULL);
    lv_obj_set_send_draw_task_events(chart, true);
}
