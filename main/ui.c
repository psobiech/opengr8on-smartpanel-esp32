// The screen on LVGL, designed for 800x480 (layout as the RP2350 panel, FEATURES.md "Ekran"): the 4
// button fields are the screen's quadrants, label and LED in the outer corner; the 128x64 "OLED" sits
// 3x scaled in the middle over them, the page dots above it, the status bar below it. Built once;
// afterwards only the widgets' content changes. Display sleep (ui_model.h): a dark layer over it all
// while dimmed, the backlight off while blank, the whole screen shifted by a few pixels meanwhile.
// The UI owns the backlight: on with the first frame. Everything here runs with the LVGL lock held:
// ui_start() takes it, the refresh timer runs in the LVGL task, which holds it. The panel lock is
// taken inside the LVGL lock, never the other way round (the bus task takes only the panel lock), so
// the two cannot deadlock.
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "ui_model.h"

#define SCREEN_WIDTH  DISPLAY_H_RES
#define SCREEN_HEIGHT DISPLAY_V_RES

#define FIELD_GAP     8
#define FIELD_COLUMNS 2
#define FIELD_WIDTH   ((SCREEN_WIDTH - (FIELD_COLUMNS + 1) * FIELD_GAP) / FIELD_COLUMNS)
#define FIELD_HEIGHT  ((SCREEN_HEIGHT - 3 * FIELD_GAP) / 2)
#define FIELD_RADIUS  12
#define CORNER_MARGIN 16 // LED from the field's outer corner
#define LED_SIZE      20
#define LED_LABEL_GAP 12
#define LABEL_WIDTH   300 // one line, "..." when longer

// OLED: each panel pixel is a 3x3 cell, a 2x2 dot and a 1-pixel gap (dot-matrix look)
#define OLED_SCALE  UI_OLED_SCALE
#define OLED_DOT    2
#define OLED_WIDTH  UI_OLED_WIDTH
#define OLED_HEIGHT UI_OLED_HEIGHT
#define OLED_X      ((SCREEN_WIDTH - OLED_WIDTH) / 2)
#define OLED_Y      ((SCREEN_HEIGHT - OLED_HEIGHT) / 2)

#define PAGE_DOT_SIZE    10
#define PAGE_DOT_SPACING 20 // centre to centre
#define PAGE_DOTS_GAP    12 // between the dots and the OLED

#define STATUS_BAR_GAP     8 // between the OLED and the status bar
#define STATUS_BAR_HEIGHT  36
#define STATUS_BAR_PADDING 12
#define STATUS_BAR_RADIUS  8
#define LINK_DOT_SIZE      12
#define LINK_DOT_GAP       8

#define COLOR_SCREEN          0x101418
#define COLOR_STATUS_BAR      0x1c2128
#define COLOR_FIELD           0x252b33
#define COLOR_FIELD_PRESSED   0x3a4450
#define COLOR_TEXT            0xe8eaed
#define COLOR_GREEN           0x22c55e
#define COLOR_RED             0xef4444
#define COLOR_AMBER           0xf59e0b
#define COLOR_GREY            0x9ca3af
#define COLOR_LOCATE          0x4b5563 // dim LED: where the field is in the dark (ButtonsLEDMode 1)
#define COLOR_OLED_BACKGROUND 0x000000
#define COLOR_OLED_LIT        0xd8f3ff
#define COLOR_OLED_UNLIT      0x10181f // an unlit dot, faintly visible as on a real OLED's grid
#define COLOR_PAGE_DOT        0x4b5563
#define COLOR_PAGE_DOT_ACTIVE 0xe8eaed
#define COLOR_DIM             0x000000
#define DIM_OPACITY           (CONFIG_PANEL_DISPLAY_DIM_PERCENT * LV_OPA_COVER / 100) // menuconfig Display sleep

// Montserrat with ASCII, Latin-1 and the Polish letters (tools/gen_fonts.sh): what ui_model_label()
// lets through
LV_FONT_DECLARE(ui_font_montserrat_20)
LV_FONT_DECLARE(ui_font_montserrat_28)
#define STATUS_FONT (&ui_font_montserrat_20)
#define LABEL_FONT  (&ui_font_montserrat_28)

typedef struct {
    lv_obj_t *background;
    lv_obj_t *label;
    lv_obj_t *led;
} ui_field_t;

