// Host tests for the screen (main/ui.c, included; main/ui_draw.c linked) rendered by the real LVGL into
// an 800x480 RGB565 frame, from the real UI model and panel core: start-up under the LVGL lock with
// the panel read under the panel lock, the RP2350 panel's look (dark dithered background, corner
// brackets with LED, location LED and press glow in the main area's corners and on the side fields,
// labels dim at rest and bright while held, the button icons (looked up every refresh, a side
// field's label one line under its icon), OLED dots
// with halo in the bezel, page pill and dots, link dot and status line), redraw only on a change, the
// refresh timer period, display sleep (dim layer, backlight, pixel shift). The LVGL port, the locks,
// the icon cache and the backlight are faked.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/ui.c"

#define FAKE_LOCK   ((SemaphoreHandle_t)0x10)
#define TEST_SERIAL 0x0f05e9cau // 252045770
#define NOW_US      100000000ll
#define WIDTH       UI_SCREEN_WIDTH
#define MAIN_RIGHT  (UI_MAIN_END - 1) // the main area's last column
#define HEIGHT      UI_SCREEN_HEIGHT
// Pixels on the bracket's horizontal arm, the LED centre (from the field's corner), the link dot centre
#define BRACKET_X   27
#define BRACKET_Y   14
#define LED_CENTRE  24
#define LINK_DOT_Y  (UI_STATUS_Y + 12)

static int failures;

// Direct mode: LVGL renders straight into this frame (stride = 800 pixels)
static uint16_t s_frame[WIDTH * HEIGHT] __attribute__((aligned(64)));
static char s_calls[512];
static bool s_panel_locked;
static int64_t s_now_us = NOW_US;
static panel_t s_test_panel;
static esp_err_t s_backlight_result = ESP_OK;
static char s_logs[256];
static const char *s_step_name; // the last step reported to loop_stats
static int64_t s_step_start_us;
static int s_steps;
static icon_t s_test_icon; // the fake cache's only icon, "bulb"
static bool s_test_icon_ready;
static int s_icon_lookups;
static bool s_icon_looked_up_locked;

static void test_start(void);
static void test_refresh_timer(void);
static void test_link_and_identity(void);
static void test_temperature(void);
static void test_corners(void);
static void test_icons(void);
static void test_monostable_led_fade(void);
static void test_oled(void);
static void test_pages(void);
static void test_redraw_only_on_change(void);
static void test_fonts_cover_labels(void);
static void test_sleep(void);
static void render(void);
static void set_oled_dot(int x, int y);
static bool bright(uint16_t pixel);
static bool accent(uint16_t pixel);
static bool dark(uint16_t pixel);
static int red_of(uint16_t pixel);
static int green_of(uint16_t pixel);
static int blue_of(uint16_t pixel);
static int block_blue(int32_t x, int32_t y);
static bool block_dithered(int32_t x, int32_t y);
static uint16_t pixel_at(int32_t x, int32_t y);
static bool text_color_near(const lv_obj_t *label, uint32_t color);
static bool label_is(const lv_obj_t *label, const char *text);
static bool coords_are(const lv_obj_t *object, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
static void record(const char *call);
static void check(const char *name, int condition);
static void on_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);

