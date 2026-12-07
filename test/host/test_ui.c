// Host tests for the screen (main/ui.c, included) rendered by the real LVGL into an 800x480 RGB565
// frame, from the real UI model and panel core: start-up under the LVGL lock with the panel read
// under the panel lock, a dark screen (not LVGL's empty white one), the status bar (link state,
// address or SN, temperature), the 4 fields (layout, label, LED, location LED, press highlight),
// redraw only on a change, the refresh timer period. The LVGL port and the locks are faked.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/ui.c"

#define FAKE_LOCK   ((SemaphoreHandle_t)0x10)
#define TEST_SERIAL 0x0f05e9cau
#define NOW_US      100000000ll

static int failures;

// Direct mode: LVGL renders straight into this frame (stride = 800 pixels)
static uint16_t s_frame[SCREEN_WIDTH * SCREEN_HEIGHT] __attribute__((aligned(64)));
static char s_calls[512];
static bool s_panel_locked;
static int64_t s_now_us = NOW_US;
static panel_t s_test_panel;

static void test_start(void);
static void test_refresh_timer(void);
static void test_link_and_identity(void);
static void test_temperature(void);
static void test_fields(void);
static void test_redraw_only_on_change(void);
static void render(void);
static uint16_t field_pixel(int slot);
static uint16_t led_pixel(int slot);
static int count_pixels(const lv_obj_t *object, uint32_t color);
static uint16_t pixel_at(int32_t x, int32_t y);
static uint16_t rgb565(uint32_t color);
static bool text_color_is(const lv_obj_t *label, uint32_t color);
static bool label_is(const lv_obj_t *label, const char *text);
static void record(const char *call);
static void check(const char *name, int condition);
static void on_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);

int main(void)
{
    lv_init();
    lv_display_t *display = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_display_set_buffers(display, s_frame, NULL, sizeof s_frame, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, on_flush);
    panel_init(&s_test_panel, TEST_SERIAL);

    test_start();
    test_refresh_timer();
    test_link_and_identity();
    test_temperature();
    test_fields();
    test_redraw_only_on_change();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_start(void)
{
    memset(s_frame, 0xff, sizeof s_frame); // white: what the board showed before the UI
    s_calls[0] = '\0';
    ui_start(&s_test_panel, FAKE_LOCK);
    check("start: built under the LVGL lock, the panel read under the panel lock",
          strcmp(s_calls, "lvgl lock 0; panel lock; time; panel unlock; lvgl unlock; ") == 0);

    render();
    check("start: dark screen between the fields, not white",
          pixel_at(SCREEN_WIDTH / 2, 300) == rgb565(COLOR_SCREEN) && rgb565(COLOR_SCREEN) != 0xffff);
    check("start: status bar across the top", pixel_at(2, 2) == rgb565(COLOR_STATUS_BAR) &&
                                                  pixel_at(SCREEN_WIDTH - 3, STATUS_BAR_HEIGHT - 1) ==
                                                      rgb565(COLOR_STATUS_BAR) &&
                                                  pixel_at(2, STATUS_BAR_HEIGHT) == rgb565(COLOR_SCREEN));

    static const lv_area_t expected[PANEL_SLOTS] = {
        {8, 56, 395, 259}, {404, 56, 791, 259}, {8, 268, 395, 471}, {404, 268, 791, 471}};
    bool layout_ok = true;
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        lv_area_t area;
        lv_obj_get_coords(s_ui.field[slot].background, &area);
        layout_ok = layout_ok && memcmp(&area, &expected[slot], sizeof area) == 0 &&
                    field_pixel(slot) == rgb565(COLOR_FIELD);
    }
    check("start: fields 2x2 under the status bar, 8 px apart and from the edges", layout_ok);
    check("start: the SN shown while waiting for the CLU", label_is(s_ui.identity, "SN 0f05e9ca") &&
                                                               count_pixels(s_ui.identity, COLOR_TEXT) > 0);
}

