// Host tests for the UI model (main/ui_model.c, included) with the real panel core: what each
// field shows on the current page (the side fields on every page), the press glow and its fade (a released
// monostable button's LED fading with it), LED flash phases, the CLU link state, temperature, OLED copy,
// and labels turned into UTF-8 for the UI font, display sleep phases (blanking on / off, menuconfig
// bound to a variable here), the pixel shift.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_blank_enabled = 1; // CONFIG_PANEL_DISPLAY_BLANK
#define CONFIG_PANEL_DISPLAY_BLANK s_blank_enabled

#include "../../main/ui_model.c"

#define TEST_SERIAL   0x0f05e737u
#define NOW_US        100000000ull
#define FLASH_PHASE_US 250000 // LED_FLASH_PHASE_US in panel_core.c

static int failures;

static void test_slots(panel_t *panel);
static void test_press_glow(panel_t *panel);
static void test_led_phases(panel_t *panel);
static void test_link(panel_t *panel);
static void test_status_and_oled(panel_t *panel);
static void test_equal_models_compare_equal(panel_t *panel);
static void test_labels(void);
static void test_sleep(panel_t *panel);
static void test_pixel_shift(void);
static void check_label(const char *name, const char *source, const char *expected);
static void check(const char *name, int condition);

int main(void)
{
    static panel_t test_panel;
    panel_init(&test_panel, TEST_SERIAL);

    test_slots(&test_panel);
    test_press_glow(&test_panel);
    test_led_phases(&test_panel);
    test_link(&test_panel);
    test_status_and_oled(&test_panel);
    test_equal_models_compare_equal(&test_panel);
    test_labels();
    test_sleep(&test_panel);
    test_pixel_shift();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_slots(panel_t *panel)
{
    static ui_model_t model;
    strcpy(panel->label[4], "Salon");
    strcpy(panel->label[7], "Kuchnia");
    strcpy(panel->icon_a[5], "bulb_off");
    strcpy(panel->icon_b[5], "bulb_on");
    strcpy(panel->label[12], "Brama");
    strcpy(panel->label[15], "Gara\xc5\xbc");
    panel->led[13] = LEDS_RED;
    panel->button_mode[5] = BUTTON_MODE_BISTABLE;
    panel->button_values = 1u << 5;
    panel->slot_down[3] = true;
    panel->buttons_led_mode = 1;
    panel->page = 2;
    ui_model_take(&model, panel, NOW_US);
    check("slots: page 2 shows buttons 4..7", model.page == 2 && strcmp(model.slot[0].label, "Salon") == 0 &&
                                                   strcmp(model.slot[3].label, "Kuchnia") == 0 &&
                                                   model.slot[1].label[0] == '\0');
    check("slots: a bistable ON button shows IconB and a green LED",
          strcmp(model.slot[1].icon, "bulb_on") == 0 && model.slot[1].led == LEDS_GREEN && model.slot[0].led == LEDS_OFF);
    check("slots: pressed field, location LEDs", model.slot[3].glow == UI_GLOW_FULL && model.slot[0].glow == 0 &&
                                                     model.slot[0].locate && model.slot[3].locate);
    check("slots: the side fields show buttons 12..15", strcmp(model.slot[4].label, "Brama") == 0 &&
                                                            strcmp(model.slot[7].label, "Gara\xc5\xbc") == 0 &&
                                                            model.slot[5].led == LEDS_RED && model.slot[6].locate);
    panel->page = 3;
    ui_model_take(&model, panel, NOW_US);
    check("slots: the side fields the same on another page",
          strcmp(model.slot[4].label, "Brama") == 0 && model.slot[0].label[0] == '\0');
    panel->page = 2;

    panel->button_values = 0;
    panel->slot_down[3] = false;
    panel->buttons_led_mode = 0;
    ui_model_take(&model, panel, NOW_US);
    check("slots: OFF shows IconA, no location LEDs",
          strcmp(model.slot[1].icon, "bulb_off") == 0 && model.slot[1].led == LEDS_OFF && !model.slot[0].locate);
    panel->page = 1;
    panel->label[12][0] = panel->label[15][0] = '\0';
    panel->led[13] = LEDS_OFF;
}

// Full while held (by a field or the board); after the release down in UI_GLOW_STEP steps to 0 at
// UI_GLOW_FADE_US. A tap that no model saw held still fades from its release time.
static void test_press_glow(panel_t *panel)
{
    static ui_model_t model;
    ui_model_take(&model, panel, NOW_US);
    check("glow: never released, none", model.slot[1].glow == 0);

    panel_touch(panel, 1, true, NOW_US);
    ui_model_take(&model, panel, NOW_US);
    check("monostable LED: green, full while held", model.slot[1].led == LEDS_GREEN && model.slot[1].led_level == 255);
    panel_touch(panel, 1, false, NOW_US + 30000);
    ui_model_take(&model, panel, NOW_US + 30000);
    check("glow: a tap fades from its release, one step down at once", model.slot[1].glow == UI_GLOW_FULL / UI_GLOW_STEP * UI_GLOW_STEP);
    check("monostable LED: released, green fading with the glow",
          model.slot[1].led == LEDS_GREEN && model.slot[1].led_level == model.slot[1].glow);
    ui_model_take(&model, panel, NOW_US + 30000 + UI_GLOW_FADE_US / 2);
    check("glow: half way through the fade, half (a whole step)",
          model.slot[1].glow == 128 && model.slot[1].led_level == 128);
    ui_model_take(&model, panel, NOW_US + 30000 + UI_GLOW_FADE_US - 1);
    check("glow: last moment of the fade, the lowest step gone", model.slot[1].glow == 0);
    check("monostable LED: off with the glow's last step, before the core's time is over",
          model.slot[1].led == LEDS_OFF && model.slot[1].led_level == 0 &&
              panel_slot_led(panel, 1, NOW_US + 30000 + UI_GLOW_FADE_US - 1) == LEDS_GREEN);
    panel->led[1] = LEDS_GREEN;
    ui_model_take(&model, panel, NOW_US + 30000 + UI_GLOW_FADE_US / 2);
    check("LED set by the CLU: full while the glow fades", model.slot[1].led == LEDS_GREEN && model.slot[1].led_level == 255);
    panel->led[1] = LEDS_OFF;
    ui_model_take(&model, panel, NOW_US + 30000 + UI_GLOW_FADE_US);
    check("glow: gone after the fade", model.slot[1].glow == 0 && model.slot[0].glow == 0);

    int steps_seen = 0;
    uint8_t last_glow = UI_GLOW_FULL;
    for (uint64_t since_us = 0; since_us <= UI_GLOW_FADE_US; since_us += 1000) {
        ui_model_take(&model, panel, NOW_US + 30000 + since_us);
        steps_seen += model.slot[1].glow != last_glow;
        last_glow = model.slot[1].glow;
    }
    check("glow: 8 steps down from full (a redraw each, not each refresh)", steps_seen == 8);

    uint64_t held_us = NOW_US + 10000000;
    panel_button_hold(panel, 1, true, held_us);
    ui_model_take(&model, panel, held_us + 2000000);
    check("glow: full while the board holds the field's button (a palm)",
          model.slot[1].glow == UI_GLOW_FULL && model.slot[0].glow == 0);
    panel_button_hold(panel, 1, false, held_us + 2000000);
    ui_model_take(&model, panel, held_us + 2000000);
    check("glow: fades from the board's release", model.slot[1].glow == UI_GLOW_FULL / UI_GLOW_STEP * UI_GLOW_STEP);
}

static void test_led_phases(panel_t *panel)
{
    static ui_model_t model;
    panel->led[2] = LEDS_FLASH_RED;
    panel->led_flash_until_us[2] = NOW_US + FLASH_PHASE_US / 2;
    ui_model_take(&model, panel, NOW_US);
    check("LED: flash phase lit, full", model.slot[2].led == LEDS_RED && model.slot[2].led_level == 255);
    panel->led_flash_until_us[2] = NOW_US + FLASH_PHASE_US + FLASH_PHASE_US / 2;
    ui_model_take(&model, panel, NOW_US);
    check("LED: flash phase dark", model.slot[2].led == LEDS_OFF && model.slot[2].led_level == 0);
    panel->led[2] = LEDS_OFF;
}

static void test_link(panel_t *panel)
{
    static ui_model_t model;
    panel->address = 0;
    ui_model_take(&model, panel, NOW_US);
    check("link: not addressed -> waiting", model.link == UI_LINK_WAITING && model.address == 0);

    panel->address = 0x12;
    panel->last_poll_us = 0;
    ui_model_take(&model, panel, NOW_US);
    check("link: addressed, never polled", model.link == UI_LINK_ADDRESSED && model.address == 0x12);

    panel->last_poll_us = NOW_US - UI_ONLINE_POLL_US + 1;
    ui_model_take(&model, panel, NOW_US);
    check("link: polled within 2 s -> online", model.link == UI_LINK_ONLINE);

    panel->last_poll_us = NOW_US - UI_ONLINE_POLL_US;
    ui_model_take(&model, panel, NOW_US);
    check("link: last poll 2 s ago -> addressed", model.link == UI_LINK_ADDRESSED);

    panel->last_poll_us = NOW_US + 500; // stamped after the caller read the clock
    ui_model_take(&model, panel, NOW_US);
    check("link: poll stamped after now -> online", model.link == UI_LINK_ONLINE);
    panel->address = 0;
    panel->last_poll_us = 0;
}

static void test_status_and_oled(panel_t *panel)
{
    static ui_model_t model;
    panel->has_temperature = true;
    panel->temperature_centi = -1234;
    panel->oled_shown[0] = 0x80;
    panel->oled_shown[sizeof panel->oled_shown - 1] = 0x01;
    ui_model_take(&model, panel, NOW_US);
    check("status: SN, temperature in 0.1 C (truncated toward zero)",
          model.serial_number == TEST_SERIAL && model.has_temperature && model.temperature_deci == -123);
    check("OLED: shown buffer copied", memcmp(model.oled, panel->oled_shown, sizeof model.oled) == 0 &&
                                           model.oled[0] == 0x80 && model.oled[sizeof model.oled - 1] == 0x01);
    panel->has_temperature = false;
    panel->oled_shown[0] = 0;
    panel->oled_shown[sizeof panel->oled_shown - 1] = 0;
}

// The UI redraws on memcmp() != 0: the same state must give byte-identical models (padding and
// unused label bytes included), a visible change a different one.
static void test_equal_models_compare_equal(panel_t *panel)
{
    static ui_model_t first, second;
    memset(&second, 0xa5, sizeof second);
    memset(panel->label[0], 0, sizeof panel->label[0]);
    strcpy(panel->label[0], "x");
    ui_model_take(&first, panel, NOW_US);
    strcpy(panel->label[0], "Długa etykieta");
    strcpy(panel->label[0], "x"); // the longer label's bytes stay after the NUL
    ui_model_take(&second, panel, NOW_US);
    check("model: same state, identical bytes", memcmp(&first, &second, sizeof first) == 0);
    panel->slot_down[0] = true;
    ui_model_take(&second, panel, NOW_US);
    check("model: a press changes it", memcmp(&first, &second, sizeof first) != 0);
    panel->slot_down[0] = false;
}

static void test_labels(void)
{
    check_label("label: ASCII kept", "Light 1", "Light 1");
    check_label("label: Polish UTF-8 kept", "Łazienka źółć", "Łazienka źółć");
    check_label("label: Latin-1 byte -> UTF-8", "Caf\xe9", "Café");
    check_label("label: panel degree 0x7f -> °", "21\x7f" "C", "21°C");
    check_label("label: Latin-1 degree 0xb0 -> °", "21\xb0" "C", "21°C");
    check_label("label: UTF-8 degree kept", "21°C", "21°C");
    check_label("label: control characters -> ?", "a\tb\x01", "a?b?");
    check_label("label: code point outside the font -> ?", "\xe2\x82\xac 5", "? 5"); // €
    check_label("label: lone continuation byte is Latin-1", "a\x80" "b", "a?b"); // U+0080: C1 control
    check_label("label: overlong NUL -> ?", "\xc0\x80" "x", "?x");
    check_label("label: truncated sequence at the end", "ab\xc5", "abÅ");
    check_label("label: 4-byte UTF-8 read as Latin-1 bytes", "\xf0\x9f\x98\x80", "ð???");

    char sixteen_latin1[17];
    memset(sixteen_latin1, 0xe9, 16);
    sixteen_latin1[16] = '\0';
    char expected[33] = "";
    for (int i = 0; i < 16; i++) {
        strcat(expected, "é");
    }
    check_label("label: 16 Latin-1 bytes fit (32 bytes of UTF-8)", sixteen_latin1, expected);
}

// Awake while the core has the display on; dimmed when it goes off, blank 10 s later.
static void test_sleep(panel_t *panel)
{
    static ui_model_t model;
    panel->display_on = true;
    panel->display_off_us = 0;
    ui_model_take(&model, panel, NOW_US);
    check("sleep: awake while the display is on", model.sleep == UI_AWAKE);
    panel->display_on = false;
    panel->display_off_us = NOW_US;
    ui_model_take(&model, panel, NOW_US);
    check("sleep: dimmed when the display goes off", model.sleep == UI_DIM);
    check("sleep: still dimmed just before 10 s", ui_model_sleep(panel, NOW_US + UI_BLANK_AFTER_US - 1) == UI_DIM);
    check("sleep: blank after 10 s", ui_model_sleep(panel, NOW_US + UI_BLANK_AFTER_US) == UI_BLANK);
    panel->display_on = true;
    check("sleep: awake again once the core wakes the display",
          ui_model_sleep(panel, NOW_US + UI_BLANK_AFTER_US) == UI_AWAKE);
    panel->display_on = false;
    s_blank_enabled = 0;
    check("sleep: blanking off in menuconfig, dimmed for good",
          ui_model_sleep(panel, NOW_US + 3600ull * 1000000) == UI_DIM);
    s_blank_enabled = 1;
    panel->display_on = true;
}

// One step along the square per period while asleep, none while awake; kept across wake-ups; the
// path wraps around after 16 steps.
static void test_pixel_shift(void)
{
    ui_pixel_shift_t shift = {0};
    ui_model_t model = {.sleep = UI_AWAKE};
    uint64_t now = NOW_US;
    ui_model_shift(&model, &shift, now);
    check("shift: none while awake", model.shift_x == 0 && model.shift_y == 0 && shift.steps == 0);
    model.sleep = UI_DIM;
    ui_model_shift(&model, &shift, now);
    check("shift: first step as the display dims", model.shift_x == -2 && model.shift_y == -2);
    ui_model_shift(&model, &shift, now + UI_PIXEL_SHIFT_PERIOD_US - 1);
    check("shift: no step before 2 min", model.shift_x == -2 && model.shift_y == -2);
    model.sleep = UI_BLANK;
    ui_model_shift(&model, &shift, now + UI_PIXEL_SHIFT_PERIOD_US);
    check("shift: 1 pixel on after 2 min, also while blank", model.shift_x == -1 && model.shift_y == -2);
    model.sleep = UI_AWAKE;
    ui_model_shift(&model, &shift, now + 10 * UI_PIXEL_SHIFT_PERIOD_US);
    check("shift: kept while awake, no step", model.shift_x == -1 && model.shift_y == -2 && shift.steps == 2);
    model.sleep = UI_DIM;
    int moved_one_pixel = 1;
    int previous_x = model.shift_x, previous_y = model.shift_y;
    for (int step = 3; step <= 18; step++) {
        now += 20 * UI_PIXEL_SHIFT_PERIOD_US;
        ui_model_shift(&model, &shift, now);
        moved_one_pixel = moved_one_pixel && abs(model.shift_x - previous_x) + abs(model.shift_y - previous_y) == 1 &&
                          abs(model.shift_x) <= 2 && abs(model.shift_y) <= 2;
        previous_x = model.shift_x;
        previous_y = model.shift_y;
    }
    check("shift: every step 1 pixel, within +-2, around the square and on (wraps after 16)",
          moved_one_pixel && model.shift_x == -1 && model.shift_y == -2);
}

static void check_label(const char *name, const char *source, const char *expected)
{
    char label[UI_LABEL_BYTES];
    ui_model_label(label, source);
    if (strcmp(label, expected) != 0) {
        printf("     got \"%s\", expected \"%s\"\n", label, expected);
    }
    check(name, strcmp(label, expected) == 0);
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}
