// 800x480 RGB LCD of the board (ST7262, pure RGB: no command interface) driven through LVGL
// (esp_lvgl_port, its task on core 1). Needs the CH422G (LCD reset, backlight): after ch422g_init().
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#define DISPLAY_H_RES 800
#define DISPLAY_V_RES 480

// Reset the LCD, start the RGB scan-out and LVGL. The backlight stays off: the UI (ui.c) turns it on
// once the screen has content (else LVGL's empty white screen shows first) and off while blank. On an error the panel runs
// headless.
esp_err_t display_start(void);

// Backlight on / off (CH422G line: no dimming).
esp_err_t display_backlight(bool on);
