// RGB LCD and LVGL. Two frame buffers in PSRAM: LVGL renders into one (direct mode) while the
// other is scanned out, swapped on VSYNC (esp_lvgl_port avoid_tearing). The DMA reads the frame
// through two bounce buffers in internal RAM: straight from PSRAM it underruns while the CPU also
// uses PSRAM, and the picture shifts.
#include "display.h"

#include <stddef.h>

#include "ch422g.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Timing from the Waveshare ESP32-S3-Touch-LCD-4.3 demo (TODO.md step 2: verify on the board)
#define LCD_PCLK_HZ            (16 * 1000 * 1000)
#define LCD_HSYNC_PULSE        4
#define LCD_HSYNC_BACK_PORCH   8
#define LCD_HSYNC_FRONT_PORCH  8
#define LCD_VSYNC_PULSE        4
#define LCD_VSYNC_BACK_PORCH   8
#define LCD_VSYNC_FRONT_PORCH  8
#define LCD_DATA_LINES         16 // RGB565
#define LCD_FRAME_BUFFERS      2
#define LCD_BOUNCE_LINES       10 // 2 x 16 KB of internal RAM; 480 lines are a multiple of it
#define LCD_RESET_LOW_MS       10
#define LCD_RESET_SETTLE_MS    50
#define LVGL_TASK_CORE         1 // core 0 runs the TFBUS task (main/panel_bus.c)

static esp_err_t reset_lcd(void);
static esp_err_t create_panel(esp_lcd_panel_handle_t *panel);
static esp_err_t start_lvgl(esp_lcd_panel_handle_t panel);

esp_err_t display_start(void)
{
    esp_lcd_panel_handle_t panel = NULL;
    esp_err_t result = reset_lcd();
    if (result == ESP_OK) {
        result = create_panel(&panel);
    }
    if (result == ESP_OK) {
        result = start_lvgl(panel);
    }
    if (result == ESP_OK) {
        result = ch422g_set(CH422G_EXIO_BACKLIGHT, true); // only once frames are scanned out
    }
    return result;
}

static esp_err_t reset_lcd(void)
{
    esp_err_t result = ch422g_set(CH422G_EXIO_LCD_RESET, false);
    if (result != ESP_OK) {
        return result;
    }
    vTaskDelay(pdMS_TO_TICKS(LCD_RESET_LOW_MS));
    result = ch422g_set(CH422G_EXIO_LCD_RESET, true);
    vTaskDelay(pdMS_TO_TICKS(LCD_RESET_SETTLE_MS));
    return result;
}

static esp_err_t create_panel(esp_lcd_panel_handle_t *panel)
{
    const esp_lcd_rgb_panel_config_t panel_config = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings =
            {
                .pclk_hz = LCD_PCLK_HZ,
                .h_res = DISPLAY_H_RES,
                .v_res = DISPLAY_V_RES,
                .hsync_pulse_width = LCD_HSYNC_PULSE,
                .hsync_back_porch = LCD_HSYNC_BACK_PORCH,
                .hsync_front_porch = LCD_HSYNC_FRONT_PORCH,
                .vsync_pulse_width = LCD_VSYNC_PULSE,
                .vsync_back_porch = LCD_VSYNC_BACK_PORCH,
                .vsync_front_porch = LCD_VSYNC_FRONT_PORCH,
                .flags.pclk_active_neg = true,
            },
        .data_width = LCD_DATA_LINES,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = LCD_FRAME_BUFFERS,
        .bounce_buffer_size_px = DISPLAY_H_RES * LCD_BOUNCE_LINES,
        .hsync_gpio_num = GPIO_NUM_46,
        .vsync_gpio_num = GPIO_NUM_3,
        .de_gpio_num = GPIO_NUM_5,
        .pclk_gpio_num = GPIO_NUM_7,
        .disp_gpio_num = GPIO_NUM_NC, // display on/off: none (backlight on the CH422G)
        // D0..D15: B3..B7, G2..G7, R3..R7
        .data_gpio_nums = {GPIO_NUM_14, GPIO_NUM_38, GPIO_NUM_18, GPIO_NUM_17, GPIO_NUM_10, GPIO_NUM_39, GPIO_NUM_0,
                           GPIO_NUM_45, GPIO_NUM_48, GPIO_NUM_47, GPIO_NUM_21, GPIO_NUM_1, GPIO_NUM_2, GPIO_NUM_42,
                           GPIO_NUM_41, GPIO_NUM_40},
        .flags.fb_in_psram = true,
    };
    esp_err_t result = esp_lcd_new_rgb_panel(&panel_config, panel);
    if (result == ESP_OK) {
        result = esp_lcd_panel_reset(*panel);
    }
    if (result == ESP_OK) {
        result = esp_lcd_panel_init(*panel);
    }
    return result;
}

static esp_err_t start_lvgl(esp_lcd_panel_handle_t panel)
{
    lvgl_port_cfg_t port_config = ESP_LVGL_PORT_INIT_CONFIG();
    port_config.task_affinity = LVGL_TASK_CORE;
    esp_err_t result = lvgl_port_init(&port_config);
    if (result != ESP_OK) {
        return result;
    }
    // Whole-screen buffers = the panel's two frame buffers (avoid_tearing takes them from the panel)
    const lvgl_port_display_cfg_t display_config = {
        .panel_handle = panel,
        .buffer_size = DISPLAY_H_RES * DISPLAY_V_RES,
        .double_buffer = true,
        .hres = DISPLAY_H_RES,
        .vres = DISPLAY_V_RES,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags.direct_mode = true,
    };
    const lvgl_port_display_rgb_cfg_t rgb_config = {
        .flags.bb_mode = true,
        .flags.avoid_tearing = true,
    };
    return lvgl_port_add_disp_rgb(&display_config, &rgb_config) ? ESP_OK : ESP_FAIL;
}