static struct {
    panel_t *panel;
    SemaphoreHandle_t panel_lock;
    ui_model_t taken; // static, not on the LVGL task's stack: the OLED copy alone is 1 KB
    ui_model_t shown;
    bool drawn;
    ui_pixel_shift_t pixel_shift;
    lv_obj_t *root; // everything but the dim layer: moved by the pixel shift
    lv_obj_t *dim;
    lv_obj_t *link;
    lv_obj_t *identity;
    lv_obj_t *temperature;
    lv_obj_t *oled;
    lv_obj_t *page_dot[PANEL_PAGES];
    ui_field_t field[PANEL_SLOTS];
} s_ui;

// The OLED canvas' pixels (RGB565, 144 KB): in PSRAM (CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY)
static EXT_RAM_BSS_ATTR uint16_t s_oled_pixels[OLED_WIDTH * OLED_HEIGHT] __attribute__((aligned(64)));

static const char *TAG = "ui";

static void build_field(lv_obj_t *parent, int slot);
static void build_oled(lv_obj_t *parent);
static void build_page_dots(lv_obj_t *parent);
static void build_status_bar(lv_obj_t *parent);
static lv_obj_t *create_box(lv_obj_t *parent, uint32_t color, int32_t radius);
static lv_obj_t *create_label(lv_obj_t *parent, const lv_font_t *font);
static void on_refresh_timer(lv_timer_t *timer);
static void refresh(void);
static void show(const ui_model_t *model);
static void show_field(ui_field_t *field, const ui_slot_model_t *slot_model);
static void show_oled(const uint8_t *oled);
static void show_page(uint8_t page);
static void show_status(const ui_model_t *model);
static void show_sleep(const ui_model_t *model);

void ui_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    s_ui.panel = panel;
    s_ui.panel_lock = panel_lock;
    lvgl_port_lock(0); // 0: wait as long as it takes
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_scrollable(screen, false);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_SCREEN), LV_PART_MAIN);
    s_ui.root = create_box(screen, COLOR_SCREEN, 0);
    lv_obj_set_size(s_ui.root, SCREEN_WIDTH, SCREEN_HEIGHT);
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        build_field(s_ui.root, slot);
    }
    build_oled(s_ui.root); // over the fields' inner corners
    build_page_dots(s_ui.root);
    build_status_bar(s_ui.root);
    s_ui.dim = create_box(screen, COLOR_DIM, 0);
    lv_obj_set_size(s_ui.dim, SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_obj_set_style_bg_opa(s_ui.dim, DIM_OPACITY, LV_PART_MAIN);
    lv_obj_set_hidden(s_ui.dim, true);
    refresh();
    lv_timer_create(on_refresh_timer, UI_REFRESH_MS, NULL);
    lvgl_port_unlock();
}

