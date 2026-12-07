// Ported from the RP2350 panel's src/ui.c (same colours, shapes and dithering); its quadrants take
// the main area here, the side fields are drawn as its top-right corner.
#include "ui_draw.h"

#include <math.h>
#include <stdbool.h>

#include "esp_attr.h"

#define CORNER_BOTTOM_Y  (UI_SCREEN_HEIGHT - UI_CORNER_HEIGHT)
#define GLOW_RADIUS      150.0f // press glow from the screen corner
#define GLOW_STRENGTH    70.0f  // accent share at the corner while held, of 255
#define LED_OFFSET       11.0f  // LED centre from the bracket corner (in its crook)
#define LED_HALO_RADIUS  24.0f
#define BRACKET_HALF_WIDTH 1.5f // 3 px, round caps
#define BRACKET_REST_OPACITY 70
#define DIVIDER_GAP      8 // between the quadrant divider and the bezel
#define PILL_WIDTH       22
#define PAGE_DOT_SIZE    7
#define PAGE_DOT_GAP     10
#define LINK_DOT_RADIUS  4.0f
#define LINK_GLOW_RADIUS 10.0f
#define LINK_DOT_HALF_BOX 12 // the drawn area: the dot and its glow
// What a corner's state changes (glow, bracket, LED) lies in this box at the screen corner; the rest
// of the band is background and divider (ui_draw_background)
#define CORNER_BOX_WIDTH  ((int)GLOW_RADIUS)
#define CORNER_BOX_HEIGHT UI_CORNER_HEIGHT
// A main area corner's box goes on to the end of its icon's place (beyond CORNER_BOX_WIDTH: no glow,
// bracket or LED); a side field's up to its divider, its icon's place inside
#define MAIN_BOX_WIDTH (UI_ICON_CENTRE_X + PNG_ICON_SIZE / 2)
#define SIDE_BOX_WIDTH (UI_SIDE_WIDTH - UI_SIDE_DIVIDER_WIDTH)
_Static_assert(SIDE_BOX_WIDTH <= CORNER_BOX_WIDTH && CORNER_BOX_HEIGHT < UI_SIDE_FIELD_SIZE, "a side field's box");
_Static_assert(MAIN_BOX_WIDTH >= CORNER_BOX_WIDTH && MAIN_BOX_WIDTH < UI_MAIN_WIDTH / 2 &&
                   UI_ICON_CENTRE_Y + PNG_ICON_SIZE / 2 <= CORNER_BOX_HEIGHT,
               "a main area corner's icon in its box");
_Static_assert(UI_SIDE_ICON_LEFT >= UI_SIDE_DIVIDER_WIDTH && UI_SIDE_ICON_LEFT + PNG_ICON_SIZE <= UI_SIDE_WIDTH &&
                   UI_SIDE_ICON_TOP + PNG_ICON_SIZE <= CORNER_BOX_HEIGHT &&
                   UI_SIDE_ICON_CENTRED_TOP + PNG_ICON_SIZE <= CORNER_BOX_HEIGHT,
               "a side field's icon in its box");

// 8 bits a channel, mixed before the dithered RGB565 packing
typedef struct {
    int red;
    int green;
    int blue;
} rgb_t;

#define RGB(hex) ((rgb_t){((hex) >> 16) & 0xff, ((hex) >> 8) & 0xff, (hex) & 0xff})

