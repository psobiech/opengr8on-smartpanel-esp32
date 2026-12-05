// Host stub: esp_lcd handle and colour types.
#pragma once
#include <stdint.h>

typedef struct host_lcd_panel *esp_lcd_panel_handle_t;
typedef struct host_lcd_panel_io *esp_lcd_panel_io_handle_t;
typedef enum { LCD_CLK_SRC_DEFAULT = 0 } lcd_clock_source_t;
typedef enum { LCD_COLOR_FMT_RGB565 = 0x10 } lcd_color_format_t;