int main(void)
{
    lv_init();
    lv_display_t *display = lv_display_create(WIDTH, HEIGHT);
    lv_display_set_buffers(display, s_frame, NULL, sizeof s_frame, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, on_flush);
    panel_init(&s_test_panel, TEST_SERIAL);

    test_start();
    test_refresh_timer();
    test_link_and_identity();
    test_temperature();
    test_corners();
    test_icons();
    test_monostable_led_fade();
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
    check("start: dark screen, not white", dark(pixel_at(300, 60)) && dark(pixel_at(WIDTH / 2 - 20, HEIGHT - 1)));
    check("start: background lifted around the display (gradient)",
          block_blue(100, HEIGHT / 2 + 4) > block_blue(100, HEIGHT - 8));
    check("start: background dithered, no bands", block_dithered(100, 200));
    check("layout: one canvas over the whole screen", coords_are(s_ui.canvas, 0, 0, WIDTH - 1, HEIGHT - 1));
    const int32_t half_line = lv_font_get_line_height(LABEL_FONT) / 2;
    lv_area_t top_left;
    lv_area_t bottom_right;
    lv_obj_get_coords(s_ui.label[0], &top_left);
    lv_obj_get_coords(s_ui.label[3], &bottom_right);
    check("layout: labels after the bracket arm, towards the main area's middle, centred on the corner's text line",
          top_left.x1 == UI_MAIN_X + UI_LABEL_X && bottom_right.x2 == MAIN_RIGHT - UI_LABEL_X &&
              top_left.y1 == UI_LABEL_CENTRE_Y - half_line && bottom_right.y1 == HEIGHT - UI_LABEL_CENTRE_Y - half_line);
    lv_area_t first_side;
    lv_area_t last_side;
    lv_obj_get_coords(s_ui.label[PANEL_PAGE_SLOTS], &first_side);
    lv_obj_get_coords(s_ui.label[PANEL_SLOTS - 1], &last_side);
    check("layout: side fields square, 120x120, one under another on the right; the main area the rest",
          UI_SIDE_FIELD_SIZE == 120 && UI_MAIN_X == 0 && UI_MAIN_WIDTH == 680 && UI_SIDE_X == 680);
    check("layout: side labels under the bracket, 2 lines, centred between the insets, in each field",
          first_side.x1 == UI_SIDE_X + 2 + UI_CORNER_INSET && first_side.x2 == WIDTH - 1 - UI_CORNER_INSET &&
              first_side.y1 == UI_SIDE_LABEL_BOTTOM - 2 * lv_font_get_line_height(LABEL_FONT) &&
              first_side.y1 > UI_CORNER_INSET + 26 && first_side.y2 == UI_SIDE_LABEL_BOTTOM - 1 &&
              last_side.y2 == 3 * 120 + UI_SIDE_LABEL_BOTTOM - 1 &&
              lv_obj_get_style_text_align(s_ui.label[PANEL_PAGE_SLOTS], LV_PART_MAIN) == LV_TEXT_ALIGN_CENTER);
    check("layout: bezel around the OLED (its edge lighter than the dots' fill), in the main area's middle",
          blue_of(pixel_at(UI_BEZEL_X, HEIGHT / 2)) > blue_of(pixel_at(UI_BEZEL_X + 5, HEIGHT / 2)) &&
              UI_BEZEL_X - UI_MAIN_X == UI_MAIN_END - (UI_BEZEL_X + UI_BEZEL_WIDTH));
    check("layout: divider between the top and bottom quadrants, beside the bezel",
          blue_of(pixel_at(UI_MAIN_X + 4, HEIGHT / 2)) > blue_of(pixel_at(UI_MAIN_X + 4, HEIGHT / 2 + 4)));
    check("layout: divider between the left and right quadrants, in the corner bands",
          blue_of(pixel_at(UI_MAIN_CENTRE_X - 1, 8)) > blue_of(pixel_at(UI_MAIN_CENTRE_X - 5, 8)));
    check("layout: dividers between the side fields, on each one's last row",
          blue_of(pixel_at(WIDTH - 5, 119)) > blue_of(pixel_at(WIDTH - 5, 116)) &&
              blue_of(pixel_at(WIDTH - 5, 359)) > blue_of(pixel_at(WIDTH - 5, 356)));
    check("layout: divider between the side column and the main area",
          blue_of(pixel_at(UI_SIDE_X, 200)) > blue_of(pixel_at(UI_SIDE_X - 4, 200)));
    check("start: the SN shown while waiting for the CLU", label_is(s_ui.identity, "waiting for CLU  |  SN 252045770"));
    lv_area_t identity;
    lv_obj_get_coords(s_ui.identity, &identity);
    check("layout: status text after the link dot", identity.x1 == UI_STATUS_TEXT_X);
}

// The timer created by ui_start() (LVGL tick still 0): redraws after UI_REFRESH_MS, not before.
static void test_refresh_timer(void)
{
    strcpy(s_test_panel.label[0], "Salon");
    s_steps = 0;
    lv_tick_inc(UI_REFRESH_MS - 1);
    lv_timer_handler();
    check("timer: not before the period", label_is(s_ui.label[0], "") && s_steps == 0);
    lv_tick_inc(1);
    lv_timer_handler();
    check("timer: the panel state shown after UI_REFRESH_MS", label_is(s_ui.label[0], "Salon"));
    check("timer: the refresh reported as step 'ui'",
          s_steps == 1 && s_step_name && strcmp(s_step_name, "ui") == 0 && s_step_start_us == s_now_us);
    s_test_panel.label[0][0] = '\0';
}

