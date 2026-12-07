// The screen on LVGL, the RP2350 panel's UI laid out for 800x480 (ui_draw.h): one screen-sized
// canvas with the pixels ui_draw.c draws (background, corner brackets with LED, press glow and the
// button's icon for the main area's quadrants and the side fields, OLED in its bezel, page dots, link
// dot), LVGL labels over it
// for the text (button labels beside the brackets, the status line), so the labels keep the Polish
// letters. Built once; afterwards a region is drawn
// again and redrawn by LVGL only when what it shows changed. Display sleep (ui_model.h): a dark layer
// over it all while dimmed, the backlight off while blank, the whole screen shifted by a few pixels
// meanwhile. The UI owns the backlight: on with the first frame. Everything here runs with the LVGL
// lock held: ui_start() takes it, the refresh timer runs in the LVGL task, which holds it. The panel
// lock is taken inside the LVGL lock, never the other way round (the bus task takes only the panel
// lock), so the two cannot deadlock.
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "icons.h"
#include "loop_stats.h"
#include "lvgl.h"
#include "ui_draw.h"
#include "ui_model.h"

#define COLOR_SCREEN 0x06080e // behind the canvas: only the edges the pixel shift uncovers
#define COLOR_DIM    0x000000
#define DIM_OPACITY  (CONFIG_PANEL_DISPLAY_DIM_PERCENT * LV_OPA_COVER / 100) // menuconfig Display sleep

// Noto Sans Medium (the RP2350 panel's font) with ASCII, Latin-1 and the Polish letters
// (tools/gen_fonts.sh): what ui_model_label() lets through. The status line at the RP2350 panel's
// size, the button labels larger.
LV_FONT_DECLARE(ui_font_noto_19)
LV_FONT_DECLARE(ui_font_noto_24)
#define TEXT_FONT  (&ui_font_noto_19)
#define LABEL_FONT (&ui_font_noto_24)

static struct {
    panel_t *panel;
    SemaphoreHandle_t panel_lock;
    ui_model_t taken; // static, not on the LVGL task's stack: the OLED copy alone is 1 KB
    ui_model_t shown;
    bool drawn;
    ui_pixel_shift_t pixel_shift;
    lv_obj_t *root; // everything but the dim layer: moved by the pixel shift
    lv_obj_t *dim;
    lv_obj_t *canvas;
    lv_obj_t *label[PANEL_SLOTS];
    lv_obj_t *identity;
    lv_obj_t *temperature;
} s_ui;

// The canvas' pixels (RGB565, 750 KB): in PSRAM (CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY)
static EXT_RAM_BSS_ATTR uint16_t s_screen_pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT] __attribute__((aligned(64)));

static const char *TAG = "ui";

static void build_label(lv_obj_t *parent, int slot);
static lv_obj_t *create_label(lv_obj_t *parent, uint32_t color);
static void place_side_label(int slot, int lines);
static void on_refresh_timer(lv_timer_t *timer);
static void refresh(void);
static void find_icons(ui_model_t *model);
static void show(const ui_model_t *model);
static void show_corner(int slot, const ui_slot_model_t *slot_model);
static void show_status(const ui_model_t *model);
static void show_sleep(const ui_model_t *model);
static void redraw(ui_rect_t rect);

