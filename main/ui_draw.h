// The screen's pixels as the RP2350 panel draws them (its src/ui.c), laid out for 800x480 (ui.h): a
// dark background gradient; in each corner of the main area a faint L bracket with the LED in its
// crook (the label beside it is an LVGL label, ui.c), lit up with a glow from the corner while held;
// the side fields the same from each one's top-right corner (the label under it); the OLED in a
// rounded bezel (dot-matrix look, lit dots with a halo), page dots above it, the CLU link dot below
// it. Everything RGB565 with 4x4 ordered dithering (no bands in the gradients), into one
// screen-sized buffer; each function returns the area it drew, for the redraw.
#pragma once

#include <stdint.h>

#include "ui.h"
#include "ui_model.h"

#define UI_SCREEN_WIDTH  DISPLAY_H_RES
#define UI_SCREEN_HEIGHT DISPLAY_V_RES

// A corner band: the touch quadrant's outer part, where the bracket, LED and label are
#define UI_CORNER_WIDTH  (UI_MAIN_WIDTH / 2)
#define UI_CORNER_HEIGHT 110
#define UI_CORNER_INSET  14 // bracket from the field's edges
#define UI_CORNER_ARM    26 // bracket arm length
// The label: after the bracket's horizontal arm (this far from the field's side edge), centred on
// this distance from its top / bottom edge, at most this wide
#define UI_LABEL_X              (UI_CORNER_INSET + UI_CORNER_ARM + 10)
#define UI_LABEL_CENTRE_Y       21
#define UI_LABEL_MAX_WIDTH      (UI_CORNER_WIDTH - 70)
// A side field's label: under the bracket, centred between the insets (the divider to the main area
// is in the field's first 2 columns), up to this many lines ending this far from the field's top
#define UI_SIDE_DIVIDER_WIDTH 2
#define UI_SIDE_LABEL_WIDTH   (UI_SIDE_WIDTH - UI_SIDE_DIVIDER_WIDTH - 2 * UI_CORNER_INSET)
#define UI_SIDE_LABEL_LINES   2
#define UI_SIDE_LABEL_BOTTOM  (UI_SIDE_FIELD_SIZE - UI_CORNER_INSET)
// A button's icon (at most PNG_ICON_SIZE square, centred on its place, as the RP2350 panel): in a
// main area corner half way across the quadrant, between the label and the corner band's end (centre
// this far from the quadrant's side and top / bottom edges); in a side field at its top-left, beside
// the bracket (place this far from the field's left and top edges), the label then one line under it;
// without a label centred in the field (its first columns and last row are dividers)
#define UI_ICON_CENTRE_X         (UI_CORNER_WIDTH / 2)
#define UI_ICON_CENTRE_Y         72
#define UI_SIDE_ICON_LEFT        (UI_SIDE_DIVIDER_WIDTH + UI_CORNER_INSET)
#define UI_SIDE_ICON_TOP         10 // above the bracket's arm: room for a label line under it
#define UI_SIDE_ICON_LABEL_LINES 1
#define UI_SIDE_ICON_CENTRED_LEFT (UI_SIDE_DIVIDER_WIDTH + (UI_SIDE_WIDTH - UI_SIDE_DIVIDER_WIDTH - PNG_ICON_SIZE) / 2)
#define UI_SIDE_ICON_CENTRED_TOP  ((UI_SIDE_FIELD_SIZE - 1 - PNG_ICON_SIZE) / 2)

// The OLED dots (3x), in the middle of the main area; the bezel around them
#define UI_OLED_X      (UI_MAIN_CENTRE_X - UI_OLED_WIDTH / 2)
#define UI_OLED_Y      ((UI_SCREEN_HEIGHT - UI_OLED_HEIGHT) / 2)
#define UI_BEZEL_X     (UI_OLED_X - 8)
#define UI_BEZEL_Y     (UI_OLED_Y - 4)
#define UI_BEZEL_WIDTH (UI_OLED_WIDTH + 16)
#define UI_BEZEL_HEIGHT (UI_OLED_HEIGHT + 8)

// Page dots above the bezel; the status line under it, across the main area: link dot, then the text
// (ui.c), the temperature at the right end
#define UI_DOTS_Y          118
#define UI_DOTS_HEIGHT     20
#define UI_STATUS_Y        (UI_BEZEL_Y + UI_BEZEL_HEIGHT + 1)
#define UI_STATUS_HEIGHT   24
#define UI_LINK_DOT_X      (UI_MAIN_X + 22) // centre
#define UI_STATUS_TEXT_X   (UI_MAIN_X + 32)
#define UI_STATUS_TEXT_END (UI_MAIN_END - 18)

// Label colours: dim at rest, bright while held (mixed by the glow)
#define UI_COLOR_TEXT     0xe3ebff
#define UI_COLOR_TEXT_DIM 0x6b7a99
// Label opacity: at rest, full while held
#define UI_LABEL_REST_OPACITY 105

// What a function drew, in screen pixels
typedef struct {
    int16_t left;
    int16_t top;
    int16_t width;
    int16_t height;
} ui_rect_t;

// Background gradient, the dividers (between the quadrants, between the side fields, between the
// side column and the main area), the OLED bezel. First: the other functions draw over the background
// it sets.
void ui_draw_background(uint16_t *screen);

// Slot 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right of the main area, 4..7 the side fields
// top to bottom: the box at its corner (a main area corner's on to the end of its icon's place, a side
// field's cut at its divider) with the bracket, the LED (and halo) or the location LED, the press glow
// and the icon (slot_model->icon_image; a side field's centred when its label is empty).
ui_rect_t ui_draw_corner(uint16_t *screen, int slot, const ui_slot_model_t *slot_model);

// page 1..pages: a pill, the other pages dots; centred over the OLED.
ui_rect_t ui_draw_page_dots(uint16_t *screen, int page, int pages);

// Grey while waiting, amber when addressed, green with a soft glow when online.
ui_rect_t ui_draw_link_dot(uint16_t *screen, ui_link_t link);

// 1 bpp, row-major, MSB = leftmost (panel_oled_pixel()).
ui_rect_t ui_draw_oled(uint16_t *screen, const uint8_t *oled);