static void test_link_and_identity(void)
{
    refresh();
    render();
    uint16_t dot = pixel_at(UI_LINK_DOT_X, LINK_DOT_Y);
    check("link: waiting for the CLU, grey dot", red_of(dot) < 12 && green_of(dot) < 30 && blue_of(dot) > 9);

    s_test_panel.address = 5;
    s_test_panel.last_poll_us = (uint64_t)(NOW_US - 1000000);
    refresh();
    render();
    dot = pixel_at(UI_LINK_DOT_X, LINK_DOT_Y);
    check("link: polled within 2 s, online, green dot, the address instead of the SN",
          green_of(dot) > 50 && red_of(dot) < 16 && label_is(s_ui.identity, "CLU  |  address 5"));
    check("link: the online dot glows",
          green_of(pixel_at(UI_LINK_DOT_X - 6, LINK_DOT_Y)) > green_of(pixel_at(UI_LINK_DOT_X - 10, LINK_DOT_Y)));

    s_test_panel.last_poll_us = (uint64_t)(NOW_US - 3000000);
    refresh();
    render();
    dot = pixel_at(UI_LINK_DOT_X, LINK_DOT_Y);
    check("link: addressed, no poll lately, amber",
          red_of(dot) > 28 && blue_of(dot) < 14 && label_is(s_ui.identity, "address 5, no polls"));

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
        {2150, "21.5\xc2\xb0" "C"},
        {2159, "21.5\xc2\xb0" "C"},
        {-50, "-0.5\xc2\xb0" "C"},
        {-1250, "-12.5\xc2\xb0" "C"},
        {0, "0.0\xc2\xb0" "C"},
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
    lv_area_t temperature;
    lv_obj_get_coords(s_ui.temperature, &temperature);
    check("temperature: at the status line's right end, the font has the degree sign",
          temperature.x2 == UI_STATUS_TEXT_END - 1 && lv_font_get_glyph_dsc(TEXT_FONT, &glyph, 0xb0, 0));
    s_test_panel.has_temperature = false;
}