void ui_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    s_ui.panel = panel;
    s_ui.panel_lock = panel_lock;
    lvgl_port_lock(0); // 0: wait as long as it takes
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_scrollable(screen, false);
    lv_obj_set_style_bg_color(screen, lv_color_hex(COLOR_SCREEN), LV_PART_MAIN);

    s_ui.root = lv_obj_create(screen);
    lv_obj_remove_style_all(s_ui.root); // no background, border, padding or scrolling
    lv_obj_set_size(s_ui.root, UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
    ui_draw_background(s_screen_pixels);
    s_ui.canvas = lv_canvas_create(s_ui.root);
    lv_canvas_set_buffer(s_ui.canvas, s_screen_pixels, UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT, LV_COLOR_FORMAT_RGB565);
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        build_label(s_ui.root, slot);
    }
    const int32_t status_text_y = UI_STATUS_Y + (UI_STATUS_HEIGHT - lv_font_get_line_height(TEXT_FONT)) / 2;
    s_ui.identity = create_label(s_ui.root, UI_COLOR_TEXT_DIM);
    lv_obj_set_pos(s_ui.identity, UI_STATUS_TEXT_X, status_text_y);
    s_ui.temperature = create_label(s_ui.root, UI_COLOR_TEXT_DIM);
    lv_obj_align(s_ui.temperature, LV_ALIGN_TOP_RIGHT, -(UI_SCREEN_WIDTH - UI_STATUS_TEXT_END), status_text_y);

    s_ui.dim = lv_obj_create(screen);
    lv_obj_remove_style_all(s_ui.dim);
    lv_obj_set_size(s_ui.dim, UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
    lv_obj_set_style_bg_color(s_ui.dim, lv_color_hex(COLOR_DIM), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ui.dim, DIM_OPACITY, LV_PART_MAIN);
    lv_obj_set_hidden(s_ui.dim, true);
    refresh();
    lv_timer_create(on_refresh_timer, UI_REFRESH_MS, NULL);
    lvgl_port_unlock();
}

// Slot 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right of the main area: one line ("..."
// when longer) after the bracket's horizontal arm, towards the middle. 4..7, the side fields (too
// narrow beside the bracket): under it, centred, up to UI_SIDE_LABEL_LINES lines (one under an icon).
static void build_label(lv_obj_t *parent, int slot)
{
    lv_obj_t *label = create_label(parent, UI_COLOR_TEXT_DIM);
    lv_obj_set_style_text_font(label, LABEL_FONT, LV_PART_MAIN);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    s_ui.label[slot] = label;
    if (slot >= PANEL_PAGE_SLOTS) {
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        place_side_label(slot, UI_SIDE_LABEL_LINES);
    } else {
        const bool right = slot & 1;
        const bool bottom = slot & 2;
        lv_obj_set_width(label, UI_LABEL_MAX_WIDTH);
        lv_obj_set_style_text_align(label, right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
        const int32_t centre_y = bottom ? UI_SCREEN_HEIGHT - UI_LABEL_CENTRE_Y : UI_LABEL_CENTRE_Y;
        lv_obj_set_pos(label, right ? UI_MAIN_END - UI_LABEL_X - UI_LABEL_MAX_WIDTH : UI_MAIN_X + UI_LABEL_X,
                       centre_y - lv_font_get_line_height(LABEL_FONT) / 2);
    }
}

static lv_obj_t *create_label(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, TEXT_FONT, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN);
    lv_label_set_text(label, "");
    return label;
}

// A side field's label: this many lines ending at UI_SIDE_LABEL_BOTTOM.
static void place_side_label(int slot, int lines)
{
    const int32_t field_top = (slot - PANEL_PAGE_SLOTS) * UI_SIDE_FIELD_SIZE;
    const int32_t label_height = lines * lv_font_get_line_height(LABEL_FONT);
    lv_obj_set_size(s_ui.label[slot], UI_SIDE_LABEL_WIDTH, label_height);
    lv_obj_set_pos(s_ui.label[slot], UI_SIDE_X + UI_SIDE_DIVIDER_WIDTH + UI_CORNER_INSET,
                   field_top + UI_SIDE_LABEL_BOTTOM - label_height);
}

static void on_refresh_timer(lv_timer_t *timer)
{
    (void)timer;
    int64_t refresh_start_us = esp_timer_get_time();
    refresh();
    loop_stats_step_done("ui", refresh_start_us); // the panel lock wait and the drawing into the canvas
}

// The panel state, taken under the panel lock; drawn only when it differs from what is shown.
static void refresh(void)
{
    xSemaphoreTake(s_ui.panel_lock, portMAX_DELAY);
    uint64_t now_us = (uint64_t)esp_timer_get_time();
    ui_model_take(&s_ui.taken, s_ui.panel, now_us);
    xSemaphoreGive(s_ui.panel_lock);
    find_icons(&s_ui.taken);
    ui_model_shift(&s_ui.taken, &s_ui.pixel_shift, now_us);
    if (s_ui.drawn && memcmp(&s_ui.taken, &s_ui.shown, sizeof s_ui.taken) == 0) {
        return;
    }
    show(&s_ui.taken);
    s_ui.shown = s_ui.taken;
    s_ui.drawn = true;
}