// The timer created by ui_start() (LVGL tick still 0): redraws after UI_REFRESH_MS, not before.
static void test_refresh_timer(void)
{
    strcpy(s_test_panel.label[0], "Salon");
    lv_tick_inc(UI_REFRESH_MS - 1);
    lv_timer_handler();
    check("timer: not before the period", label_is(s_ui.field[0].label, ""));
    lv_tick_inc(1);
    lv_timer_handler();
    check("timer: the panel state shown after UI_REFRESH_MS", label_is(s_ui.field[0].label, "Salon"));
    s_test_panel.label[0][0] = '\0';
}

static void test_link_and_identity(void)
{
    refresh();
    check("link: waiting for the CLU, grey",
          label_is(s_ui.link, "Waiting for CLU") && text_color_is(s_ui.link, COLOR_GREY));

    s_test_panel.address = 5;
    s_test_panel.last_poll_us = (uint64_t)(NOW_US - 1000000);
    refresh();
    check("link: polled within 2 s, online, green, the address instead of the SN",
          label_is(s_ui.link, "Online") && text_color_is(s_ui.link, COLOR_GREEN) &&
              label_is(s_ui.identity, "Address 5"));

    s_test_panel.last_poll_us = (uint64_t)(NOW_US - 3000000);
    refresh();
    check("link: addressed, no poll lately, amber",
          label_is(s_ui.link, "Addressed") && text_color_is(s_ui.link, COLOR_AMBER));

    s_test_panel.address = 0;
    s_test_panel.last_poll_us = 0;
    refresh();
}

static void test_temperature(void)
{
    refresh();
    check("temperature: none measured, empty", label_is(s_ui.temperature, ""));

    static const struct {
        int16_t centi;
        const char *text;
    } cases[] = {
        {2150, "21.5 \xc2\xb0" "C"},
        {2159, "21.5 \xc2\xb0" "C"},
        {-50, "-0.5 \xc2\xb0" "C"},
        {-1250, "-12.5 \xc2\xb0" "C"},
        {0, "0.0 \xc2\xb0" "C"},
    };
    s_test_panel.has_temperature = true;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        s_test_panel.temperature_centi = cases[i].centi;
        refresh();
        char name[64];
        snprintf(name, sizeof name, "temperature: %d centi-degrees shown to 0.1", cases[i].centi);
        check(name, label_is(s_ui.temperature, cases[i].text));
    }
    render();
    lv_font_glyph_dsc_t glyph;
    check("temperature: rendered, the status font has the degree sign",
          count_pixels(s_ui.temperature, COLOR_TEXT) > 0 && lv_font_get_glyph_dsc(STATUS_FONT, &glyph, 0xb0, 0));
    s_test_panel.has_temperature = false;
}

static void test_fields(void)
{
    strcpy(s_test_panel.label[0], "Salon");
    strcpy(s_test_panel.label[3], "Kuchnia");
    s_test_panel.led[0] = LEDS_GREEN;
    s_test_panel.led[1] = LEDS_RED;
    s_test_panel.led[2] = LEDS_OFF;
    s_test_panel.buttons_led_mode = 1;
    s_test_panel.slot_down[3] = true;
    refresh();
    render();
    check("fields: labels of the page's buttons", label_is(s_ui.field[0].label, "Salon") &&
                                                      label_is(s_ui.field[3].label, "Kuchnia") &&
                                                      label_is(s_ui.field[1].label, ""));
    check("fields: label text rendered", count_pixels(s_ui.field[0].label, COLOR_TEXT) > 0);
    check("fields: green and red LEDs", led_pixel(0) == rgb565(COLOR_GREEN) && led_pixel(1) == rgb565(COLOR_RED));
    check("fields: an LED off shows the location LED (ButtonsLEDMode 1)",
          !lv_obj_is_hidden(s_ui.field[2].led) && led_pixel(2) == rgb565(COLOR_LOCATE));
    check("fields: pressed field highlighted, the others not",
          field_pixel(3) == rgb565(COLOR_FIELD_PRESSED) && field_pixel(0) == rgb565(COLOR_FIELD));

    s_test_panel.buttons_led_mode = 0;
    s_test_panel.slot_down[3] = false;
    refresh();
    render();
    check("fields: without location LEDs an LED off is not shown",
          lv_obj_is_hidden(s_ui.field[2].led) && led_pixel(2) == rgb565(COLOR_FIELD) &&
              !lv_obj_is_hidden(s_ui.field[0].led));
    check("fields: released field back to normal", field_pixel(3) == rgb565(COLOR_FIELD));
}