// Bracket, LED, location LED, labels; the press glow and its fade (bottom-right held, bottom-left at
// rest for comparison: same rows). The side fields the same, from each field's top-right corner.
static void test_corners(void)
{
    const int32_t left_x = UI_MAIN_X; // the main area's left corners
    const int32_t held_side_top = 2 * 120; // side field 2 (slot 6)
    const int32_t side_bracket_x = WIDTH - 1 - BRACKET_X;
    const int32_t side_glow_x = WIDTH - 1 - 43;
    refresh();
    render();
    const int32_t held_bracket_x = MAIN_RIGHT - BRACKET_X;
    const int32_t held_bracket_y = HEIGHT - 1 - BRACKET_Y;
    const uint16_t rest_bracket = pixel_at(held_bracket_x, held_bracket_y);
    const int rest_side_blue = block_blue(side_glow_x, held_side_top + 60);
    check("corners: a faint bracket at rest",
          blue_of(pixel_at(left_x + BRACKET_X, BRACKET_Y)) > blue_of(pixel_at(left_x + BRACKET_X + 72, BRACKET_Y)) + 2 &&
              !accent(rest_bracket));
    check("corners: a side field's faint bracket at rest",
          blue_of(pixel_at(side_bracket_x, held_side_top + BRACKET_Y)) >
                  blue_of(pixel_at(side_bracket_x - 60, held_side_top + BRACKET_Y)) + 2 &&
              !accent(pixel_at(side_bracket_x, held_side_top + BRACKET_Y)));

    strcpy(s_test_panel.label[0], "Salon");
    strcpy(s_test_panel.label[3], "Kuchnia");
    strcpy(s_test_panel.label[12], "Brama");
    s_test_panel.led[0] = LEDS_GREEN;
    s_test_panel.led[1] = LEDS_RED;
    s_test_panel.led[2] = LEDS_OFF;
    s_test_panel.led[13] = LEDS_GREEN;
    s_test_panel.buttons_led_mode = 1;
    s_test_panel.slot_down[3] = true;
    s_test_panel.slot_down[6] = true;
    refresh();
    render();
    check("corners: labels of the page's buttons", label_is(s_ui.label[0], "Salon") &&
                                                       label_is(s_ui.label[3], "Kuchnia") &&
                                                       label_is(s_ui.label[1], ""));
    check("corners: the side fields' labels, buttons 12..15", label_is(s_ui.label[4], "Brama") &&
                                                                 label_is(s_ui.label[5], ""));
    uint16_t green_led = pixel_at(left_x + LED_CENTRE, LED_CENTRE);
    uint16_t red_led = pixel_at(MAIN_RIGHT - LED_CENTRE, LED_CENTRE);
    uint16_t locate_led = pixel_at(left_x + LED_CENTRE, HEIGHT - 1 - LED_CENTRE);
    uint16_t side_led = pixel_at(WIDTH - 1 - LED_CENTRE, 120 + LED_CENTRE);
    check("corners: green and red LEDs in the bracket's crook",
          green_of(green_led) > 50 && red_of(green_led) < 16 && red_of(red_led) > 28 && green_of(red_led) < 40);
    check("corners: a side field's LED in its bracket's crook", green_of(side_led) > 50 && red_of(side_led) < 16);
    check("corners: the LED's halo", green_of(pixel_at(left_x + LED_CENTRE + 10, LED_CENTRE)) >
                                         green_of(pixel_at(left_x + LED_CENTRE - 20, LED_CENTRE)));
    check("corners: an LED off shows the location LED (ButtonsLEDMode 1)", blue_of(locate_led) >= 7);

    check("corners: the held bracket lights up in the accent colour", accent(pixel_at(held_bracket_x, held_bracket_y)));
    // 40..43 px from the side edge, 60..63 px from the bottom edge
    const int32_t glow_y = HEIGHT - 1 - 63;
    int held_blue = block_blue(MAIN_RIGHT - 43, glow_y);
    int rest_blue = block_blue(left_x + 40, glow_y);
    check("corners: glow from the held corner", held_blue > rest_blue);
    check("corners: a held side field glows from its corner, its bracket in the accent colour",
          block_blue(side_glow_x, held_side_top + 60) > rest_side_blue &&
              accent(pixel_at(side_bracket_x, held_side_top + BRACKET_Y)));
    ui_rect_t side_box = ui_draw_corner(s_screen_pixels, 6, &s_ui.shown.slot[6]);
    check("corners: a side field's box ends before the divider to the main area",
          side_box.left == UI_SIDE_X + 2 && side_box.top == held_side_top && side_box.width == UI_SIDE_WIDTH - 2 &&
              side_box.height == UI_CORNER_HEIGHT);
    check("corners: the glow dithered, no bands", block_dithered(MAIN_RIGHT - 80, HEIGHT - 1 - 80));
    check("corners: held label bright and opaque, the others dim",
          text_color_near(s_ui.label[3], UI_COLOR_TEXT) &&
              lv_obj_get_style_text_opa(s_ui.label[3], LV_PART_MAIN) == LV_OPA_COVER &&
              text_color_near(s_ui.label[0], UI_COLOR_TEXT_DIM) &&
              lv_obj_get_style_text_opa(s_ui.label[0], LV_PART_MAIN) == UI_LABEL_REST_OPACITY);

    s_test_panel.slot_down[3] = false;
    s_test_panel.slot_down[6] = false;
    s_test_panel.slot_release_us[3] = NOW_US - UI_GLOW_FADE_US / 2;
    refresh();
    render();
    int fading_blue = block_blue(MAIN_RIGHT - 43, glow_y);
    check("corners: half way through the fade, a fainter glow", fading_blue < held_blue && fading_blue > rest_blue);

    s_test_panel.buttons_led_mode = 0;
    s_test_panel.slot_release_us[3] = NOW_US - UI_GLOW_FADE_US;
    refresh();
    render();
    check("corners: without location LEDs an LED off is not drawn",
          pixel_at(left_x + LED_CENTRE, HEIGHT - 1 - LED_CENTRE) == pixel_at(left_x + LED_CENTRE + 4, HEIGHT - 1 - LED_CENTRE));
    check("corners: faded out, the corner as at rest", pixel_at(held_bracket_x, held_bracket_y) == rest_bracket &&
                                                           text_color_near(s_ui.label[3], UI_COLOR_TEXT_DIM));
    s_test_panel.slot_release_us[3] = 0;
    for (int button = 0; button < PANEL_BUTTONS; button++) {
        s_test_panel.label[button][0] = '\0';
        s_test_panel.led[button] = LEDS_OFF;
    }
    s_test_panel.buttons_led_mode = 1;
}

