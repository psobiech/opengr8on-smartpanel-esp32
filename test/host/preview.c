// Renders the screen on the host for the README (make -C test/host preview -> docs/screenshot_*.png):
// the firmware's UI (main/ui.c, included; main/ui_draw.c, main/ui_model.c linked) drawn by the real
// LVGL from a real panel core state, the button icons decoded from fixtures/ by the firmware's PNG
// decoder. The LVGL port, the locks, the clock, the icon cache and the backlight are faked.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "../../main/ui.c"

#define FAKE_LOCK      ((SemaphoreHandle_t)0x10)
#define PREVIEW_SERIAL 0x0f05e9cau
#define START_US       100000000ll

typedef struct {
    const char *name; // the CLU's icon name, fixtures/<name>.png
    icon_t icon;
} preview_icon_t;

// Direct mode: LVGL renders straight into this frame (stride = the screen width)
static uint16_t s_frame[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT] __attribute__((aligned(64)));
static int64_t s_now_us = START_US;
static preview_icon_t s_icons[] = {{.name = "bulb_on"}, {.name = "bulb_off"}};

static void set_online_scene(panel_t *panel);
static void set_waiting_scene(panel_t *panel);
static void set_button(panel_t *panel, int button, const char *label, const char *icon, led_state_t led);
static void render_to(const char *directory, const char *name);
static void write_chunk(FILE *file, const char *type, const uint8_t *data, size_t data_length);
static void load_icons(void);
static void on_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels);

int main(int argc, char **argv)
{
    const char *directory = argc > 1 ? argv[1] : ".";
    lv_init();
    lv_display_t *display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
    lv_display_set_buffers(display, s_frame, NULL, sizeof s_frame, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, on_flush);
    load_icons();

    static panel_t panel;
    panel_init(&panel, PREVIEW_SERIAL);
    ui_start(&panel, FAKE_LOCK);

    set_online_scene(&panel);
    render_to(directory, "screenshot_online");
    set_waiting_scene(&panel);
    render_to(directory, "screenshot_waiting");
    return EXIT_SUCCESS;
}

// Addressed and polled, page 1, "Rolety" held, CLU-drawn text on the OLED.
static void set_online_scene(panel_t *panel)
{
    set_button(panel, 0, "Światło", "bulb_on", LEDS_GREEN);
    set_button(panel, 1, "Rolety", "bulb_off", LEDS_OFF);
    set_button(panel, 2, "", "", LEDS_OFF);
    set_button(panel, 3, "Scena TV", "bulb_on", LEDS_RED);
    set_button(panel, 4, "Kuchnia", "bulb_off", LEDS_OFF);
    set_button(panel, 5, "Łazienka", "", LEDS_GREEN);
    set_button(panel, 6, "Wentylacja", "", LEDS_OFF);
    set_button(panel, 7, "Ogród", "bulb_on", LEDS_OFF);
    set_button(panel, 12, "Brama", "bulb_off", LEDS_OFF);
    set_button(panel, 13, "Garaż", "", LEDS_GREEN);
    set_button(panel, 14, "Alarm", "", LEDS_RED);
    set_button(panel, 15, "Noc", "", LEDS_OFF);
    panel->address = 18;
    panel->last_poll_us = (uint64_t)(s_now_us - 100000);
    panel->has_temperature = true;
    panel->temperature_centi = 2340;
    panel_oled_text(panel->oled_shown, 4, 4, 2, "21.5\x7f" "C"); // 0x7f: the panel font's degree
    panel_oled_text(panel->oled_shown, 4, 30, 1, "Salon  |  50%");
    panel_oled_text(panel->oled_shown, 4, 46, 1, "Rolety: otwarte");
    panel_touch(panel, 1, true, (uint64_t)s_now_us);
}

// Not addressed (the SN shown), page 2, nothing held, no temperature yet.
static void set_waiting_scene(panel_t *panel)
{
    panel_touch(panel, 1, false, (uint64_t)s_now_us);
    s_now_us += 1000000; // the press glow faded
    panel->address = 0;
    panel->last_poll_us = 0;
    panel->has_temperature = false;
    panel->page = 2;
}

static void set_button(panel_t *panel, int button, const char *label, const char *icon, led_state_t led)
{
    snprintf(panel->label[button], sizeof panel->label[button], "%s", label);
    snprintf(panel->icon_a[button], sizeof panel->icon_a[button], "%s", icon);
    panel->led[button] = led;
}

