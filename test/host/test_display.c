// Host tests for the display start-up (main/display.c, included): LCD reset through the CH422G,
// RGB panel configuration, LVGL port on core 1 with tear-free double buffering, backlight left off
// (main.c turns it on after the UI); an error at any step stops there. The backlight switch.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/display.c"

#define FAKE_PANEL   ((esp_lcd_panel_handle_t)0x10)
#define FAKE_DISPLAY ((lv_display_t *)0x20)

static int failures;

static char s_calls[512];
static int s_call_count;
static int s_fail_at; // 1-based call that fails (0: none)
static esp_lcd_rgb_panel_config_t s_panel_config;
static lvgl_port_cfg_t s_port_config;
static lvgl_port_display_cfg_t s_display_config;
static lvgl_port_display_rgb_cfg_t s_rgb_config;

static void test_start(void);
static void test_errors_stop_start_up(void);
static void test_backlight(void);
static esp_err_t record(const char *call);
static void check(const char *name, int condition);

int main(void)
{
    test_start();
    test_errors_stop_start_up();
    test_backlight();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_start(void)
{
    s_calls[0] = '\0';
    s_call_count = 0;
    s_fail_at = 0;
    check("start: ok", display_start() == ESP_OK);
    check("start: LCD reset pulse, panel, LVGL; backlight untouched",
          strcmp(s_calls, "exio 08=0; delay 10; exio 08=1; delay 50; rgb panel; panel reset; panel init; "
                          "lvgl init; lvgl display; ") == 0);

    const esp_lcd_rgb_timing_t *timing = &s_panel_config.timings;
    check("panel: 800x480 at 16 MHz, data on the falling PCLK edge",
          timing->h_res == 800 && timing->v_res == 480 && timing->pclk_hz == 16000000 && timing->flags.pclk_active_neg);
    check("panel: sync pulses 4, porches 8",
          timing->hsync_pulse_width == 4 && timing->hsync_back_porch == 8 && timing->hsync_front_porch == 8 &&
              timing->vsync_pulse_width == 4 && timing->vsync_back_porch == 8 && timing->vsync_front_porch == 8);
    check("panel: RGB565 on 16 lines",
          s_panel_config.data_width == 16 && s_panel_config.in_color_format == LCD_COLOR_FMT_RGB565 &&
              s_panel_config.out_color_format == LCD_COLOR_FMT_RGB565);
    check("panel: two frame buffers in PSRAM, 10-line bounce buffers",
          s_panel_config.num_fbs == 2 && s_panel_config.flags.fb_in_psram &&
              s_panel_config.bounce_buffer_size_px == 8000 && (480 * 800) % s_panel_config.bounce_buffer_size_px == 0);
    check("panel: HSYNC 46, VSYNC 3, DE 5, PCLK 7, no DISP pin",
          s_panel_config.hsync_gpio_num == 46 && s_panel_config.vsync_gpio_num == 3 && s_panel_config.de_gpio_num == 5 &&
              s_panel_config.pclk_gpio_num == 7 && s_panel_config.disp_gpio_num == GPIO_NUM_NC);
    static const gpio_num_t data_pins[16] = {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40};
    check("panel: D0..D15 = B3..B7 14 38 18 17 10, G2..G7 39 0 45 48 47 21, R3..R7 1 2 42 41 40",
          memcmp(s_panel_config.data_gpio_nums, data_pins, sizeof data_pins) == 0);

    check("LVGL: task on core 1, other port defaults kept",
          s_port_config.task_affinity == 1 && s_port_config.task_priority == 4 && s_port_config.timer_period_ms == 5);
    check("LVGL: whole-screen double buffer in direct mode on the panel",
          s_display_config.panel_handle == FAKE_PANEL && s_display_config.buffer_size == 800 * 480 &&
              s_display_config.double_buffer && s_display_config.hres == 800 && s_display_config.vres == 480 &&
              s_display_config.color_format == LV_COLOR_FORMAT_RGB565 && s_display_config.flags.direct_mode &&
              !s_display_config.flags.full_refresh);
    check("LVGL: bounce-buffer mode, no tearing", s_rgb_config.flags.bb_mode && s_rgb_config.flags.avoid_tearing);
}

// Each failing call in turn: the start-up stops there. A failed reset release (call 3) still waits
// the settle time. The delays (calls 2 and 4) cannot fail.
static void test_errors_stop_start_up(void)
{
    static const struct {
        int call;
        const char *calls;
    } cases[] = {
        {1, "exio 08=0; "},
        {3, "exio 08=0; delay 10; exio 08=1; delay 50; "},
        {5, "exio 08=0; delay 10; exio 08=1; delay 50; rgb panel; "},
        {6, "exio 08=0; delay 10; exio 08=1; delay 50; rgb panel; panel reset; "},
        {7, "exio 08=0; delay 10; exio 08=1; delay 50; rgb panel; panel reset; panel init; "},
        {8, "exio 08=0; delay 10; exio 08=1; delay 50; rgb panel; panel reset; panel init; lvgl init; "},
        {9, "exio 08=0; delay 10; exio 08=1; delay 50; rgb panel; panel reset; panel init; lvgl init; lvgl display; "},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        s_calls[0] = '\0';
        s_call_count = 0;
        s_fail_at = cases[i].call;
        esp_err_t result = display_start();
        char name[64];
        snprintf(name, sizeof name, "error at call %d: returned, nothing after it", cases[i].call);
        check(name, result != ESP_OK && strcmp(s_calls, cases[i].calls) == 0);
    }
    s_fail_at = 0;
}

// EXIO2 only; the expander's error is returned.
static void test_backlight(void)
{
    s_calls[0] = '\0';
    s_call_count = 0;
    s_fail_at = 0;
    check("backlight: on, then off", display_backlight(true) == ESP_OK && display_backlight(false) == ESP_OK &&
                                         strcmp(s_calls, "exio 04=1; exio 04=0; ") == 0);
    s_fail_at = s_call_count + 1;
    check("backlight: expander error returned", display_backlight(true) == ESP_FAIL);
    s_fail_at = 0;
}

// Appends the call; returns an error if it is the one that fails.
static esp_err_t record(const char *call)
{
    size_t used = strlen(s_calls);
    snprintf(s_calls + used, sizeof s_calls - used, "%s; ", call);
    return ++s_call_count == s_fail_at ? ESP_FAIL : ESP_OK;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

esp_err_t ch422g_set(uint8_t exio_mask, bool level)
{
    char call[32];
    snprintf(call, sizeof call, "exio %02x=%d", exio_mask, level);
    return record(call);
}

void vTaskDelay(TickType_t ticks_to_delay)
{
    char call[32];
    snprintf(call, sizeof call, "delay %lu", (unsigned long)ticks_to_delay);
    record(call);
}

esp_err_t esp_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t *rgb_panel_config, esp_lcd_panel_handle_t *ret_panel)
{
    s_panel_config = *rgb_panel_config;
    *ret_panel = FAKE_PANEL;
    return record("rgb panel");
}

esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel)
{
    return panel == FAKE_PANEL ? record("panel reset") : ESP_FAIL;
}

esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel)
{
    return panel == FAKE_PANEL ? record("panel init") : ESP_FAIL;
}

esp_err_t lvgl_port_init(const lvgl_port_cfg_t *cfg)
{
    s_port_config = *cfg;
    return record("lvgl init");
}

lv_display_t *lvgl_port_add_disp_rgb(const lvgl_port_display_cfg_t *disp_cfg, const lvgl_port_display_rgb_cfg_t *rgb_cfg)
{
    s_display_config = *disp_cfg;
    s_rgb_config = *rgb_cfg;
    return record("lvgl display") == ESP_OK ? FAKE_DISPLAY : NULL;
}