// A released monostable button's green LED fades with the glow, over the location LED; full while held.
static void test_monostable_led_fade(void)
{
    const int32_t led_x = UI_MAIN_X + LED_CENTRE; // bottom-left: slot 2, button 2, LED off, location LEDs on
    const int32_t led_y = HEIGHT - 1 - LED_CENTRE;
    refresh();
    render();
    const uint16_t located = pixel_at(led_x, led_y);
    panel_touch(&s_test_panel, 2, true, NOW_US - 1000000);
    refresh();
    render();
    const uint16_t held = pixel_at(led_x, led_y);
    panel_touch(&s_test_panel, 2, false, NOW_US - UI_GLOW_FADE_US / 2);
    refresh();
    render();
    const uint16_t fading = pixel_at(led_x, led_y);
    check("monostable LED: full green while held, half way through the fade dimmer, still green",
          green_of(held) > 50 && green_of(fading) < green_of(held) && green_of(fading) > green_of(located) + 8);
    s_test_panel.slot_release_us[2] = NOW_US - UI_GLOW_FADE_US;
    refresh();
    render();
    check("monostable LED: faded out with the glow, the location LED again", pixel_at(led_x, led_y) == located);
    s_test_panel.slot_release_us[2] = 0;
    s_test_panel.monostable_led_until_us[2] = 0;
    refresh();
}