// Every refresh, outside the panel lock: an icon loaded meanwhile is a change; the icons on screen
// stay in the cache as long as they are looked up (icons.h).
static void find_icons(ui_model_t *model)
{
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        ui_slot_model_t *slot_model = &model->slot[slot];
        slot_model->icon_image = icons_find(slot_model->icon);
        slot_model->icon_id = slot_model->icon_image ? slot_model->icon_image->id : 0;
    }
}

// s_ui.shown still holds the previous model here: each region is drawn only when it changed.
static void show(const ui_model_t *model)
{
    const ui_model_t *shown = &s_ui.shown;
    for (int slot = 0; slot < PANEL_SLOTS; slot++) {
        if (!s_ui.drawn || memcmp(&model->slot[slot], &shown->slot[slot], sizeof model->slot[slot]) != 0) {
            show_corner(slot, &model->slot[slot]);
        }
    }
    if (!s_ui.drawn || memcmp(model->oled, shown->oled, sizeof model->oled) != 0) {
        redraw(ui_draw_oled(s_screen_pixels, model->oled));
    }
    if (!s_ui.drawn || model->page != shown->page) {
        redraw(ui_draw_page_dots(s_screen_pixels, model->page, PANEL_PAGES));
    }
    if (!s_ui.drawn || model->link != shown->link) {
        redraw(ui_draw_link_dot(s_screen_pixels, model->link));
    }
    show_status(model);
    show_sleep(model);
}

// The corner's pixels, and its label: dim at rest, bright while held (with the glow); a side field's
// one line under its icon.
static void show_corner(int slot, const ui_slot_model_t *slot_model)
{
    redraw(ui_draw_corner(s_screen_pixels, slot, slot_model));
    lv_obj_t *label = s_ui.label[slot];
    if (slot >= PANEL_PAGE_SLOTS) {
        place_side_label(slot, slot_model->icon_image ? UI_SIDE_ICON_LABEL_LINES : UI_SIDE_LABEL_LINES);
    }
    lv_label_set_text(label, slot_model->label);
    lv_color_t color = lv_color_mix(lv_color_hex(UI_COLOR_TEXT), lv_color_hex(UI_COLOR_TEXT_DIM), slot_model->glow);
    lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    lv_opa_t opacity = (lv_opa_t)(UI_LABEL_REST_OPACITY + (LV_OPA_COVER - UI_LABEL_REST_OPACITY) * slot_model->glow / UI_GLOW_FULL);
    lv_obj_set_style_text_opa(label, opacity, LV_PART_MAIN);
}

// As the RP2350 panel: the link and address or SN on the left, the temperature at the right end.
static void show_status(const ui_model_t *model)
{
    if (model->link == UI_LINK_ONLINE) {
        lv_label_set_text_fmt(s_ui.identity, "CLU  |  address %u", (unsigned)model->address);
    } else if (model->link == UI_LINK_ADDRESSED) {
        lv_label_set_text_fmt(s_ui.identity, "address %u, no polls", (unsigned)model->address);
    } else {
        lv_label_set_text_fmt(s_ui.identity, "waiting for CLU  |  SN %lu", (unsigned long)model->serial_number);
    }

    if (model->has_temperature) {
        int magnitude = abs(model->temperature_deci);
        char text[24];
        snprintf(text, sizeof text, "%s%d.%d\xc2\xb0" "C", model->temperature_deci < 0 ? "-" : "", magnitude / 10,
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

// LVGL repaints the canvas' area that was drawn (the canvas moves with the pixel shift).
static void redraw(ui_rect_t rect)
{
    lv_area_t canvas_area;
    lv_obj_get_coords(s_ui.canvas, &canvas_area);
    lv_area_t area = {
        .x1 = canvas_area.x1 + rect.left,
        .y1 = canvas_area.y1 + rect.top,
        .x2 = canvas_area.x1 + rect.left + rect.width - 1,
        .y2 = canvas_area.y1 + rect.top + rect.height - 1,
    };
    lv_obj_invalidate_area(s_ui.canvas, &area);
}
