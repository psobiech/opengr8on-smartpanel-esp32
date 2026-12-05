// 800x480 RGB LCD of the board (ST7262, pure RGB: no command interface) driven through LVGL
// (esp_lvgl_port, its task on core 1). Needs the CH422G (LCD reset, backlight): after ch422g_init().
#pragma once

#include "esp_err.h"

#define DISPLAY_H_RES 800
#define DISPLAY_V_RES 480

// Reset the LCD, start the RGB scan-out and LVGL, then the backlight. On an error the backlight
// stays off and the panel runs headless.
esp_err_t display_start(void);