// A 20x10 icon, opaque red but its transparent first column, centred on its place: half way across
// a main area quadrant, 72 px from its top / bottom edge; at a side field's top-left (its 64x64 place
// 16 px from the field's left edge, 10 px from its top), the label then one line under it; without a
// label centred in the field (its place 29 px from the field's left edge, 27 px from its top).
static void test_icons(void)
{
    const int32_t side_label_left = UI_SIDE_X + 2 + UI_CORNER_INSET;
    const int32_t line_height = lv_font_get_line_height(LABEL_FONT);
    s_test_icon.id = 1;
    s_test_icon.image.width = 20;
    s_test_icon.image.height = 10;
    for (int i = 0; i < 20 * 10; i++) {
        s_test_icon.image.colors[i] = 0xf800;
        s_test_icon.image.alphas[i] = i % 20 == 0 ? 0 : 255;
    }
    strcpy(s_test_panel.icon_a[0], "bulb");
    strcpy(s_test_panel.icon_a[3], "bulb");
    strcpy(s_test_panel.icon_a[12], "bulb");
    strcpy(s_test_panel.label[12], "Brama");
    s_test_icon_ready = false;
    refresh();
    render();
    check("icons: none drawn while still loading", red_of(pixel_at(165, 70)) < 8 && red_of(pixel_at(725, 45)) < 8);

    s_test_icon_ready = true;
    s_icon_lookups = 0;
    s_icon_looked_up_locked = false;
    refresh();
    render();
    check("icons: looked up every refresh for every slot, outside the panel lock",
          s_icon_lookups == PANEL_SLOTS && !s_icon_looked_up_locked);
    check("icons: loaded meanwhile, drawn as they are (opaque pixels exact, not dithered)",
          pixel_at(161, 67) == 0xf800 && pixel_at(179, 76) == 0xf800 && pixel_at(165, 70) == 0xf800);
    check("icons: centred half way across the top-left quadrant, 72 px down; transparent pixels show the background",
          red_of(pixel_at(160, 70)) < 8 && red_of(pixel_at(180, 70)) < 8 && red_of(pixel_at(170, 66)) < 8 &&
              red_of(pixel_at(170, 77)) < 8);
    check("icons: mirrored place in the bottom-right quadrant, not the image",
          pixel_at(UI_MAIN_END - 170 + 9, HEIGHT - 72 - 5) == 0xf800 &&
              red_of(pixel_at(UI_MAIN_END - 170 - 10, HEIGHT - 72 - 3)) < 8);
    check("icons: a side field's at its top-left, centred on the 64x64 place",
          pixel_at(UI_SIDE_X + 16 + 22 + 1, 10 + 27) == 0xf800 && red_of(pixel_at(UI_SIDE_X + 16 + 22, 10 + 27)) < 8 &&
              pixel_at(UI_SIDE_X + 16 + 41, 10 + 36) == 0xf800);
    check("icons: a side field's label one line under its icon, the others 2 lines",
          coords_are(s_ui.label[PANEL_PAGE_SLOTS], side_label_left, UI_SIDE_LABEL_BOTTOM - line_height,
                     WIDTH - 1 - UI_CORNER_INSET, UI_SIDE_LABEL_BOTTOM - 1) &&
              coords_are(s_ui.label[PANEL_PAGE_SLOTS + 1], side_label_left, 120 + UI_SIDE_LABEL_BOTTOM - 2 * line_height,
                         WIDTH - 1 - UI_CORNER_INSET, 120 + UI_SIDE_LABEL_BOTTOM - 1) &&
              UI_SIDE_LABEL_BOTTOM - line_height >= UI_SIDE_ICON_TOP + PNG_ICON_SIZE);

    s_test_icon.id = 2; // the cache place reloaded with another icon
    for (int i = 0; i < 20 * 10; i++) {
        s_test_icon.image.colors[i] = 0x07e0;
    }
    refresh();
    render();
    check("icons: a new id is a change, drawn again", pixel_at(165, 70) == 0x07e0 && pixel_at(725, 45) == 0x07e0);

    s_test_panel.label[12][0] = '\0';
    refresh();
    render();
    check("icons: a side field without a label, its icon centred in the field",
          UI_SIDE_ICON_CENTRED_LEFT == 29 && UI_SIDE_ICON_CENTRED_TOP == 27 &&
              pixel_at(UI_SIDE_X + 29 + 22 + 1, 27 + 27) == 0x07e0 &&
              green_of(pixel_at(UI_SIDE_X + 29 + 22, 27 + 27)) < 16 &&
              pixel_at(UI_SIDE_X + 29 + 41, 27 + 36) == 0x07e0 && green_of(pixel_at(725, 45)) < 16);

    s_test_panel.icon_a[0][0] = '\0';
    s_test_panel.icon_a[3][0] = '\0';
    s_test_panel.icon_a[12][0] = '\0';
    refresh();
    render();
    check("icons: removed, the background again, the side label 2 lines",
          green_of(pixel_at(165, 70)) < 16 && green_of(pixel_at(725, 45)) < 16 &&
              coords_are(s_ui.label[PANEL_PAGE_SLOTS], side_label_left, UI_SIDE_LABEL_BOTTOM - 2 * line_height,
                         WIDTH - 1 - UI_CORNER_INSET, UI_SIDE_LABEL_BOTTOM - 1));
}

// Each panel pixel a 3x3 cell: lit, a bright 2x2 core with a halo in the gap; unlit, a dark core.
static void test_oled(void)
{
    memset(s_test_panel.oled_shown, 0, sizeof s_test_panel.oled_shown);
    set_oled_dot(0, 0);
    set_oled_dot(127, 63);
    set_oled_dot(9, 10);
    refresh();
    render();
    check("OLED: a lit pixel is a bright 2x2 core",
          bright(pixel_at(UI_OLED_X, UI_OLED_Y)) && bright(pixel_at(UI_OLED_X + 1, UI_OLED_Y + 1)));
    uint16_t halo = pixel_at(UI_OLED_X + 2, UI_OLED_Y);
    check("OLED: a halo in the gap after a lit core", !bright(halo) && blue_of(halo) > 6);
    check("OLED: an unlit pixel dark", dark(pixel_at(UI_OLED_X + 3, UI_OLED_Y)));
    check("OLED: corners and bit order (MSB leftmost, 16 bytes a row)",
          bright(pixel_at(UI_OLED_X + 381, UI_OLED_Y + 189)) && bright(pixel_at(UI_OLED_X + 27, UI_OLED_Y + 30)) &&
              dark(pixel_at(UI_OLED_X + 24, UI_OLED_Y + 30)) && dark(pixel_at(UI_OLED_X + 30, UI_OLED_Y + 30)));

    memset(s_test_panel.oled_shown, 0, sizeof s_test_panel.oled_shown);
    refresh();
    render();
    check("OLED: cleared", dark(pixel_at(UI_OLED_X, UI_OLED_Y)) && dark(pixel_at(UI_OLED_X + 381, UI_OLED_Y + 189)));
}