static const rgb_t COLOR_BACKGROUND_TOP = RGB(0x0e1626);
static const rgb_t COLOR_BACKGROUND_BOTTOM = RGB(0x06080e);
static const rgb_t COLOR_BACKGROUND_LIFT = RGB(0x16213a); // around the display
static const rgb_t COLOR_ACCENT = RGB(0x38c6ff);
static const rgb_t COLOR_TEXT_DIM = RGB(UI_COLOR_TEXT_DIM);
static const rgb_t COLOR_LED_GREEN = RGB(0x3cf27e);
static const rgb_t COLOR_LED_RED = RGB(0xff4f5e);
static const rgb_t COLOR_LED_LOCATE = RGB(0x27324a);
static const rgb_t COLOR_WHITE = RGB(0xffffff);
static const rgb_t COLOR_BEZEL = RGB(0x04060a);
static const rgb_t COLOR_BEZEL_EDGE = RGB(0x1e2a40);
static const rgb_t COLOR_DOT_LIT = RGB(0xeef7ff);
static const rgb_t COLOR_DOT_HALO = RGB(0x5d8fc4);
static const rgb_t COLOR_DOT_UNLIT = RGB(0x0b1019);
static const rgb_t COLOR_AMBER = RGB(0xffb547);
static const rgb_t COLOR_OFF = RGB(0x46516a);

// Background colour of each row (ui_draw_background)
static rgb_t s_background[UI_SCREEN_HEIGHT];

// Per pixel of the corner box, from the screen corner (mirrored for each corner): how much glow,
// bracket and LED it gets (0..255), worked out once, so that a corner is drawn again with integer
// mixing only (the glow fade draws it every 32 ms)
typedef struct {
    uint8_t glow;
    uint8_t bracket;
    uint8_t led_halo;
    uint8_t led_on;     // core of a lit LED
    uint8_t led_locate; // the smaller location LED
} corner_weights_t;
static EXT_RAM_BSS_ATTR corner_weights_t s_corner_weights[CORNER_BOX_HEIGHT][CORNER_BOX_WIDTH];

static const corner_weights_t k_no_weights; // beyond CORNER_BOX_WIDTH

static void draw_corner_divider(uint16_t *screen, int band_top, bool bottom);
static ui_rect_t draw_corner_box(uint16_t *screen, int corner_x, int corner_y, bool right, bool bottom, int box_width,
                                 ui_rect_t icon_place, const ui_slot_model_t *slot_model);
static void draw_side_dividers(uint16_t *screen);
static void draw_bezel(uint16_t *screen);
static void compute_corner_weights(void);
static float segment_distance(float point_x, float point_y, float start_x, float start_y, float end_x, float end_y);
static int rounded_rect_coverage(float x, float y, float width, float height, float radius);
static rgb_t mix(rgb_t from, rgb_t target, int amount);
static rgb_t unpack_rgb565(uint16_t color);
static int clamp255(float value);
static uint16_t pack_dithered(rgb_t color, int x, int y);

void ui_draw_background(uint16_t *screen)
{
    for (int y = 0; y < UI_SCREEN_HEIGHT; y++) {
        // vertical gradient with a slight lift around the display
        float gradient_position = (float)y / (UI_SCREEN_HEIGHT - 1);
        rgb_t color = mix(COLOR_BACKGROUND_TOP, COLOR_BACKGROUND_BOTTOM, (int)(gradient_position * 255));
        float lift = 1.0f - fabsf(y - UI_SCREEN_HEIGHT / 2.0f) / (UI_SCREEN_HEIGHT / 2.0f);
        color = mix(color, COLOR_BACKGROUND_LIFT, (int)(lift * lift * 70));
        s_background[y] = color;
        for (int x = 0; x < UI_SCREEN_WIDTH; x++) {
            screen[y * UI_SCREEN_WIDTH + x] = pack_dithered(color, x, y);
        }
    }
    // faint divider between the top and bottom quadrants, beside the bezel, fading toward it
    const int divider_y = UI_SCREEN_HEIGHT / 2;
    const int divider_length = UI_BEZEL_X - UI_MAIN_X - DIVIDER_GAP;
    for (int x = UI_MAIN_X; x < UI_MAIN_END; x++) {
        int edge_distance = x < UI_MAIN_CENTRE_X ? x - UI_MAIN_X : UI_MAIN_END - 1 - x;
        if (edge_distance < divider_length) {
            int amount = 40 - 32 * edge_distance / divider_length;
            screen[divider_y * UI_SCREEN_WIDTH + x] =
                pack_dithered(mix(s_background[divider_y], COLOR_TEXT_DIM, amount), x, divider_y);
        }
    }
    draw_corner_divider(screen, 0, false);
    draw_corner_divider(screen, CORNER_BOTTOM_Y, true);
    draw_side_dividers(screen);
    draw_bezel(screen);
    compute_corner_weights();
}