// The model is compared with what is shown: an unchanged panel leaves the widgets alone.
static void test_redraw_only_on_change(void)
{
    refresh();
    lv_label_set_text(s_ui.link, "marker");
    s_calls[0] = '\0';
    refresh();
    check("redraw: same panel state, widgets untouched", label_is(s_ui.link, "marker"));
    check("redraw: the panel still read under its lock",
          strcmp(s_calls, "panel lock; time; panel unlock; ") == 0);
    s_test_panel.address = 7;
    refresh();
    check("redraw: changed state shown", label_is(s_ui.link, "Addressed") && label_is(s_ui.identity, "Address 7"));
}

static void render(void)
{
    lv_refr_now(NULL);
}

// Inside the bottom-left corner: away from the label (centre), the LED (top right) and the rounding.
static uint16_t field_pixel(int slot)
{
    lv_area_t area;
    lv_obj_get_coords(s_ui.field[slot].background, &area);
    return pixel_at(area.x1 + 2 * FIELD_RADIUS, area.y2 - 2 * FIELD_RADIUS);
}

static uint16_t led_pixel(int slot)
{
    lv_area_t area;
    lv_obj_get_coords(s_ui.field[slot].led, &area);
    return pixel_at((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
}

static int count_pixels(const lv_obj_t *object, uint32_t color)
{
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    int count = 0;
    for (int32_t y = area.y1; y <= area.y2; y++) {
        for (int32_t x = area.x1; x <= area.x2; x++) {
            count += pixel_at(x, y) == rgb565(color);
        }
    }
    return count;
}

static uint16_t pixel_at(int32_t x, int32_t y)
{
    return s_frame[y * SCREEN_WIDTH + x];
}

static uint16_t rgb565(uint32_t color)
{
    return lv_color_to_u16(lv_color_hex(color));
}

static bool text_color_is(const lv_obj_t *label, uint32_t color)
{
    return lv_color_eq(lv_obj_get_style_text_color(label, LV_PART_MAIN), lv_color_hex(color));
}

static bool label_is(const lv_obj_t *label, const char *text)
{
    return strcmp(lv_label_get_text(label), text) == 0;
}

static void record(const char *call)
{
    size_t used = strlen(s_calls);
    snprintf(s_calls + used, sizeof s_calls - used, "%s; ", call);
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// The frame is the buffer LVGL drew into: nothing to copy.
static void on_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

// ---- fakes -----------------------------------------------------------------------------------

bool lvgl_port_lock(uint32_t timeout_ms)
{
    char call[32];
    snprintf(call, sizeof call, "lvgl lock %lu", (unsigned long)timeout_ms);
    record(call);
    return true;
}

void lvgl_port_unlock(void)
{
    record("lvgl unlock");
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
{
    record(semaphore == FAKE_LOCK && ticks_to_wait == portMAX_DELAY ? "panel lock" : "other lock");
    s_panel_locked = true;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    record(semaphore == FAKE_LOCK ? "panel unlock" : "other unlock");
    s_panel_locked = false;
    return pdTRUE;
}

int64_t esp_timer_get_time(void)
{
    record(s_panel_locked ? "time" : "time unlocked");
    return s_now_us;
}