// 3 pages: a 22 px pill for the current one, 7 px dots, 10 px apart, centred over the OLED
// (x 312..367).
static void test_pages(void)
{
    const int32_t dots_centre_y = UI_DOTS_Y + UI_DOTS_HEIGHT / 2;
    s_test_panel.page = 2;
    refresh();
    render();
    check("pages: the current page a pill in the accent colour, the others grey dots",
          accent(pixel_at(340, dots_centre_y)) && !accent(pixel_at(315, dots_centre_y)) &&
              blue_of(pixel_at(315, dots_centre_y)) > 9 && !accent(pixel_at(364, dots_centre_y)) &&
              blue_of(pixel_at(364, dots_centre_y)) > 9);
    check("pages: nothing after the third", dark(pixel_at(374, dots_centre_y)));
    s_test_panel.page = 1;
    refresh();
    render();
    check("pages: the pill moves", accent(pixel_at(315, dots_centre_y)) && dark(pixel_at(342, dots_centre_y)));
}

// The model is compared with what is shown: an unchanged panel leaves the widgets alone, a region
// is drawn again only when it changed.
static void test_redraw_only_on_change(void)
{
    refresh();
    lv_label_set_text(s_ui.identity, "marker");
    s_calls[0] = '\0';
    refresh();
    check("redraw: same panel state, widgets untouched", label_is(s_ui.identity, "marker"));
    check("redraw: the panel still read under its lock", strcmp(s_calls, "panel lock; time; panel unlock; ") == 0);

    const uint32_t oled_origin = UI_OLED_Y * WIDTH + UI_OLED_X;
    const uint32_t corner_pixel = 60 * WIDTH + UI_MAIN_X + 100; // in the corner box (ui_draw.c)
    const uint32_t band_pixel = 60 * WIDTH + UI_MAIN_X + 210;   // beyond it and the icon's place: background only
    const uint32_t side_pixel = 60 * WIDTH + WIDTH - 1 - 100;   // in side field 0's corner box
    s_screen_pixels[oled_origin] = 0x1234;
    s_screen_pixels[corner_pixel] = 0x1234;
    s_screen_pixels[side_pixel] = 0x1234;
    s_test_panel.address = 7;
    refresh();
    check("redraw: changed state shown, the unchanged OLED and corners not drawn again",
          label_is(s_ui.identity, "address 7, no polls") && s_screen_pixels[oled_origin] == 0x1234 &&
              s_screen_pixels[corner_pixel] == 0x1234);
    s_screen_pixels[band_pixel] = 0x1234;
    set_oled_dot(0, 0);
    strcpy(s_test_panel.label[0], "x");
    refresh();
    check("redraw: changed OLED and corner drawn again, only the corner box and the icon's place (fast enough for the fade)",
          s_screen_pixels[oled_origin] != 0x1234 && s_screen_pixels[corner_pixel] != 0x1234 &&
              s_screen_pixels[band_pixel] == 0x1234);
    check("redraw: the unchanged side field not drawn again", s_screen_pixels[side_pixel] == 0x1234);
    strcpy(s_test_panel.label[12], "y");
    refresh();
    check("redraw: a changed side field drawn again", s_screen_pixels[side_pixel] != 0x1234);
    s_test_panel.label[12][0] = '\0';
    s_test_panel.label[0][0] = '\0';
    s_test_panel.address = 0;
    memset(s_test_panel.oled_shown, 0, sizeof s_test_panel.oled_shown);
    refresh();
}