// A page slot's corner of the main area; a side field's top-right corner.
ui_rect_t ui_draw_corner(uint16_t *screen, int slot, const ui_slot_model_t *slot_model)
{
    if (slot >= PANEL_PAGE_SLOTS) {
        const int field_top = (slot - PANEL_PAGE_SLOTS) * UI_SIDE_FIELD_SIZE;
        const bool centred = !slot_model->label[0]; // no label under it
        const ui_rect_t icon_place = {UI_SIDE_X + (centred ? UI_SIDE_ICON_CENTRED_LEFT : UI_SIDE_ICON_LEFT),
                                      field_top + (centred ? UI_SIDE_ICON_CENTRED_TOP : UI_SIDE_ICON_TOP),
                                      PNG_ICON_SIZE, PNG_ICON_SIZE};
        return draw_corner_box(screen, UI_SCREEN_WIDTH - 1, field_top, true, false, SIDE_BOX_WIDTH, icon_place,
                               slot_model);
    }
    const bool right = slot & 1;
    const bool bottom = slot & 2;
    const int icon_centre_x = right ? UI_MAIN_END - UI_ICON_CENTRE_X : UI_MAIN_X + UI_ICON_CENTRE_X;
    const int icon_centre_y = bottom ? UI_SCREEN_HEIGHT - UI_ICON_CENTRE_Y : UI_ICON_CENTRE_Y;
    const ui_rect_t icon_place = {icon_centre_x - PNG_ICON_SIZE / 2, icon_centre_y - PNG_ICON_SIZE / 2, PNG_ICON_SIZE,
                                  PNG_ICON_SIZE};
    return draw_corner_box(screen, right ? UI_MAIN_END - 1 : UI_MAIN_X, bottom ? UI_SCREEN_HEIGHT - 1 : 0, right,
                           bottom, MAIN_BOX_WIDTH, icon_place, slot_model);
}

ui_rect_t ui_draw_page_dots(uint16_t *screen, int page, int pages)
{
    const int total_width = (pages - 1) * (PAGE_DOT_SIZE + PAGE_DOT_GAP) + PILL_WIDTH;
    const int start_x = UI_MAIN_CENTRE_X - total_width / 2;
    const int dot_top = UI_DOTS_Y + UI_DOTS_HEIGHT / 2 - PAGE_DOT_SIZE / 2;
    const int left = start_x - 4;
    const int right = start_x + total_width + 4;
    for (int y = UI_DOTS_Y; y < UI_DOTS_Y + UI_DOTS_HEIGHT; y++) {
        for (int x = left; x < right; x++) {
            rgb_t color = s_background[y];
            int dot_x = start_x;
            for (int index = 1; index <= pages; index++) {
                int width = index == page ? PILL_WIDTH : PAGE_DOT_SIZE;
                int coverage = rounded_rect_coverage((float)(x - dot_x), (float)(y - dot_top), (float)width,
                                                     (float)PAGE_DOT_SIZE, PAGE_DOT_SIZE / 2.0f);
                if (coverage) {
                    color = mix(color, index == page ? COLOR_ACCENT : COLOR_OFF, coverage);
                }
                dot_x += width + PAGE_DOT_GAP;
            }
            screen[y * UI_SCREEN_WIDTH + x] = pack_dithered(color, x, y);
        }
    }
    return (ui_rect_t){left, UI_DOTS_Y, right - left, UI_DOTS_HEIGHT};
}