// The panel state into the UI model and on the screen, the frame as an 8-bit RGB PNG (RGB565
// widened; every row with filter 0, deflated by zlib).
static void render_to(const char *directory, const char *name)
{
    refresh();
    lv_refr_now(NULL);
    enum { ROW_BYTES = 1 + 3 * UI_SCREEN_WIDTH };
    static uint8_t rows[ROW_BYTES * UI_SCREEN_HEIGHT];
    for (int y = 0; y < UI_SCREEN_HEIGHT; y++) {
        uint8_t *row = &rows[y * ROW_BYTES];
        row[0] = 0; // filter: none
        for (int x = 0; x < UI_SCREEN_WIDTH; x++) {
            uint16_t color = s_frame[y * UI_SCREEN_WIDTH + x];
            row[1 + 3 * x] = (uint8_t)((color >> 8 & 0xf8) | (color >> 13));
            row[2 + 3 * x] = (uint8_t)((color >> 3 & 0xfc) | (color >> 9 & 3));
            row[3 + 3 * x] = (uint8_t)((color << 3 & 0xf8) | (color >> 2 & 7));
        }
    }
    static uint8_t deflated[sizeof rows + sizeof rows / 1000 + 64];
    uLongf deflated_length = sizeof deflated;
    if (compress2(deflated, &deflated_length, rows, sizeof rows, Z_BEST_COMPRESSION) != Z_OK) {
        fprintf(stderr, "%s: deflate failed\n", name);
        exit(EXIT_FAILURE);
    }

    char path[512];
    snprintf(path, sizeof path, "%s/%s.png", directory, name);
    FILE *file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "%s: cannot write\n", path);
        exit(EXIT_FAILURE);
    }
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    const uint8_t header[13] = {0, 0, UI_SCREEN_WIDTH >> 8, UI_SCREEN_WIDTH & 0xff,
                                0, 0, UI_SCREEN_HEIGHT >> 8, UI_SCREEN_HEIGHT & 0xff,
                                8, 2, 0, 0, 0}; // 8-bit RGB, deflate, no interlace
    fwrite(signature, 1, sizeof signature, file);
    write_chunk(file, "IHDR", header, sizeof header);
    write_chunk(file, "IDAT", deflated, deflated_length);
    write_chunk(file, "IEND", NULL, 0);
    fclose(file);
}

// Length, type, data, CRC-32 of type and data; numbers big-endian.
static void write_chunk(FILE *file, const char *type, const uint8_t *data, size_t data_length)
{
    const uint8_t length_bytes[4] = {(uint8_t)(data_length >> 24), (uint8_t)(data_length >> 16),
                                     (uint8_t)(data_length >> 8), (uint8_t)data_length};
    uLong checksum = crc32(0, (const Bytef *)type, 4);
    if (data_length) {
        checksum = crc32(checksum, data, (uInt)data_length);
    }
    const uint8_t checksum_bytes[4] = {(uint8_t)(checksum >> 24), (uint8_t)(checksum >> 16),
                                       (uint8_t)(checksum >> 8), (uint8_t)checksum};
    fwrite(length_bytes, 1, 4, file);
    fwrite(type, 1, 4, file);
    if (data_length) {
        fwrite(data, 1, data_length, file);
    }
    fwrite(checksum_bytes, 1, 4, file);
}

// The button icons through the firmware's decoder (fixtures: tools/gen_png_fixtures.py).
static void load_icons(void)
{
    static uint8_t work[48 * 1024];
    for (size_t i = 0; i < sizeof s_icons / sizeof s_icons[0]; i++) {
        char path[64];
        snprintf(path, sizeof path, "fixtures/%s.png", s_icons[i].name);
        FILE *file = fopen(path, "rb");
        size_t file_length = file ? fread(work, 1, sizeof work, file) : 0;
        if (file) {
            fclose(file);
        }
        s_icons[i].icon.id = (uint32_t)i + 1;
        png_icon_result_t result = png_icon_decode(work, file_length, sizeof work, false, &s_icons[i].icon.image);
        if (result != PNG_ICON_OK) {
            fprintf(stderr, "%s: %s\n", path, png_icon_result_text(result));
            exit(EXIT_FAILURE);
        }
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
    (void)on;
    return ESP_OK;
}

void host_log(char level, const char *tag, const char *format, ...)
{
    fprintf(stderr, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}

bool lvgl_port_lock(uint32_t timeout_ms)
{
    (void)timeout_ms;
    return true;
}

void lvgl_port_unlock(void)
{
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
{
    (void)semaphore;
    (void)ticks_to_wait;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    return pdTRUE;
}

int64_t esp_timer_get_time(void)
{
    return s_now_us;
}

const icon_t *icons_find(const char *name)
{
    for (size_t i = 0; i < sizeof s_icons / sizeof s_icons[0]; i++) {
        if (strcmp(name, s_icons[i].name) == 0) {
            return &s_icons[i].icon;
        }
    }
    return NULL;
}

void loop_stats_step_done(const char *step_name, int64_t step_start_us)
{
    (void)step_name;
    (void)step_start_us;
}