// Slot 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right. The LED in the outer corner, the
// label next to it towards the middle.
static void build_field(lv_obj_t *parent, int slot)
{
    static const lv_align_t corners[PANEL_SLOTS] = {LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_RIGHT, LV_ALIGN_BOTTOM_LEFT,
                                                    LV_ALIGN_BOTTOM_RIGHT};
    ui_field_t *field = &s_ui.field[slot];
    int column = slot % FIELD_COLUMNS;
    int row = slot / FIELD_COLUMNS;
    bool right = column == 1;
    bool bottom = row == 1;
    field->background = create_box(parent, COLOR_FIELD, FIELD_RADIUS);
    lv_obj_set_size(field->background, FIELD_WIDTH, FIELD_HEIGHT);
    lv_obj_set_pos(field->background, FIELD_GAP + column * (FIELD_WIDTH + FIELD_GAP),
                   FIELD_GAP + row * (FIELD_HEIGHT + FIELD_GAP));

    field->led = create_box(field->background, COLOR_LOCATE, LV_RADIUS_CIRCLE);
    lv_obj_set_size(field->led, LED_SIZE, LED_SIZE);
    lv_obj_align(field->led, corners[slot], right ? -CORNER_MARGIN : CORNER_MARGIN,
                 bottom ? -CORNER_MARGIN : CORNER_MARGIN);

    field->label = create_label(field->background, LABEL_FONT);
    lv_obj_set_width(field->label, LABEL_WIDTH);
    lv_label_set_long_mode(field->label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(field->label, right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    lv_obj_align_to(field->label, field->led, right ? LV_ALIGN_OUT_LEFT_MID : LV_ALIGN_OUT_RIGHT_MID,
                    right ? -LED_LABEL_GAP : LED_LABEL_GAP, 0);
}

static void build_oled(lv_obj_t *parent)
{
    s_ui.oled = lv_canvas_create(parent);
    lv_canvas_set_buffer(s_ui.oled, s_oled_pixels, OLED_WIDTH, OLED_HEIGHT, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_ui.oled, OLED_X, OLED_Y);
}

// One dot per page, centred above the OLED.
static void build_page_dots(lv_obj_t *parent)
{
    int32_t row_width = (PANEL_PAGES - 1) * PAGE_DOT_SPACING + PAGE_DOT_SIZE;
    for (int page = 0; page < PANEL_PAGES; page++) {
        lv_obj_t *dot = create_box(parent, COLOR_PAGE_DOT, LV_RADIUS_CIRCLE);
        lv_obj_set_size(dot, PAGE_DOT_SIZE, PAGE_DOT_SIZE);
        lv_obj_set_pos(dot, (SCREEN_WIDTH - row_width) / 2 + page * PAGE_DOT_SPACING,
                       OLED_Y - PAGE_DOTS_GAP - PAGE_DOT_SIZE);
        s_ui.page_dot[page] = dot;
    }
}

// Under the OLED, as wide: link dot and address or SN on the left, temperature on the right.
static void build_status_bar(lv_obj_t *parent)
{
    lv_obj_t *bar = create_box(parent, COLOR_STATUS_BAR, STATUS_BAR_RADIUS);
    lv_obj_set_size(bar, OLED_WIDTH, STATUS_BAR_HEIGHT);
    lv_obj_set_pos(bar, OLED_X, OLED_Y + OLED_HEIGHT + STATUS_BAR_GAP);
    lv_obj_set_style_pad_hor(bar, STATUS_BAR_PADDING, LV_PART_MAIN);
    s_ui.link = create_box(bar, COLOR_GREY, LV_RADIUS_CIRCLE);
    lv_obj_set_size(s_ui.link, LINK_DOT_SIZE, LINK_DOT_SIZE);
    lv_obj_align(s_ui.link, LV_ALIGN_LEFT_MID, 0, 0);
    s_ui.identity = create_label(bar, STATUS_FONT);
    lv_obj_align_to(s_ui.identity, s_ui.link, LV_ALIGN_OUT_RIGHT_MID, LINK_DOT_GAP, 0);
    s_ui.temperature = create_label(bar, STATUS_FONT);
    lv_obj_align(s_ui.temperature, LV_ALIGN_RIGHT_MID, 0, 0);
}

// A plain filled rectangle: no border, padding, scrolling or click handling of the default theme.
static lv_obj_t *create_box(lv_obj_t *parent, uint32_t color, int32_t radius)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_clickable(box, false);
    lv_obj_set_style_bg_color(box, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(box, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(box, radius, LV_PART_MAIN);
    return box;
}

static lv_obj_t *create_label(lv_obj_t *parent, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_TEXT), LV_PART_MAIN);
    lv_label_set_text(label, "");
    return label;
}

static void on_refresh_timer(lv_timer_t *timer)
{
    (void)timer;
    refresh();
}

// The panel state, taken under the panel lock; drawn only when it differs from what is shown.
static void refresh(void)
{
    xSemaphoreTake(s_ui.panel_lock, portMAX_DELAY);
    uint64_t now_us = (uint64_t)esp_timer_get_time();
    ui_model_take(&s_ui.taken, s_ui.panel, now_us);
    xSemaphoreGive(s_ui.panel_lock);
    ui_model_shift(&s_ui.taken, &s_ui.pixel_shift, now_us);
    if (s_ui.drawn && memcmp(&s_ui.taken, &s_ui.shown, sizeof s_ui.taken) == 0) {
        return;
    }
    show(&s_ui.taken);
    s_ui.shown = s_ui.taken;
    s_ui.drawn = true;
}

// s_ui.shown still holds the previous model here.
static void show(const ui_model_t *model)
{
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        show_field(&s_ui.field[slot], &model->slot[slot]);
    }
    if (!s_ui.drawn || memcmp(model->oled, s_ui.shown.oled, sizeof model->oled) != 0) {
        show_oled(model->oled); // 73728 pixels: only when the OLED changed
    }
    show_page(model->page);
    show_status(model);
    show_sleep(model);
}

