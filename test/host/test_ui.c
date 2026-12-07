// Host tests for the screen (main/ui.c, included) rendered by the real LVGL into an 800x480 RGB565
// frame, from the real UI model and panel core: start-up under the LVGL lock with the panel read
// under the panel lock, a dark screen (not LVGL's empty white one), the layout (quadrant fields, OLED
// in the middle, page dots above it, status bar below it), the status bar (link dot, address or SN,
// temperature), the fields (label and LED in the outer corner, location LED, press highlight), the
// OLED dot matrix, the page dots, redraw only on a change, the refresh timer period, display sleep
// (dim layer, backlight, pixel shift). The LVGL port, the locks and the backlight are faked.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/ui.c"

#define FAKE_LOCK   ((SemaphoreHandle_t)0x10)
#define TEST_SERIAL 0x0f05e9cau
#define NOW_US      100000000ll
#define STATUS_Y    (OLED_Y + OLED_HEIGHT + STATUS_BAR_GAP)

static int failures;

// Direct mode: LVGL renders straight into this frame (stride = 800 pixels)
static uint16_t s_frame[SCREEN_WIDTH * SCREEN_HEIGHT] __attribute__((aligned(64)));
static char s_calls[512];
static bool s_panel_locked;
static int64_t s_now_us = NOW_US;
static panel_t s_test_panel;
static esp_err_t s_backlight_result = ESP_OK;
static char s_logs[256];

