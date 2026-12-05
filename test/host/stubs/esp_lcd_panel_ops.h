// Host stub: generic LCD panel operations; the test defines them.
#pragma once
#include "esp_err.h"
#include "esp_lcd_types.h"

esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel);
esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel);
