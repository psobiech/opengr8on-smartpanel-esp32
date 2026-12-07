// Fingers (up to GT911_MAX_POINTS), tracked by the GT911's track id. The fields (ui.h): the main
// area's four quadrants (slot 0..3, the outer half of the OLED included; a finger starting in the middle of
// the OLED presses nothing, it can only swipe) and the side column's fields (slot 4..7, top to
// bottom); each finger keeps the field it started on, which is pressed
// while at least one finger holds it. A press is committed only once the finger has stayed within
// DRAG_PX of its start for PRESS_DELAY_US (or lifted earlier: a tap, pressed as soon as the finger is
// gone), so a drag never reaches the CLU. A finger moving DRAG_PX is a drag and counts no more; if it was already pressed, the press is
// released (an ordinary release for the CLU). A drag of SWIPE_PX is a gesture (PANEL OnGesture*, by
// its main axis); sideways it also flips the page in PageControlMode 1 (the core).
// A finger is gone after RELEASE_DEBOUNCE_US without it in the reports, or when reports stop for
// STALE_REPORT_US. Any finger on the glass restarts the display's ProximityTimeout and wakes the
// display; the touch that wakes a blank display presses nothing (the user could not see what they
// tapped).
#include "touch.h"

#include <stdbool.h>
#include <stdlib.h>

#include "display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "gt911.h"
#include "loop_stats.h"
#include "sdkconfig.h"
#include "ui.h"
#include "ui_model.h"

#define DRAG_PX             24
#define SWIPE_PX            80
#define PRESS_DELAY_US      80000
#define RELEASE_DEBOUNCE_US 40000
#define STALE_REPORT_US     150000
#define SWIPE_ONLY_WIDTH    (UI_OLED_WIDTH / 2) // middle of the OLED: swipes only
#define SWIPE_ONLY_HEIGHT   (UI_OLED_HEIGHT / 2)
#define FIELD_SWIPE_ONLY    (-1)
#define FIELD_NONE          (-2) // a drag, or outside the screen: presses nothing

#define TOUCH_TASK_STACK_BYTES 4096
#define TOUCH_TASK_PRIORITY    5
#define TOUCH_TASK_CORE        1 // with LVGL; core 0 runs the TFBUS task

_Static_assert(CONFIG_PANEL_TOUCH_LEAVE_LEVEL < CONFIG_PANEL_TOUCH_LEVEL,
               "the GT911 leave level must be below the touch level (menuconfig: Touch)");

typedef struct {
    bool used;
    uint8_t track_id;
    int field; // field_at() at touch-down; FIELD_NONE once it became a drag
    bool pressed; // press committed to the panel
    bool swiped;
    int start_x;
    int start_y;
    uint64_t down_us;
    uint64_t gone_since_us; // 0: in the last report
} finger_t;

static const char *TAG = "touch";

static panel_t *s_panel;
static SemaphoreHandle_t s_panel_lock;
static finger_t s_fingers[GT911_MAX_POINTS];
static gt911_report_t s_report; // the latest report: the fingers stay until the next one
static uint64_t s_report_us;
static bool s_swallowing; // a touch woke the blank display: nothing reaches the fields until it lifts
static uint64_t s_last_touch_us;

static void touch_task(void *argument);
static void poll(uint64_t now_us);
static bool swallow_waking_touch(int point_count, uint64_t now_us);
static void update_fingers(const gt911_point_t *points, int point_count, uint64_t now_us);
static void track(const gt911_point_t *point, uint64_t now_us);
static void lift(finger_t *finger, uint64_t now_us);
static int field_at(int x, int y);
static void press(finger_t *finger);
static int fingers_on(int field);

esp_err_t touch_start(panel_t *panel, SemaphoreHandle_t panel_lock, i2c_master_bus_handle_t bus)
{
    s_panel = panel;
    s_panel_lock = panel_lock;
    esp_err_t result = gt911_init(bus);
    bool changed = false;
    if (result == ESP_OK) {
        result = gt911_set_levels(CONFIG_PANEL_TOUCH_LEVEL, CONFIG_PANEL_TOUCH_LEAVE_LEVEL, &changed);
    }
    if (result != ESP_OK) {
        return result;
    }
    if (changed) {
        ESP_LOGI(TAG, "GT911 touch level %d, leave level %d written", CONFIG_PANEL_TOUCH_LEVEL,
                 CONFIG_PANEL_TOUCH_LEAVE_LEVEL);
    }
    BaseType_t created = xTaskCreatePinnedToCore(touch_task, "touch", TOUCH_TASK_STACK_BYTES, NULL,
                                                 TOUCH_TASK_PRIORITY, NULL, TOUCH_TASK_CORE);
    return created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

static void touch_task(void *argument)
{
    (void)argument;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TOUCH_POLL_MS));
        int64_t poll_start_us = esp_timer_get_time();
        poll((uint64_t)poll_start_us);
        loop_stats_step_done("touch", poll_start_us); // the GT911 read and the panel lock wait
    }
}

// A read error counts as no new report: the fingers stay until STALE_REPORT_US passes.
static void poll(uint64_t now_us)
{
    gt911_report_t report;
    bool has_report = false;
    if (gt911_read(&report, &has_report) == ESP_OK && has_report) {
        s_report = report;
        s_report_us = now_us;
    }
    int point_count = now_us - s_report_us < STALE_REPORT_US ? s_report.point_count : 0;
    xSemaphoreTake(s_panel_lock, portMAX_DELAY);
    if (!swallow_waking_touch(point_count, now_us)) {
        update_fingers(s_report.point, point_count, now_us);
    }
    xSemaphoreGive(s_panel_lock);
}