static void test_start(void);
static void test_refresh_timer(void);
static void test_link_and_identity(void);
static void test_temperature(void);
static void test_fields(void);
static void test_oled(void);
static void test_pages(void);
static void test_redraw_only_on_change(void);
static void test_fonts_cover_labels(void);
static void test_sleep(void);
static void render(void);
static uint16_t field_pixel(int slot);
static uint16_t center_pixel(const lv_obj_t *object);
static uint16_t oled_pixel(int x, int y);
static void set_oled_dot(int x, int y);
static int count_pixels(const lv_obj_t *object, uint32_t color);
static uint16_t pixel_at(int32_t x, int32_t y);
static uint16_t rgb565(uint32_t color);
static bool background_is(const lv_obj_t *object, uint32_t color);
static bool label_is(const lv_obj_t *label, const char *text);
static bool coords_are(const lv_obj_t *object, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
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
    test_oled();
    test_pages();
    test_redraw_only_on_change();
    test_fonts_cover_labels();
    test_sleep();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_start(void)
{
    memset(s_frame, 0xff, sizeof s_frame); // white: what the board showed before the UI
    s_calls[0] = '\0';
    ui_start(&s_test_panel, FAKE_LOCK);
    check("start: built under the LVGL lock, the panel read under the panel lock",
          strcmp(s_calls, "lvgl lock 0; panel lock; time; panel unlock; backlight 1; lvgl unlock; ") == 0);

    render();
    check("start: dark screen between the fields, not white",
          pixel_at(SCREEN_WIDTH / 2, 4) == rgb565(COLOR_SCREEN) && rgb565(COLOR_SCREEN) != 0xffff);

    static const lv_area_t expected[PANEL_SLOTS] = {
        {8, 8, 395, 235}, {404, 8, 791, 235}, {8, 244, 395, 471}, {404, 244, 791, 471}};
    bool layout_ok = true;
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        const lv_area_t *area = &expected[slot];
        layout_ok = layout_ok && coords_are(s_ui.field[slot].background, area->x1, area->y1, area->x2, area->y2) &&
                    field_pixel(slot) == rgb565(COLOR_FIELD);
    }
    check("layout: fields are the quadrants, 8 px apart and from the edges", layout_ok);
    check("layout: OLED 384x192 in the middle, over the fields' inner corners",
          coords_are(s_ui.oled, 208, 144, 591, 335));
    check("layout: page dots centred, 12 px above the OLED",
          coords_are(s_ui.page_dot[0], 365, 122, 374, 131) && coords_are(s_ui.page_dot[3], 425, 122, 434, 131));
    check("layout: status bar under the OLED, as wide",
          coords_are(lv_obj_get_parent(s_ui.link), 208, 344, 591, 379) &&
              pixel_at(SCREEN_WIDTH / 2, STATUS_Y + 1) == rgb565(COLOR_STATUS_BAR));
    check("start: the SN shown while waiting for the CLU",
          label_is(s_ui.identity, "SN 0f05e9ca") && count_pixels(s_ui.identity, COLOR_TEXT) > 0);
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
    render();
    check("link: waiting for the CLU, grey dot",
          background_is(s_ui.link, COLOR_GREY) && center_pixel(s_ui.link) == rgb565(COLOR_GREY));

    s_test_panel.address = 5;
    s_test_panel.last_poll_us = (uint64_t)(NOW_US - 1000000);
    refresh();
    check("link: polled within 2 s, online, green, the address instead of the SN",
          background_is(s_ui.link, COLOR_GREEN) && label_is(s_ui.identity, "Address 5"));

    s_test_panel.last_poll_us = (uint64_t)(NOW_US - 3000000);
    refresh();
    check("link: addressed, no poll lately, amber", background_is(s_ui.link, COLOR_AMBER));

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
    lv_area_t bar;
    lv_area_t temperature;
    lv_obj_get_coords(lv_obj_get_parent(s_ui.temperature), &bar);
    lv_obj_get_coords(s_ui.temperature, &temperature);
    check("temperature: rendered at the bar's right end, the status font has the degree sign",
          count_pixels(s_ui.temperature, COLOR_TEXT) > 0 && temperature.x2 == bar.x2 - STATUS_BAR_PADDING &&
              lv_font_get_glyph_dsc(STATUS_FONT, &glyph, 0xb0, 0));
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
    check("fields: LED 16 px from the outer corner",
          coords_are(s_ui.field[0].led, 24, 24, 43, 43) && coords_are(s_ui.field[3].led, 756, 436, 775, 455));
    lv_area_t led;
    lv_area_t label;
    lv_obj_get_coords(s_ui.field[0].led, &led);
    lv_obj_get_coords(s_ui.field[0].label, &label);
    bool left_ok = label.x1 == led.x2 + 1 + LED_LABEL_GAP;
    lv_obj_get_coords(s_ui.field[3].led, &led);
    lv_obj_get_coords(s_ui.field[3].label, &label);
    check("fields: label beside the LED, towards the middle", left_ok && label.x2 == led.x1 - 1 - LED_LABEL_GAP);
    check("fields: green and red LEDs", center_pixel(s_ui.field[0].led) == rgb565(COLOR_GREEN) &&
                                            center_pixel(s_ui.field[1].led) == rgb565(COLOR_RED));
    check("fields: an LED off shows the location LED (ButtonsLEDMode 1)",
          !lv_obj_is_hidden(s_ui.field[2].led) && center_pixel(s_ui.field[2].led) == rgb565(COLOR_LOCATE));
    check("fields: pressed field highlighted, the others not",
          field_pixel(3) == rgb565(COLOR_FIELD_PRESSED) && field_pixel(0) == rgb565(COLOR_FIELD));

    s_test_panel.buttons_led_mode = 0;
    s_test_panel.slot_down[3] = false;
    refresh();
    render();
    check("fields: without location LEDs an LED off is not shown",
          lv_obj_is_hidden(s_ui.field[2].led) && center_pixel(s_ui.field[2].led) == rgb565(COLOR_FIELD) &&
              !lv_obj_is_hidden(s_ui.field[0].led));
    check("fields: released field back to normal", field_pixel(3) == rgb565(COLOR_FIELD));
    for (int button = 0; button < 4; button++) {
        s_test_panel.label[button][0] = '\0';
        s_test_panel.led[button] = LEDS_OFF;
    }
    s_test_panel.buttons_led_mode = 1;
}

