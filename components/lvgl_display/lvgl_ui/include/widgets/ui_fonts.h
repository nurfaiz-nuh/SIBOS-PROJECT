#pragma once

#include "custom_fonts.h"

/* Shared Inter typography for every LVGL UI screen and widget. */
#define UI_FONT_REGULAR(size_px)  custom_font_get((size_px), CUSTOM_FONT_WEIGHT_REGULAR)
#define UI_FONT_MEDIUM(size_px)   custom_font_get((size_px), CUSTOM_FONT_WEIGHT_MEDIUM)
#define UI_FONT_SEMIBOLD(size_px) custom_font_get((size_px), CUSTOM_FONT_WEIGHT_SEMIBOLD)
#define UI_FONT_BOLD(size_px)     custom_font_get((size_px), CUSTOM_FONT_WEIGHT_BOLD)
