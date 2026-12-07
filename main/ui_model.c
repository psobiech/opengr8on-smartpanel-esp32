#include "ui_model.h"

#include <stdio.h>
#include <string.h>

static uint8_t press_glow(const panel_t *panel, int slot, uint64_t now_us);
static uint32_t next_code_point(const unsigned char **input);
static bool font_has(uint32_t code_point);
static size_t put_utf8(char *destination, uint32_t code_point);

void ui_model_take(ui_model_t *model, const panel_t *panel, uint64_t now_us)
{
    memset(model, 0, sizeof *model);
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        ui_slot_model_t *slot_model = &model->slot[slot];
        int button = panel_slot_button(panel, slot);
        ui_model_label(slot_model->label, panel->label[button]);
        snprintf(slot_model->icon, sizeof slot_model->icon, "%s", panel_slot_icon(panel, slot));
        slot_model->locate = panel->buttons_led_mode == 1;
        slot_model->glow = press_glow(panel, slot, now_us);
        slot_model->led = panel_slot_led(panel, slot, now_us);
        slot_model->led_level = slot_model->led == LEDS_OFF ? 0 : 255;
        if (panel_slot_led_fading(panel, slot, now_us)) {
            slot_model->led_level = slot_model->glow;
            slot_model->led = slot_model->glow ? LEDS_GREEN : LEDS_OFF; // the last glow step gone: off
        }
    }
    model->page = panel->page;
    model->address = panel->address;
    model->serial_number = panel->serial_number;
    if (!panel->address) {
        model->link = UI_LINK_WAITING;
    } else if (panel->last_poll_us && (int64_t)(now_us - panel->last_poll_us) < UI_ONLINE_POLL_US) {
        model->link = UI_LINK_ONLINE;
    } else {
        model->link = UI_LINK_ADDRESSED;
    }
    model->has_temperature = panel->has_temperature;
    model->temperature_deci = (int16_t)(panel->temperature_centi / 10);
    memcpy(model->oled, panel->oled_shown, sizeof model->oled);
    model->sleep = ui_model_sleep(panel, now_us);
}

// Full while the field, or the board (panel_button_hold), holds its button. A tap shorter than a
// refresh is still seen: the fade starts at the release time.
static uint8_t press_glow(const panel_t *panel, int slot, uint64_t now_us)
{
    if (panel->slot_down[slot] || ((panel->held_buttons >> panel_slot_button(panel, slot)) & 1)) {
        return UI_GLOW_FULL;
    }
    uint64_t released_us = panel->slot_release_us[slot];
    if (!released_us || now_us - released_us >= UI_GLOW_FADE_US) {
        return 0;
    }
    int glow = UI_GLOW_FULL - (int)((now_us - released_us) * UI_GLOW_FULL / UI_GLOW_FADE_US);
    return (uint8_t)(glow / UI_GLOW_STEP * UI_GLOW_STEP);
}

ui_sleep_t ui_model_sleep(const panel_t *panel, uint64_t now_us)
{
    if (panel->display_on) {
        return UI_AWAKE;
    }
    return UI_BLANK_ENABLED && (int64_t)(now_us - panel->display_off_us) >= UI_BLANK_AFTER_US ? UI_BLANK : UI_DIM;
}

// The path around the square, 1 pixel per step (as the RP2350 panel); the first step leaves the
// unshifted position.
void ui_model_shift(ui_model_t *model, ui_pixel_shift_t *shift, uint64_t now_us)
{
    static const int8_t path[][2] = {
        {-2, -2}, {-1, -2}, {0, -2}, {1, -2}, {2, -2}, {2, -1}, {2, 0},   {2, 1},
        {2, 2},   {1, 2},   {0, 2},  {-1, 2}, {-2, 2}, {-2, 1}, {-2, 0}, {-2, -1},
    };
    const size_t path_length = sizeof path / sizeof path[0];
    if (model->sleep != UI_AWAKE && now_us >= shift->next_step_us) {
        shift->next_step_us = now_us + UI_PIXEL_SHIFT_PERIOD_US;
        shift->steps = (uint8_t)(shift->steps % path_length + 1); // 1..path_length
    }
    model->shift_x = shift->steps ? path[shift->steps - 1][0] : 0;
    model->shift_y = shift->steps ? path[shift->steps - 1][1] : 0;
}

// Each input byte gives at most 2 output bytes: a 16-byte label always fits UI_LABEL_BYTES.
void ui_model_label(char destination[UI_LABEL_BYTES], const char *source)
{
    const unsigned char *input = (const unsigned char *)source;
    size_t length = 0;
    while (*input && length + 2 < UI_LABEL_BYTES) {
        uint32_t code_point = next_code_point(&input);
        if (code_point == 0x7f) {
            code_point = 0xb0; // the panel font's degree sign
        }
        length += put_utf8(destination + length, font_has(code_point) ? code_point : '?');
    }
    destination[length] = '\0';
}

// As panel_to_ascii(): a valid 2- or 3-byte UTF-8 sequence, else one Latin-1 byte.
static uint32_t next_code_point(const unsigned char **input)
{
    const unsigned char *bytes = *input;
    if ((bytes[0] & 0xe0) == 0xc0 && (bytes[1] & 0xc0) == 0x80) {
        *input += 2;
        return (uint32_t)(bytes[0] & 0x1f) << 6 | (bytes[1] & 0x3f);
    }
    if ((bytes[0] & 0xf0) == 0xe0 && (bytes[1] & 0xc0) == 0x80 && (bytes[2] & 0xc0) == 0x80) {
        *input += 3;
        return (uint32_t)(bytes[0] & 0x0f) << 12 | (uint32_t)(bytes[1] & 0x3f) << 6 | (bytes[2] & 0x3f);
    }
    *input += 1;
    return bytes[0];
}

static bool font_has(uint32_t code_point)
{
    static const uint16_t polish_letters[] = {0x104, 0x105, 0x106, 0x107, 0x118, 0x119, 0x141, 0x142, 0x143,
                                              0x144, 0x15a, 0x15b, 0x179, 0x17a, 0x17b, 0x17c};
    if ((code_point >= 0x20 && code_point < 0x7f) || (code_point >= 0xa0 && code_point <= 0xff)) {
        return true;
    }
    for (size_t i = 0; i < sizeof polish_letters / sizeof polish_letters[0]; i++) {
        if (polish_letters[i] == code_point) {
            return true;
        }
    }
    return false;
}

// Code points up to U+07FF (all font_has() accepts): 1 or 2 bytes.
static size_t put_utf8(char *destination, uint32_t code_point)
{
    if (code_point < 0x80) {
        destination[0] = (char)code_point;
        return 1;
    }
    destination[0] = (char)(0xc0 | code_point >> 6);
    destination[1] = (char)(0x80 | (code_point & 0x3f));
    return 2;
}