// Each panel pixel a 2x2 dot in a 3x3 cell; lit, unlit and the gap between.
static void test_oled(void)
{
    memset(s_test_panel.oled_shown, 0, sizeof s_test_panel.oled_shown);
    set_oled_dot(0, 0);
    set_oled_dot(127, 63);
    set_oled_dot(9, 10);
    refresh();
    render();
    check("OLED: a lit pixel is a 2x2 dot", oled_pixel(0, 0) == rgb565(COLOR_OLED_LIT) &&
                                                oled_pixel(1, 1) == rgb565(COLOR_OLED_LIT));
    check("OLED: 1-pixel gap after each dot", oled_pixel(2, 0) == rgb565(COLOR_OLED_BACKGROUND) &&
                                                  oled_pixel(0, 2) == rgb565(COLOR_OLED_BACKGROUND));
    check("OLED: an unlit pixel faintly visible", oled_pixel(3, 0) == rgb565(COLOR_OLED_UNLIT));
    check("OLED: corners and bit order (MSB leftmost, 16 bytes a row)",
          oled_pixel(381, 189) == rgb565(COLOR_OLED_LIT) && oled_pixel(27, 30) == rgb565(COLOR_OLED_LIT) &&
              oled_pixel(24, 30) == rgb565(COLOR_OLED_UNLIT) && oled_pixel(30, 30) == rgb565(COLOR_OLED_UNLIT));

    memset(s_test_panel.oled_shown, 0, sizeof s_test_panel.oled_shown);
    refresh();
    render();
    check("OLED: cleared", oled_pixel(0, 0) == rgb565(COLOR_OLED_UNLIT) &&
                               oled_pixel(381, 189) == rgb565(COLOR_OLED_UNLIT));
}

static void test_pages(void)
{
    s_test_panel.page = 2;
    refresh();
    render();
    check("pages: the current page's dot bright, the others dim",
          center_pixel(s_ui.page_dot[1]) == rgb565(COLOR_PAGE_DOT_ACTIVE) &&
              center_pixel(s_ui.page_dot[0]) == rgb565(COLOR_PAGE_DOT) &&
              center_pixel(s_ui.page_dot[3]) == rgb565(COLOR_PAGE_DOT));
    s_test_panel.page = 1;
    refresh();
}

// The model is compared with what is shown: an unchanged panel leaves the widgets alone, an
// unchanged OLED is not redrawn when something else changes.
static void test_redraw_only_on_change(void)
{
    refresh();
    lv_label_set_text(s_ui.identity, "marker");
    s_calls[0] = '\0';
    refresh();
    check("redraw: same panel state, widgets untouched", label_is(s_ui.identity, "marker"));
    check("redraw: the panel still read under its lock", strcmp(s_calls, "panel lock; time; panel unlock; ") == 0);

    s_oled_pixels[0] = 0x1234;
    s_test_panel.address = 7;
    refresh();
    check("redraw: changed state shown, the unchanged OLED not redrawn",
          label_is(s_ui.identity, "Address 7") && s_oled_pixels[0] == 0x1234);
    set_oled_dot(0, 0);
    refresh();
    check("redraw: changed OLED redrawn", s_oled_pixels[0] == rgb565(COLOR_OLED_LIT));
}

// Every character ui_model_label() lets through (the rest becomes '?') has a glyph in both UI
// fonts: tools/gen_fonts.sh and font_has() in main/ui_model.c stay in step.
static void test_fonts_cover_labels(void)
{
    static const lv_font_t *const fonts[] = {STATUS_FONT, LABEL_FONT};
    int kept = 0;
    int missing = 0;
    for (uint32_t code_point = 0x20; code_point < 0x800; code_point++) {
        char source[3] = {0};
        if (code_point < 0x80) {
            source[0] = (char)code_point;
        } else {
            source[0] = (char)(0xc0 | code_point >> 6);
            source[1] = (char)(0x80 | (code_point & 0x3f));
        }
        char shown[UI_LABEL_BYTES];
        ui_model_label(shown, source);
        if (code_point != '?' && strcmp(shown, "?") == 0) {
            continue; // not in the font: the model shows '?'
        }
        kept++;
        uint32_t shown_code_point = code_point == 0x7f ? 0xb0 : code_point; // the panel font's degree
        for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
            lv_font_glyph_dsc_t glyph;
            if (!lv_font_get_glyph_dsc(fonts[i], &glyph, shown_code_point, 0)) {
                printf("     no glyph U+%04lx in font %zu\n", (unsigned long)shown_code_point, i);
                missing++;
            }
        }
    }
    check("fonts: ASCII (with 0x7f as the degree sign), Latin-1 and the 16 Polish letters kept by the model",
          kept == (0x7f - 0x20 + 1) + (0x100 - 0xa0) + 16);
    check("fonts: every character the model keeps has a glyph in both UI fonts", missing == 0);
}

