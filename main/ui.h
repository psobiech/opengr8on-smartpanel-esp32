// The screen on LVGL, the RP2350 panel's look (ui_draw.h): the 4 button quadrants marked by a corner
// bracket with LED and label (press glow while held), the 128x64 OLED in the middle, page dots above
// it, the status line (CLU link, address or SN, temperature) below it; drawn from the panel state
// (ui_model.c) whenever it changes.
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_core.h"

// The OLED, 3x scaled, in the middle of the screen: shared with the touch fields (touch.c)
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