ui_rect_t ui_draw_link_dot(uint16_t *screen, ui_link_t link)
{
    const rgb_t dot_color = link == UI_LINK_ONLINE      ? COLOR_LED_GREEN
                            : link == UI_LINK_ADDRESSED ? COLOR_AMBER
                                                        : COLOR_OFF;
    const bool dot_glows = link == UI_LINK_ONLINE;
    const float centre_y = UI_STATUS_HEIGHT / 2.0f + 0.5f;
    const int left = UI_LINK_DOT_X - LINK_DOT_HALF_BOX;
    const int width = 2 * LINK_DOT_HALF_BOX;
    for (int y = 0; y < UI_STATUS_HEIGHT; y++) {
        const int screen_y = UI_STATUS_Y + y;
        for (int x = 0; x < width; x++) {
            const int screen_x = left + x;
            rgb_t color = s_background[screen_y];
            float offset_x = screen_x + 0.5f - UI_LINK_DOT_X;
            float offset_y = y + 0.5f - centre_y;
            float distance = sqrtf(offset_x * offset_x + offset_y * offset_y);
            int dot_coverage = clamp255((LINK_DOT_RADIUS - distance + 0.5f) * 255.0f);
            if (dot_coverage) {
                color = mix(color, dot_color, dot_coverage);
            }
            if (dot_glows && distance < LINK_GLOW_RADIUS) {
                float falloff = 1.0f - distance / LINK_GLOW_RADIUS;
                color = mix(color, dot_color, clamp255(falloff * falloff * 90.0f));
            }
            screen[screen_y * UI_SCREEN_WIDTH + screen_x] = pack_dithered(color, screen_x, screen_y);
        }
    }
    return (ui_rect_t){left, UI_STATUS_Y, width, UI_STATUS_HEIGHT};
}

// Each panel pixel a 3x3 cell: a 2x2 core and the gap; lit, a bright core with a halo in the gap,
// unlit, a dark core on the bezel.
ui_rect_t ui_draw_oled(uint16_t *screen, const uint8_t *oled)
{
    const rgb_t lit_gap = mix(COLOR_BEZEL, COLOR_DOT_HALO, 110);
    for (int y = 0; y < UI_OLED_HEIGHT; y++) {
        const int screen_y = UI_OLED_Y + y;
        const uint8_t *oled_row = oled + (y / UI_OLED_SCALE) * (OLED_W / 8);
        const bool core_row = y % UI_OLED_SCALE < UI_OLED_SCALE - 1;
        for (int x = 0; x < UI_OLED_WIDTH; x++) {
            const int column = x / UI_OLED_SCALE;
            const bool lit = oled_row[column / 8] & (0x80 >> (column % 8));
            const bool core = core_row && x % UI_OLED_SCALE < UI_OLED_SCALE - 1;
            const rgb_t color = lit ? (core ? COLOR_DOT_LIT : lit_gap) : (core ? COLOR_DOT_UNLIT : COLOR_BEZEL);
            screen[screen_y * UI_SCREEN_WIDTH + UI_OLED_X + x] = pack_dithered(color, UI_OLED_X + x, screen_y);
        }
    }
    return (ui_rect_t){UI_OLED_X, UI_OLED_Y, UI_OLED_WIDTH, UI_OLED_HEIGHT};
}

// Between the left and right quadrants, in a corner band: brighter toward the screen edge.
static void draw_corner_divider(uint16_t *screen, int band_top, bool bottom)
{
    for (int y = 0; y < UI_CORNER_HEIGHT; y++) {
        const int screen_y = band_top + y;
        const int from_edge_y = bottom ? UI_CORNER_HEIGHT - 1 - y : y;
        const rgb_t color = mix(s_background[screen_y], COLOR_TEXT_DIM,
                                10 + 30 * (UI_CORNER_HEIGHT - from_edge_y) / UI_CORNER_HEIGHT);
        for (int x = UI_MAIN_CENTRE_X - 1; x <= UI_MAIN_CENTRE_X; x++) { // the last column of each side
            screen[screen_y * UI_SCREEN_WIDTH + x] = pack_dithered(color, x, screen_y);
        }
    }
}