// Dimmed: the dark layer, backlight on, the screen shifted; blank: backlight off (written once);
// awake: layer gone, backlight on, the shift kept. A backlight error is logged.
static void test_sleep(void)
{
    render();
    uint16_t awake_pixel = pixel_at(SCREEN_WIDTH / 2, 4);
    s_test_panel.display_on = false;
    s_test_panel.display_off_us = NOW_US - 1000000;
    s_calls[0] = '\0';
    refresh();
    render();
    check("dim: the dark layer over the screen, the backlight left on",
          !lv_obj_is_hidden(s_ui.dim) && strstr(s_calls, "backlight") == NULL &&
              pixel_at(SCREEN_WIDTH / 2, 4) != awake_pixel && pixel_at(SCREEN_WIDTH / 2, 4) != rgb565(COLOR_DIM));
    check("dim: the whole screen shifted by the first pixel-shift step",
          coords_are(s_ui.field[0].background, 6, 6, 393, 233) && coords_are(s_ui.oled, 206, 142, 589, 333));

    s_test_panel.display_off_us = NOW_US - UI_BLANK_AFTER_US;
    s_calls[0] = '\0';
    refresh();
    check("blank: backlight off", strstr(s_calls, "backlight 0; ") != NULL);
    s_calls[0] = '\0';
    s_test_panel.address = (uint8_t)(s_test_panel.address + 1);
    refresh();
    check("blank: other changes leave the backlight alone", strstr(s_calls, "backlight") == NULL);

    s_test_panel.display_on = true;
    s_calls[0] = '\0';
    refresh();
    render();
    check("awake: layer gone, backlight on, the shift kept",
          lv_obj_is_hidden(s_ui.dim) && strstr(s_calls, "backlight 1; ") != NULL &&
              coords_are(s_ui.field[0].background, 6, 6, 393, 233));

    s_backlight_result = ESP_FAIL;
    s_test_panel.display_on = false;
    s_logs[0] = '\0';
    refresh();
    check("backlight error: logged", strcmp(s_logs, "E ui: backlight off: ESP_FAIL\n") == 0);
    s_backlight_result = ESP_OK;
    s_test_panel.display_on = true;
    refresh();
}

static void render(void)
{
    lv_refr_now(NULL);
}

// On the field's outer edge, half way down: away from the label and LED (corner) and the OLED.
static uint16_t field_pixel(int slot)
{
    lv_area_t area;
    lv_obj_get_coords(s_ui.field[slot].background, &area);
    int32_t x = slot % FIELD_COLUMNS ? area.x2 - 2 * FIELD_RADIUS : area.x1 + 2 * FIELD_RADIUS;
    return pixel_at(x, (area.y1 + area.y2) / 2);
}

static uint16_t center_pixel(const lv_obj_t *object)
{
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    return pixel_at((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
}

// x, y in OLED canvas pixels (0..383, 0..191)
static uint16_t oled_pixel(int x, int y)
{
    return pixel_at(OLED_X + x, OLED_Y + y);
}

static void set_oled_dot(int x, int y)
{
    s_test_panel.oled_shown[y * (OLED_W / 8) + x / 8] |= (uint8_t)(0x80 >> (x % 8));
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

static bool background_is(const lv_obj_t *object, uint32_t color)
{
    return lv_color_eq(lv_obj_get_style_bg_color(object, LV_PART_MAIN), lv_color_hex(color));
}

static bool label_is(const lv_obj_t *label, const char *text)
{
    return strcmp(lv_label_get_text(label), text) == 0;
}

static bool coords_are(const lv_obj_t *object, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    bool equal = area.x1 == x1 && area.y1 == y1 && area.x2 == x2 && area.y2 == y2;
    if (!equal) {
        printf("     coords %d,%d..%d,%d, expected %d,%d..%d,%d\n", (int)area.x1, (int)area.y1, (int)area.x2,
               (int)area.y2, (int)x1, (int)y1, (int)x2, (int)y2);
    }
    return equal;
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

esp_err_t display_backlight(bool on)
{
    record(on ? "backlight 1" : "backlight 0");
    return s_backlight_result;
}

void host_log(char level, const char *tag, const char *format, ...)
{
    size_t used = strlen(s_logs);
    used += (size_t)snprintf(s_logs + used, sizeof s_logs - used, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    used += (size_t)vsnprintf(s_logs + used, sizeof s_logs - used, format, arguments);
    va_end(arguments);
    snprintf(s_logs + used, sizeof s_logs - used, "\n");
}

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