// Every character ui_model_label() lets through (the rest becomes '?') has a glyph in the UI font:
// tools/gen_fonts.sh and font_has() in main/ui_model.c stay in step.
static void test_fonts_cover_labels(void)
{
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
        lv_font_glyph_dsc_t glyph;
        if (!lv_font_get_glyph_dsc(TEXT_FONT, &glyph, shown_code_point, 0) ||
            !lv_font_get_glyph_dsc(LABEL_FONT, &glyph, shown_code_point, 0)) {
            printf("     no glyph U+%04lx\n", (unsigned long)shown_code_point);
            missing++;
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
    uint16_t awake_pixel = pixel_at(WIDTH / 2, 4);
    s_test_panel.display_on = false;
    s_test_panel.display_off_us = NOW_US - 1000000;
    s_calls[0] = '\0';
    refresh();
    render();
    check("dim: the dark layer over the screen, the backlight left on",
          !lv_obj_is_hidden(s_ui.dim) && strstr(s_calls, "backlight") == NULL &&
              pixel_at(WIDTH / 2, 4) != awake_pixel);
    lv_area_t label;
    lv_obj_get_coords(s_ui.label[0], &label);
    check("dim: the whole screen shifted by the first pixel-shift step",
          coords_are(s_ui.canvas, -2, -2, WIDTH - 3, HEIGHT - 3) && label.x1 == UI_MAIN_X + UI_LABEL_X - 2);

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
              coords_are(s_ui.canvas, -2, -2, WIDTH - 3, HEIGHT - 3));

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

static void set_oled_dot(int x, int y)
{
    s_test_panel.oled_shown[y * (OLED_W / 8) + x / 8] |= (uint8_t)(0x80 >> (x % 8));
}

// RGB565 channels: red and blue 0..31, green 0..63
static bool bright(uint16_t pixel)
{
    return red_of(pixel) >= 28 && green_of(pixel) >= 56 && blue_of(pixel) >= 28;
}

static bool accent(uint16_t pixel)
{
    return blue_of(pixel) > 25 && red_of(pixel) < 12;
}

static bool dark(uint16_t pixel)
{
    return red_of(pixel) < 4 && green_of(pixel) < 8 && blue_of(pixel) < 8;
}

static int red_of(uint16_t pixel)
{
    return pixel >> 11;
}

static int green_of(uint16_t pixel)
{
    return pixel >> 5 & 0x3f;
}

static int blue_of(uint16_t pixel)
{
    return pixel & 0x1f;
}

// Sum of the blue levels of the 4x4 block from x, y (one dither cell): the colour under the dithering
static int block_blue(int32_t x, int32_t y)
{
    int sum = 0;
    for (int32_t row = y; row < y + 4; row++) {
        for (int32_t column = x; column < x + 4; column++) {
            sum += blue_of(pixel_at(column, row));
        }
    }
    return sum;
}

// The 4x4 block from x, y has more than one pixel value
static bool block_dithered(int32_t x, int32_t y)
{
    for (int32_t row = y; row < y + 4; row++) {
        for (int32_t column = x; column < x + 4; column++) {
            if (pixel_at(column, row) != pixel_at(x, y)) {
                return true;
            }
        }
    }
    return false;
}

static uint16_t pixel_at(int32_t x, int32_t y)
{
    return s_frame[y * WIDTH + x];
}

// lv_color_mix() rounds: within 2 of the colour in each channel
static bool text_color_near(const lv_obj_t *label, uint32_t color)
{
    lv_color_t shown = lv_obj_get_style_text_color(label, LV_PART_MAIN);
    lv_color_t expected = lv_color_hex(color);
    return abs(shown.red - expected.red) <= 2 && abs(shown.green - expected.green) <= 2 &&
           abs(shown.blue - expected.blue) <= 2;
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

const icon_t *icons_find(const char *name)
{
    s_icon_lookups++;
    s_icon_looked_up_locked |= s_panel_locked;
    return s_test_icon_ready && strcmp(name, "bulb") == 0 ? &s_test_icon : NULL;
}

void loop_stats_step_done(const char *step_name, int64_t step_start_us)
{
    s_step_name = step_name;
    s_step_start_us = step_start_us;
    s_steps++;
}
