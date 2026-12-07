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
// tapped). A palm (the GT911's large-touch flag, a contact of CONFIG_PANEL_PALM_SIZE, or PALM_CONTACTS
// contacts at once) cancels the fingers' presses and holds button 1 (PALM_BUTTON), on any page, the
// display blank or not, until the touch lifts (as a finger on its field: a quick palm is a click, a
// long one a hold); the rest of that touch presses nothing. Each touch is logged when it ends (its
// largest contact, most contacts at once, the large-touch flag), to tune the palm detection.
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
#define PALM_BUTTON         0    // button 1
#ifdef CONFIG_PANEL_PALM_BY_CONTACTS
#define PALM_CONTACTS CONFIG_PANEL_PALM_CONTACTS
#else
#define PALM_CONTACTS (GT911_MAX_POINTS + 1) // never
#endif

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
static bool s_swallowing; // a touch woke the blank display, or a palm: nothing reaches the fields until it lifts
static bool s_palm_holding; // this touch's palm holds PALM_BUTTON until it lifts
static uint64_t s_last_touch_us;
static struct { // the current touch, for its log line at the end
    bool active;
    int largest_size;
    int most_contacts;
    bool large_touch;
} s_touch;

static void touch_task(void *argument);
static void poll(uint64_t now_us);
static bool swallow_touch(bool touching, bool palm, uint64_t now_us);
static void hold_for_palm(uint64_t now_us);
static int largest_size(const gt911_report_t *report);
static void note_touch(bool touching, uint64_t now_us);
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
    bool fresh = now_us - s_report_us < STALE_REPORT_US;
    int point_count = fresh ? s_report.point_count : 0;
    bool palm = fresh && (s_report.large_touch || largest_size(&s_report) >= CONFIG_PANEL_PALM_SIZE ||
                          point_count >= PALM_CONTACTS);
    bool touching = point_count > 0 || palm;
    xSemaphoreTake(s_panel_lock, portMAX_DELAY);
    if (!swallow_touch(touching, palm, now_us)) {
        update_fingers(s_report.point, point_count, now_us);
    }
    xSemaphoreGive(s_panel_lock);
    note_touch(touching, now_us);
}

// Any touch restarts the countdown and wakes the display. Waking a blank display, or a palm,
// starts the swallowing, which lasts until nothing was seen for RELEASE_DEBOUNCE_US; the first palm
// in it holds PALM_BUTTON, released with the end of the swallowing. Panel lock held; true while the
// touch must not reach the fields.
static bool swallow_touch(bool touching, bool palm, uint64_t now_us)
{
    if (touching) {
        bool blank = ui_model_sleep(s_panel, now_us) == UI_BLANK;
        if (panel_display_touch(s_panel, now_us) && blank) {
            s_swallowing = true;
        }
        if (palm && !s_palm_holding) {
            hold_for_palm(now_us);
            s_palm_holding = true;
            s_swallowing = true;
        }
        s_last_touch_us = now_us;
    } else if (s_swallowing && now_us - s_last_touch_us >= RELEASE_DEBOUNCE_US) {
        s_swallowing = false;
        if (s_palm_holding) {
            s_palm_holding = false;
            panel_button_hold(s_panel, PALM_BUTTON, false, now_us);
            ESP_LOGI(TAG, "palm lifted: button %d released", PALM_BUTTON + 1);
        }
    }
    return s_swallowing;
}

// The fingers' presses are cancelled (for the CLU an ordinary release) and the fingers forgotten:
// they press nothing more, not even on the lift.
static void hold_for_palm(uint64_t now_us)
{
    for (int i = 0; i < GT911_MAX_POINTS; i++) {
        finger_t *finger = &s_fingers[i];
        if (finger->used && finger->pressed) {
            panel_touch_cancel(s_panel, finger->field, now_us);
        }
        finger->used = false;
    }
    panel_button_hold(s_panel, PALM_BUTTON, true, now_us);
    ESP_LOGI(TAG, "palm (%d contacts, largest %d, GT911 large touch %d): button %d held", s_report.point_count,
             largest_size(&s_report), s_report.large_touch, PALM_BUTTON + 1);
}

static int largest_size(const gt911_report_t *report)
{
    int largest = 0;
    for (int i = 0; i < report->point_count; i++) {
        if (report->point[i].size > largest) {
            largest = report->point[i].size;
        }
    }
    return largest;
}

// A touch lasts until nothing was seen for RELEASE_DEBOUNCE_US (s_last_touch_us, kept by
// swallow_touch); logged when it ends. Not under the panel lock (the log is slow).
static void note_touch(bool touching, uint64_t now_us)
{
    if (touching) {
        int size = largest_size(&s_report);
        s_touch.active = true;
        s_touch.largest_size = size > s_touch.largest_size ? size : s_touch.largest_size;
        s_touch.most_contacts =
            s_report.point_count > s_touch.most_contacts ? s_report.point_count : s_touch.most_contacts;
        s_touch.large_touch = s_touch.large_touch || s_report.large_touch;
    } else if (s_touch.active && now_us - s_last_touch_us >= RELEASE_DEBOUNCE_US) {
        ESP_LOGI(TAG, "touch ended: largest contact %d, %d contacts at most, GT911 large touch %d",
                 s_touch.largest_size, s_touch.most_contacts, s_touch.large_touch);
        s_touch.active = false;
        s_touch.largest_size = 0;
        s_touch.most_contacts = 0;
        s_touch.large_touch = false;
    }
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
