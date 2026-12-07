// What the screen shows, taken from the panel core in one go (with the panel lock held) so the UI
// draws it without the lock. Two models compare equal with memcmp() exactly when the screen would
// look the same (ui_model_take() clears the whole struct first).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "icons.h"
#include "panel_core.h"
#include "sdkconfig.h"

// A 16-byte label is UTF-8 here: a Latin-1 byte becomes 2 bytes
#define UI_LABEL_BYTES (2 * 16 + 1)
// Last poll within this time: the CLU link counts as online
#define UI_ONLINE_POLL_US 2000000

// Display sleep: dimmed once the core turns the display off (ProximityTimeout), blank
// UI_BLANK_AFTER_US later if blanking is on (menuconfig Display sleep); a touch or SwitchOnDisplay
// wakes it (the core). A Kconfig bool is undefined when off.
#ifdef CONFIG_PANEL_DISPLAY_BLANK
#define UI_BLANK_ENABLED  (CONFIG_PANEL_DISPLAY_BLANK)
#define UI_BLANK_AFTER_US (CONFIG_PANEL_DISPLAY_BLANK_AFTER_S * 1000000ll)
#else
#define UI_BLANK_ENABLED  0
#define UI_BLANK_AFTER_US 0ll
#endif
// Pixel shift while dimmed / blank: one 1-pixel step around a +-2 pixel square, at most every period
#define UI_PIXEL_SHIFT_PERIOD_US 120000000ull
// Press highlight: full while the field is held, fading out this long after the release (as the RP2350
// panel), in UI_GLOW_STEP steps: a redraw per step, not per refresh; a released monostable button's
// LED fades with it
#define UI_GLOW_FADE_US PANEL_RELEASE_FADE_US
#define UI_GLOW_FULL    255
#define UI_GLOW_STEP    32

typedef enum {
    UI_AWAKE = 0,
    UI_DIM,   // a dark layer over the screen: readable, the buttons work
    UI_BLANK, // backlight off; the waking touch is swallowed (touch.c)
} ui_sleep_t;

typedef enum {
    UI_LINK_WAITING = 0, // not addressed: waiting for the CLU
    UI_LINK_ADDRESSED,   // addressed, no poll lately
    UI_LINK_ONLINE,      // polled within UI_ONLINE_POLL_US
} ui_link_t;

typedef struct {
    char label[UI_LABEL_BYTES]; // valid UTF-8 (see ui_model_label)
    char icon[17];              // IconA / IconB file name for the button state, "" = none
    const icon_t *icon_image;   // its decoded icon, NULL: none (yet); set by ui.c (icons_find), not here
    uint32_t icon_id;           // icon_image's id: an icon loaded into a reused cache place is a change
    led_state_t led;            // flash phase resolved: LEDS_OFF, LEDS_GREEN or LEDS_RED
    uint8_t led_level;          // 255 lit; a released monostable button's green fades with the glow; 0 off
    bool locate;                // ButtonsLEDMode 1: dim location LED while the LED is off
    uint8_t glow;               // press highlight: UI_GLOW_FULL while held, then a multiple of UI_GLOW_STEP down to 0
} ui_slot_model_t;

typedef struct {
    ui_slot_model_t slot[PANEL_SLOTS]; // the page's 0 top-left .. 3 bottom-right, the side fields 4..7
    uint8_t page;                      // 1..PANEL_PAGES
    ui_link_t link;
    uint8_t address;
    uint32_t serial_number;
    bool has_temperature;
    int16_t temperature_deci; // 0.1 C
    uint8_t oled[OLED_W * OLED_H / 8]; // shown OLED content, 1 bpp, row-major, MSB = leftmost
    ui_sleep_t sleep;
    int8_t shift_x; // pixel shift of the whole screen (ui_model_shift)
    int8_t shift_y;
} ui_model_t;

// Where the pixel shift is: advanced by ui_model_shift(), kept across wake-ups.
typedef struct {
    uint64_t next_step_us; // no step before this time
    uint8_t steps;         // 0: not shifted yet
} ui_pixel_shift_t;

// Panel lock held.
void ui_model_take(ui_model_t *model, const panel_t *panel, uint64_t now_us);

// Display sleep phase now. Panel lock held.
ui_sleep_t ui_model_sleep(const panel_t *panel, uint64_t now_us);

// Sets model->shift_x / shift_y, one step further while the model is dimmed / blank and the period
// since the last step has passed.
void ui_model_shift(ui_model_t *model, ui_pixel_shift_t *shift, uint64_t now_us);

// Label bytes from the CLU as UTF-8 for the UI font: valid 2- and 3-byte UTF-8 is kept, any other
// byte >= 0x80 is Latin-1 (as panel_to_ascii reads it); 0x7f (the panel font's degree) becomes
// U+00B0. Code points the font lacks become '?': it has ASCII, Latin-1 and the Polish letters.
void ui_model_label(char destination[UI_LABEL_BYTES], const char *source);