// Low opacity at rest; the bracket and a soft glow from the corner light up while held; the icon
// (alpha-blended, centred in icon_place, not mirrored) over the glow, under the bracket and the LED, as
// on the RP2350 panel. Only the corner box: the rest of the field does not change. corner_x, corner_y:
// the corner pixel; right / bottom: the box extends left / up from it (mirrored); box_width: the
// box's, icon_place inside it.
static ui_rect_t draw_corner_box(uint16_t *screen, int corner_x, int corner_y, bool right, bool bottom, int box_width,
                                 ui_rect_t icon_place, const ui_slot_model_t *slot_model)
{
    const png_icon_t *image = slot_model->icon_image ? &slot_model->icon_image->image : NULL;
    const int image_left = image ? icon_place.left + (icon_place.width - image->width) / 2 : 0;
    const int image_top = image ? icon_place.top + (icon_place.height - image->height) / 2 : 0;
    const bool led_on = slot_model->led == LEDS_GREEN || slot_model->led == LEDS_RED;
    const int led_level = led_on ? slot_model->led_level : 0; // a fading LED: over the location LED
    const rgb_t led_color = slot_model->led == LEDS_GREEN ? COLOR_LED_GREEN : COLOR_LED_RED;
    const rgb_t led_core_color = mix(led_color, COLOR_WHITE, 70);
    const int glow = slot_model->glow;
    const int bracket_opacity = BRACKET_REST_OPACITY + ((255 - BRACKET_REST_OPACITY) * glow >> 8);
    const rgb_t bracket_color = mix(COLOR_TEXT_DIM, COLOR_ACCENT, glow);

    for (int from_edge_y = 0; from_edge_y < CORNER_BOX_HEIGHT; from_edge_y++) {
        const int screen_y = bottom ? corner_y - from_edge_y : corner_y + from_edge_y;
        const rgb_t background = s_background[screen_y];
        uint16_t *row = screen + screen_y * UI_SCREEN_WIDTH;
        const int image_row = screen_y - image_top;
        const bool image_rows = image && image_row >= 0 && image_row < image->height;
        for (int from_edge_x = 0; from_edge_x < box_width; from_edge_x++) {
            const corner_weights_t *weights =
                from_edge_x < CORNER_BOX_WIDTH ? &s_corner_weights[from_edge_y][from_edge_x] : &k_no_weights;
            const int screen_x = right ? corner_x - from_edge_x : corner_x + from_edge_x;
            rgb_t color = background;
            if (glow && weights->glow) {
                color = mix(color, COLOR_ACCENT, weights->glow * glow >> 8);
            }
            const int image_column = screen_x - image_left;
            if (image_rows && image_column >= 0 && image_column < image->width) {
                const int image_index = image_row * image->width + image_column;
                const uint8_t image_alpha = image->alphas[image_index];
                const rgb_t image_color = unpack_rgb565(image->colors[image_index]);
                color = image_alpha == 255 ? image_color : mix(color, image_color, image_alpha);
            }
            if (weights->bracket) {
                color = mix(color, bracket_color, weights->bracket * bracket_opacity >> 8);
            }
            if (led_level && weights->led_halo) {
                color = mix(color, led_color, weights->led_halo * led_level / 255);
            }
            if (led_level < 255 && slot_model->locate && weights->led_locate) {
                color = mix(color, COLOR_LED_LOCATE, weights->led_locate);
            }
            if (led_level && weights->led_on) {
                color = mix(color, led_core_color, weights->led_on * led_level / 255);
            }
            row[screen_x] = pack_dithered(color, screen_x, screen_y);
        }
    }
    const int left = right ? corner_x + 1 - box_width : corner_x;
    const int top = bottom ? corner_y + 1 - CORNER_BOX_HEIGHT : corner_y;
    return (ui_rect_t){left, top, box_width, CORNER_BOX_HEIGHT};
}

