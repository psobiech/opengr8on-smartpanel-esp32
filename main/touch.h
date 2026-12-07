// Touch: the GT911's fingers turned into presses of the fields (the page's 4 quadrants, the side
// fields) and swipe gestures for the panel core, as on the RP2350 panel. Not through LVGL input: it
// handles one pointer, the panel needs per-field multi-touch.
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_core.h"

// GT911 polled every TOUCH_POLL_MS (its own report rate is ~10 ms)
#define TOUCH_POLL_MS 10

// After ch422g_init(): GT911 reset and touch levels (menuconfig), then the touch task (core 1). The
// panel is changed with panel_lock held. An error leaves the panel without touch.
esp_err_t touch_start(panel_t *panel, SemaphoreHandle_t panel_lock, i2c_master_bus_handle_t bus);
