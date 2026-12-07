// The screen on LVGL, the RP2350 panel's look (ui_draw.h): in the main area on the left the page's 4
// button quadrants marked by a corner bracket with LED and label (press glow while held), the 128x64
// OLED in the middle, page dots above it, the status line (CLU link, address or SN, temperature)
// below it; in a column on the right the square side fields (always visible buttons), each marked by
// a top-right bracket with LED, the label under it; drawn from the panel state (ui_model.c) whenever
// it changes.
#pragma once

#include "display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_core.h"

// Layout shared with the touch fields (touch.c): the side fields, square, one under another in a
// column on the right; the page's quadrants in the main area, the rest of the screen
#define UI_SIDE_FIELD_SIZE (DISPLAY_V_RES / PANEL_SIDE_SLOTS)
#define UI_SIDE_WIDTH      UI_SIDE_FIELD_SIZE
#define UI_SIDE_X          (DISPLAY_H_RES - UI_SIDE_WIDTH)
#define UI_MAIN_X          0
#define UI_MAIN_WIDTH      UI_SIDE_X
#define UI_MAIN_END        (UI_MAIN_X + UI_MAIN_WIDTH) // the first column after it
#define UI_MAIN_CENTRE_X   (UI_MAIN_X + UI_MAIN_WIDTH / 2)

// The OLED, 3x scaled, in the middle of the main area
#define UI_OLED_SCALE  3
#define UI_OLED_WIDTH  (OLED_W * UI_OLED_SCALE)
#define UI_OLED_HEIGHT (OLED_H * UI_OLED_SCALE)

// Panel state checked every UI_REFRESH_MS (a redraw only when it changed; LVGL repaints every
// CONFIG_LV_DEF_REFR_PERIOD, 16 ms): a touch shows within ~40 ms
#define UI_REFRESH_MS 20

// After display_start(): builds the screen from the current panel state and turns the backlight on,
// then an LVGL timer (the LVGL task, core 1) redraws it from the panel, read with panel_lock held;
// the backlight follows the display sleep from then on.
void ui_start(panel_t *panel, SemaphoreHandle_t panel_lock);