// Any finger restarts the countdown and wakes the display. Waking a blank display starts the
// swallowing, which lasts until no finger was seen for RELEASE_DEBOUNCE_US. Panel lock held; true
// while the touch must not reach the fields.
static bool swallow_waking_touch(int point_count, uint64_t now_us)
{
    if (point_count > 0) {
        bool blank = ui_model_sleep(s_panel, now_us) == UI_BLANK;
        if (panel_display_touch(s_panel, now_us) && blank) {
            s_swallowing = true;
        }
        s_last_touch_us = now_us;
    } else if (s_swallowing && now_us - s_last_touch_us >= RELEASE_DEBOUNCE_US) {
        s_swallowing = false;
    }
    return s_swallowing;
}

// Panel lock held.
static void update_fingers(const gt911_point_t *points, int point_count, uint64_t now_us)
{
    for (int i = 0; i < point_count; i++) {
        track(&points[i], now_us);
    }
    for (int i = 0; i < GT911_MAX_POINTS; i++) {
        finger_t *finger = &s_fingers[i];
        bool seen = false;
        for (int point = 0; point < point_count; point++) {
            seen = seen || points[point].track_id == finger->track_id;
        }
        if (finger->used && !seen) {
            lift(finger, now_us);
        }
    }
}

// A finger in this report: new (its field at touch-down), still within DRAG_PX, a drag, a swipe.
static void track(const gt911_point_t *point, uint64_t now_us)
{
    finger_t *finger = NULL;
    for (int i = 0; i < GT911_MAX_POINTS && !finger; i++) {
        if (s_fingers[i].used && s_fingers[i].track_id == point->track_id) {
            finger = &s_fingers[i];
        }
    }
    for (int i = 0; i < GT911_MAX_POINTS && !finger; i++) {
        if (!s_fingers[i].used) {
            finger = &s_fingers[i];
            *finger = (finger_t){.used = true, .track_id = point->track_id, .field = field_at(point->x, point->y),
                                 .start_x = point->x, .start_y = point->y, .down_us = now_us};
        }
    }
    if (!finger) {
        return; // more points than fingers: cannot happen with GT911_MAX_POINTS of both
    }
    finger->gone_since_us = 0;
    int move_x = point->x - finger->start_x;
    int move_y = point->y - finger->start_y;
    if (finger->field != FIELD_NONE && move_x * move_x + move_y * move_y > DRAG_PX * DRAG_PX) {
        int dragged_field = finger->field;
        bool was_pressed = finger->pressed;
        finger->field = FIELD_NONE;
        finger->pressed = false;
        if (was_pressed && fingers_on(dragged_field) == 0) {
            panel_touch_cancel(s_panel, dragged_field, now_us);
        }
    }
    if (finger->field >= 0 && !finger->pressed && now_us - finger->down_us >= PRESS_DELAY_US) {
        press(finger);
    }
    if (!finger->swiped && (abs(move_x) > SWIPE_PX || abs(move_y) > SWIPE_PX)) {
        finger->swiped = true;
        panel_gesture_t gesture = abs(move_x) >= abs(move_y)
                                      ? (move_x < 0 ? PANEL_GESTURE_LEFT : PANEL_GESTURE_RIGHT)
                                      : (move_y < 0 ? PANEL_GESTURE_UP : PANEL_GESTURE_DOWN);
        panel_gesture(s_panel, gesture, now_us);
    }
}

// Not in this report: a tap shorter than PRESS_DELAY_US is pressed at once (no wait for the
// debounce: that would delay every tap); released after RELEASE_DEBOUNCE_US. Back within the
// debounce, the finger goes on as before (a tap became a hold).
static void lift(finger_t *finger, uint64_t now_us)
{
    if (finger->field >= 0 && !finger->pressed) {
        press(finger);
    }
    if (!finger->gone_since_us) {
        finger->gone_since_us = now_us;
    }
    if (now_us - finger->gone_since_us < RELEASE_DEBOUNCE_US) {
        return;
    }
    bool was_pressed = finger->pressed;
    finger->used = false;
    if (was_pressed && fingers_on(finger->field) == 0) {
        panel_touch(s_panel, finger->field, false, now_us);
    }
}

static int field_at(int x, int y)
{
    if (x < 0 || y < 0 || x >= DISPLAY_H_RES || y >= DISPLAY_V_RES) {
        return FIELD_NONE;
    }
    if (x >= UI_SIDE_X) {
        return PANEL_PAGE_SLOTS + y / UI_SIDE_FIELD_SIZE;
    }
    if (abs(x - UI_MAIN_CENTRE_X) < SWIPE_ONLY_WIDTH / 2 && abs(y - DISPLAY_V_RES / 2) < SWIPE_ONLY_HEIGHT / 2) {
        return FIELD_SWIPE_ONLY;
    }
    return (x >= UI_MAIN_CENTRE_X) | (y >= DISPLAY_V_RES / 2) << 1;
}

// The field is pressed (from the finger's touch-down time) by its first finger.
static void press(finger_t *finger)
{
    finger->pressed = true;
    if (fingers_on(finger->field) == 1) {
        panel_touch(s_panel, finger->field, true, finger->down_us);
    }
}

static int fingers_on(int field)
{
    int count = 0;
    for (int i = 0; i < GT911_MAX_POINTS; i++) {
        count += s_fingers[i].used && s_fingers[i].pressed && s_fingers[i].field == field;
    }
    return count;
}
