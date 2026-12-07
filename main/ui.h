// The screen on LVGL: the 4 button fields (label, LED, press highlight) as the screen's quadrants,
// the 128x64 OLED in the middle, page dots above it, a status bar (CLU link, address or SN,
// temperature) below it; drawn from the panel state (ui_model.c) whenever it changes.
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_core.h"

// Panel state checked every UI_REFRESH_MS (at most 25 redraws a second)
#define UI_REFRESH_MS 40

// After display_start(): builds the screen from the current panel state, then an LVGL timer (the
// LVGL task, core 1) redraws it from the panel, read with panel_lock held.
void ui_start(panel_t *panel, SemaphoreHandle_t panel_lock);