// Between the side fields (each one's last row: its corner box ends above it), fading toward the
// main area; between the main area and the side column (the column's first columns: the right
// quadrants' corner boxes end right before it, the side fields' boxes start after it).
static void draw_side_dividers(uint16_t *screen)
{
    const int side_box_x = UI_SCREEN_WIDTH - SIDE_BOX_WIDTH;
    for (int field = 1; field < PANEL_SIDE_SLOTS; field++) {
        const int divider_y = field * UI_SIDE_FIELD_SIZE - 1;
        for (int x = side_box_x; x < UI_SCREEN_WIDTH; x++) {
            int amount = 40 - 32 * (UI_SCREEN_WIDTH - 1 - x) / UI_SIDE_WIDTH;
            screen[divider_y * UI_SCREEN_WIDTH + x] =
                pack_dithered(mix(s_background[divider_y], COLOR_TEXT_DIM, amount), x, divider_y);
        }
    }
    for (int y = 0; y < UI_SCREEN_HEIGHT; y++) {
        const rgb_t color = mix(s_background[y], COLOR_TEXT_DIM, 30);
        for (int x = UI_SIDE_X; x < side_box_x; x++) {
            screen[y * UI_SCREEN_WIDTH + x] = pack_dithered(color, x, y);
        }
    }
}

// Rounded frame around the dot area (ui_draw_oled draws the dots).
static void draw_bezel(uint16_t *screen)
{
    for (int y = UI_BEZEL_Y - 2; y < UI_BEZEL_Y + UI_BEZEL_HEIGHT + 1; y++) {
        const int bezel_offset_y = y - UI_BEZEL_Y;
        for (int x = UI_BEZEL_X - 2; x < UI_BEZEL_X + UI_BEZEL_WIDTH + 2; x++) {
            const int bezel_offset_x = x - UI_BEZEL_X;
            int coverage = rounded_rect_coverage((float)bezel_offset_x, (float)bezel_offset_y, UI_BEZEL_WIDTH,
                                                 UI_BEZEL_HEIGHT, 10.0f);
            rgb_t color = s_background[y];
            if (coverage) {
                int inner_coverage = rounded_rect_coverage(bezel_offset_x - 1.0f, bezel_offset_y - 1.0f,
                                                           UI_BEZEL_WIDTH - 2.0f, UI_BEZEL_HEIGHT - 2.0f, 9.0f);
                color = mix(color, mix(COLOR_BEZEL_EDGE, COLOR_BEZEL, inner_coverage), coverage);
            }
            screen[y * UI_SCREEN_WIDTH + x] = pack_dithered(color, x, y);
        }
    }
}

// The RP2350 panel's shapes, per pixel centre: glow (1 - d / GLOW_RADIUS)^2 from the corner, the
// L bracket (3 px, round caps), the LED halo and the two LED core sizes in the bracket's crook.
static void compute_corner_weights(void)
{
    const float inset = UI_CORNER_INSET;
    const float arm = UI_CORNER_ARM;
    const float led_x = inset + LED_OFFSET;
    const float led_y = inset + LED_OFFSET;
    for (int from_edge_y = 0; from_edge_y < CORNER_BOX_HEIGHT; from_edge_y++) {
        const float local_y = from_edge_y + 0.5f;
        for (int from_edge_x = 0; from_edge_x < CORNER_BOX_WIDTH; from_edge_x++) {
            const float local_x = from_edge_x + 0.5f;
            corner_weights_t *weights = &s_corner_weights[from_edge_y][from_edge_x];
            float corner_distance = sqrtf(local_x * local_x + local_y * local_y);
            float glow_falloff = corner_distance < GLOW_RADIUS ? 1.0f - corner_distance / GLOW_RADIUS : 0.0f;
            weights->glow = (uint8_t)clamp255(glow_falloff * glow_falloff * GLOW_STRENGTH);
            float bracket_distance = fminf(segment_distance(local_x, local_y, inset, inset, inset + arm, inset),
                                           segment_distance(local_x, local_y, inset, inset, inset, inset + arm));
            weights->bracket = (uint8_t)clamp255((BRACKET_HALF_WIDTH - bracket_distance + 0.5f) * 255.0f);
            float led_offset_x = local_x - led_x;
            float led_offset_y = local_y - led_y;
            float led_distance = sqrtf(led_offset_x * led_offset_x + led_offset_y * led_offset_y);
            float halo_falloff = led_distance < LED_HALO_RADIUS ? 1.0f - led_distance / LED_HALO_RADIUS : 0.0f;
            weights->led_halo = (uint8_t)clamp255(halo_falloff * halo_falloff * 150.0f);
            weights->led_on = (uint8_t)clamp255((4.5f - led_distance + 0.5f) * 255.0f);
            weights->led_locate = (uint8_t)clamp255((3.0f - led_distance + 0.5f) * 255.0f);
        }
    }
}