// LED green / red; while off, a dim dot with location LEDs on (ButtonsLEDMode 1), else nothing.
static void show_field(ui_field_t *field, const ui_slot_model_t *slot_model)
{
    lv_label_set_text(field->label, slot_model->label);
    lv_obj_set_style_bg_color(field->background,
                              lv_color_hex(slot_model->pressed ? COLOR_FIELD_PRESSED : COLOR_FIELD), LV_PART_MAIN);

    uint32_t led_color = slot_model->led == LEDS_GREEN ? COLOR_GREEN
                         : slot_model->led == LEDS_RED ? COLOR_RED
                                                       : COLOR_LOCATE;
    lv_obj_set_style_bg_color(field->led, lv_color_hex(led_color), LV_PART_MAIN);
    lv_obj_set_hidden(field->led, slot_model->led == LEDS_OFF && !slot_model->locate);
}

// 1 bpp, row-major, MSB = leftmost (panel_oled_pixel()) into the canvas, cell by cell.
static void show_oled(const uint8_t *oled)
{
    uint16_t lit = lv_color_to_u16(lv_color_hex(COLOR_OLED_LIT));
    uint16_t unlit = lv_color_to_u16(lv_color_hex(COLOR_OLED_UNLIT));
    uint16_t background = lv_color_to_u16(lv_color_hex(COLOR_OLED_BACKGROUND));
    for (int y = 0; y < OLED_HEIGHT; y++) {
        int dot_y = y / OLED_SCALE;
        bool dot_row = y % OLED_SCALE < OLED_DOT;
        for (int x = 0; x < OLED_WIDTH; x++) {
            int dot_x = x / OLED_SCALE;
            bool on = (oled[dot_y * (OLED_W / 8) + dot_x / 8] >> (7 - dot_x % 8)) & 1;
            bool in_dot = dot_row && x % OLED_SCALE < OLED_DOT;
            s_oled_pixels[y * OLED_WIDTH + x] = !in_dot ? background : on ? lit : unlit;
        }
    }
    lv_obj_invalidate(s_ui.oled);
}

static void show_page(uint8_t page)
{
    for (int index = 0; index < PANEL_PAGES; index++) {
        uint32_t color = index + 1 == page ? COLOR_PAGE_DOT_ACTIVE : COLOR_PAGE_DOT;
        lv_obj_set_style_bg_color(s_ui.page_dot[index], lv_color_hex(color), LV_PART_MAIN);
    }
}

static void show_status(const ui_model_t *model)
{
    static const uint32_t link_colors[] = {
        [UI_LINK_WAITING] = COLOR_GREY,
        [UI_LINK_ADDRESSED] = COLOR_AMBER,
        [UI_LINK_ONLINE] = COLOR_GREEN,
    };
    lv_obj_set_style_bg_color(s_ui.link, lv_color_hex(link_colors[model->link]), LV_PART_MAIN);

    if (model->address) {
        lv_label_set_text_fmt(s_ui.identity, "Address %u", (unsigned)model->address);
    } else {
        lv_label_set_text_fmt(s_ui.identity, "SN %08lx", (unsigned long)model->serial_number);
    }

    if (model->has_temperature) {
        int magnitude = abs(model->temperature_deci);
        char text[24];
        snprintf(text, sizeof text, "%s%d.%d \xc2\xb0" "C", model->temperature_deci < 0 ? "-" : "", magnitude / 10,
                 magnitude % 10);
        lv_label_set_text(s_ui.temperature, text);
    } else {
        lv_label_set_text(s_ui.temperature, "");
    }
}

// The backlight is written only when it changes (an I2C write to the CH422G); an error is logged
// and tried again with the next change.
static void show_sleep(const ui_model_t *model)
{
    lv_obj_set_pos(s_ui.root, model->shift_x, model->shift_y);
    lv_obj_set_hidden(s_ui.dim, model->sleep == UI_AWAKE);
    bool backlight = model->sleep != UI_BLANK;
    if (!s_ui.drawn || backlight != (s_ui.shown.sleep != UI_BLANK)) {
        esp_err_t result = display_backlight(backlight);
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "backlight %s: %s", backlight ? "on" : "off", esp_err_to_name(result));
        }
    }
}
