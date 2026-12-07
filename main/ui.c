// The screen on LVGL, designed for 800x480. Built once; afterwards only the widgets' content
// changes. Everything here runs with the LVGL lock held: ui_start() takes it, the refresh timer runs
// in the LVGL task, which holds it. The panel lock is taken inside the LVGL lock, never the other way
// round (the bus task takes only the panel lock), so the two cannot deadlock.
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "ui_model.h"

#define SCREEN_WIDTH       800
#define SCREEN_HEIGHT      480
#define STATUS_BAR_HEIGHT  48
#define STATUS_BAR_PADDING 16
#define FIELD_GAP          8
#define FIELD_COLUMNS      2
#define FIELD_WIDTH        ((SCREEN_WIDTH - (FIELD_COLUMNS + 1) * FIELD_GAP) / FIELD_COLUMNS)
#define FIELD_HEIGHT       ((SCREEN_HEIGHT - STATUS_BAR_HEIGHT - 3 * FIELD_GAP) / 2)
#define FIELD_RADIUS       12
#define FIELD_LABEL_MARGIN 16
#define LED_SIZE           20
#define LED_MARGIN         16

#define COLOR_SCREEN        0x101418
#define COLOR_STATUS_BAR    0x1c2128
#define COLOR_FIELD         0x252b33
#define COLOR_FIELD_PRESSED 0x3a4450
#define COLOR_TEXT          0xe8eaed
#define COLOR_GREEN         0x22c55e
#define COLOR_RED           0xef4444
#define COLOR_AMBER         0xf59e0b
#define COLOR_GREY          0x9ca3af
#define COLOR_LOCATE        0x4b5563 // dim LED: where the field is in the dark (ButtonsLEDMode 1)

#define STATUS_FONT (&lv_font_montserrat_20)
#define LABEL_FONT  (&lv_font_montserrat_28)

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
    lv_obj_t *link;
    lv_obj_t *identity;
    lv_obj_t *temperature;
    ui_field_t field[PANEL_SLOTS];
} s_ui;

static void build_status_bar(lv_obj_t *screen);
static void build_field(lv_obj_t *screen, int slot);
static lv_obj_t *create_box(lv_obj_t *parent, uint32_t color, int32_t radius);
static lv_obj_t *create_label(lv_obj_t *parent, const lv_font_t *font, lv_align_t align);
static void on_refresh_timer(lv_timer_t *timer);
static void refresh(void);
static void show(const ui_model_t *model);
static void show_status(const ui_model_t *model);
static void show_field(ui_field_t *field, const ui_slot_model_t *slot_model);

void ui_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    s_ui.panel = panel;
    s_ui.panel_lock = panel_lock;
    lvgl_port_lock(0); // 0: wait as long as it takes
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_scrollable(screen, false);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_SCREEN), LV_PART_MAIN);
    build_status_bar(screen);
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        build_field(screen, slot);
    }
    refresh();
    lv_timer_create(on_refresh_timer, UI_REFRESH_MS, NULL);
    lvgl_port_unlock();
}

// Link state on the left, address or SN in the middle, temperature on the right.
static void build_status_bar(lv_obj_t *screen)
{
    lv_obj_t *bar = create_box(screen, COLOR_STATUS_BAR, 0);
    lv_obj_set_size(bar, SCREEN_WIDTH, STATUS_BAR_HEIGHT);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_pad_hor(bar, STATUS_BAR_PADDING, LV_PART_MAIN);
    s_ui.link = create_label(bar, STATUS_FONT, LV_ALIGN_LEFT_MID);
    s_ui.identity = create_label(bar, STATUS_FONT, LV_ALIGN_CENTER);
    s_ui.temperature = create_label(bar, STATUS_FONT, LV_ALIGN_RIGHT_MID);
}

// Slot 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right.
static void build_field(lv_obj_t *screen, int slot)
{
    ui_field_t *field = &s_ui.field[slot];
    int column = slot % FIELD_COLUMNS;
    int row = slot / FIELD_COLUMNS;
    field->background = create_box(screen, COLOR_FIELD, FIELD_RADIUS);
    lv_obj_set_size(field->background, FIELD_WIDTH, FIELD_HEIGHT);
    lv_obj_set_pos(field->background, FIELD_GAP + column * (FIELD_WIDTH + FIELD_GAP),
                   STATUS_BAR_HEIGHT + FIELD_GAP + row * (FIELD_HEIGHT + FIELD_GAP));

    field->label = create_label(field->background, LABEL_FONT, LV_ALIGN_CENTER);
    lv_obj_set_width(field->label, FIELD_WIDTH - 2 * FIELD_LABEL_MARGIN);
    lv_label_set_long_mode(field->label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(field->label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    field->led = create_box(field->background, COLOR_LOCATE, LV_RADIUS_CIRCLE);
    lv_obj_set_size(field->led, LED_SIZE, LED_SIZE);
    lv_obj_align(field->led, LV_ALIGN_TOP_RIGHT, -LED_MARGIN, LED_MARGIN);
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

static lv_obj_t *create_label(lv_obj_t *parent, const lv_font_t *font, lv_align_t align)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_TEXT), LV_PART_MAIN);
    lv_label_set_text(label, "");
    lv_obj_align(label, align, 0, 0);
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
    ui_model_take(&s_ui.taken, s_ui.panel, (uint64_t)esp_timer_get_time());
    xSemaphoreGive(s_ui.panel_lock);
    if (s_ui.drawn && memcmp(&s_ui.taken, &s_ui.shown, sizeof s_ui.taken) == 0) {
        return;
    }
    show(&s_ui.taken);
    s_ui.shown = s_ui.taken;
    s_ui.drawn = true;
}

static void show(const ui_model_t *model)
{
    show_status(model);
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        show_field(&s_ui.field[slot], &model->slot[slot]);
    }
}

static void show_status(const ui_model_t *model)
{
    static const struct {
        const char *text;
        uint32_t color;
    } links[] = {
        [UI_LINK_WAITING] = {"Waiting for CLU", COLOR_GREY},
        [UI_LINK_ADDRESSED] = {"Addressed", COLOR_AMBER},
        [UI_LINK_ONLINE] = {"Online", COLOR_GREEN},
    };
    lv_label_set_text(s_ui.link, links[model->link].text);
    lv_obj_set_style_text_color(s_ui.link, lv_color_hex(links[model->link].color), LV_PART_MAIN);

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