// Distance from the point to the segment start-end.
static float segment_distance(float point_x, float point_y, float start_x, float start_y, float end_x, float end_y)
{
    float segment_x = end_x - start_x;
    float segment_y = end_y - start_y;
    float offset_x = point_x - start_x;
    float offset_y = point_y - start_y;
    float projection = (offset_x * segment_x + offset_y * segment_y) / (segment_x * segment_x + segment_y * segment_y);
    projection = projection < 0 ? 0 : projection > 1 ? 1 : projection;
    float delta_x = offset_x - projection * segment_x;
    float delta_y = offset_y - projection * segment_y;
    return sqrtf(delta_x * delta_x + delta_y * delta_y);
}

// Coverage (0..255) of a rounded rectangle at pixel (x, y) relative to its top-left corner.
static int rounded_rect_coverage(float x, float y, float width, float height, float radius)
{
    float centre_x = x + 0.5f;
    float centre_y = y + 0.5f;
    if (centre_x < 0 || centre_y < 0 || centre_x > width || centre_y > height) {
        return 0;
    }
    float corner_x = centre_x < radius ? radius - centre_x : centre_x > width - radius ? centre_x - (width - radius) : 0;
    float corner_y = centre_y < radius ? radius - centre_y : centre_y > height - radius ? centre_y - (height - radius) : 0;
    if (corner_x == 0 && corner_y == 0) { // straight edges
        float edge_distance = fminf(fminf(centre_x, width - centre_x), fminf(centre_y, height - centre_y));
        return clamp255(edge_distance * 255.0f + 0.5f * 255.0f);
    }
    float distance = (corner_x > 0 && corner_y > 0) ? sqrtf(corner_x * corner_x + corner_y * corner_y)
                                                    : (corner_x > corner_y ? corner_x : corner_y);
    return clamp255((radius - distance + 0.5f) * 255.0f);
}

// amount 0..255
static rgb_t mix(rgb_t from, rgb_t target, int amount)
{
    return (rgb_t){from.red + ((target.red - from.red) * amount >> 8),
                   from.green + ((target.green - from.green) * amount >> 8),
                   from.blue + ((target.blue - from.blue) * amount >> 8)};
}

// Each channel's level shifted up, without the low bits: pack_dithered() gives the same RGB565 back,
// an opaque icon pixel is shown as it is.
static rgb_t unpack_rgb565(uint16_t color)
{
    return (rgb_t){(color >> 11) << 3, (color >> 5 & 0x3f) << 2, (color & 0x1f) << 3};
}

static int clamp255(float value)
{
    return value <= 0.0f ? 0 : value >= 255.0f ? 255 : (int)value;
}

// Below the RGB565 step, a 4x4 Bayer threshold decides between the two nearest levels.
static uint16_t pack_dithered(rgb_t color, int x, int y)
{
    static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int threshold = bayer[y & 3][x & 3];
    int red = color.red + (threshold >> 1);
    int green = color.green + (threshold >> 2);
    int blue = color.blue + (threshold >> 1);
    red = red > 255 ? 255 : red;
    green = green > 255 ? 255 : green;
    blue = blue > 255 ? 255 : blue;
    return (uint16_t)((red & 0xf8) << 8 | (green & 0xfc) << 3 | blue >> 3);
}
