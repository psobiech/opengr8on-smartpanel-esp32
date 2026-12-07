// Host tests for the finger handling (main/touch.c, included) with the real panel core and a
// scripted GT911 (main/gt911.c faked: its own test covers it): start-up (GT911 init, levels from
// menuconfig, task on core 1) and its errors, the main area's quadrant fields, the side fields and the
// swipe-only middle of the OLED,
// press after 80 ms or on a tap, release debounce, several fingers on one field, drags (no press, or
// the press cancelled), swipes (gestures, page flip), stale reports, display activity, the touch
// that wakes a blank display swallowed (not a dimmed one), the palm (large contact, GT911 flag or
// several contacts: button 1 held until it lifts, the rest of the touch swallowed), the log line of
// each touch, the task loop.
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_palm_contacts = 3;
#define CONFIG_PANEL_PALM_CONTACTS s_palm_contacts

#include "../../main/touch.c"

#define FAKE_LOCK ((SemaphoreHandle_t)0x10)
#define FAKE_BUS  ((i2c_master_bus_handle_t)0x20)
#define MS        1000ull

static int failures;

static panel_t s_test_panel;
static char s_calls[256];
static char s_logs[512];
static esp_err_t s_init_result = ESP_OK;
static esp_err_t s_levels_result = ESP_OK;
static bool s_levels_changed;
static uint8_t s_touch_level, s_leave_level;
static BaseType_t s_task_result = pdPASS;
static void (*s_created_task)(void *);
static const char *s_created_task_name;
static UBaseType_t s_created_task_priority;
static BaseType_t s_created_task_core;
static gt911_report_t s_next_report;
static bool s_next_has_report;
static esp_err_t s_read_result = ESP_OK;
static uint64_t s_read_duration_us; // the clock advances by this in each GT911 read
static const char *s_step_name;     // the last step reported to loop_stats
static int64_t s_step_us;
static int s_steps;
static int s_lock_depth;
static uint64_t s_now_us = 10000 * MS;
static int s_delays_left;
static TickType_t s_last_delay;
static jmp_buf s_task_end;

static void test_start(void);
static void test_start_errors(void);
static void test_hold(void);
static void test_tap(void);
static void test_fields(void);
static void test_fingers_share_a_field(void);
static void test_drag(void);
static void test_swipe(void);
static void test_stale_and_errors(void);
static void test_waking_touch(void);
static void test_palm(void);
static void test_task(void);
static void fingers(int point_count, ...);
static void palm(uint16_t size, bool large_touch);
// One new report: a contact of this size at (200, 100), track id 1, with or without the GT911's
// large-touch flag; a size of 0: no points, only the flag.
static void palm(uint16_t size, bool large_touch)
{
    s_next_report = (gt911_report_t){.large_touch = large_touch};
    if (size) {
        s_next_report.point_count = 1;
        s_next_report.point[0] = (gt911_point_t){.x = 200, .y = 100, .size = size, .track_id = 1};
    }
    s_next_has_report = true;
    poll(s_now_us);
}

static void no_new_report(uint64_t after_us);
static void lift_all(void);
static bool button_toggled(int button);
static void check(const char *name, int condition);

int main(void)
{
    panel_init(&s_test_panel, 0x0f05e9ca);
    for (int button = 0; button < PANEL_BUTTONS; button++) {
        s_test_panel.button_mode[button] = BUTTON_MODE_BISTABLE; // a committed press toggles the value
    }

    test_start();
    test_start_errors();
    test_hold();
    test_tap();
    test_fields();
    test_fingers_share_a_field();
    test_drag();
    test_swipe();
    test_stale_and_errors();
    test_waking_touch();
    test_palm();
    test_task();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_start(void)
{
    s_levels_changed = true;
    check("start: ok", touch_start(&s_test_panel, FAKE_LOCK, FAKE_BUS) == ESP_OK);
    check("start: GT911 on the board bus, then the levels from menuconfig, then the task",
          strcmp(s_calls, "init; levels; task; ") == 0 && s_touch_level == 60 && s_leave_level == 40);
    check("start: task 'touch' on core 1, priority 5",
          s_created_task == touch_task && strcmp(s_created_task_name, "touch") == 0 && s_created_task_core == 1 &&
              s_created_task_priority == 5);
    check("start: written levels logged",
          strcmp(s_logs, "I touch: GT911 touch level 60, leave level 40 written\n") == 0);

    s_calls[0] = s_logs[0] = '\0';
    s_levels_changed = false;
    touch_start(&s_test_panel, FAKE_LOCK, FAKE_BUS);
    check("start: levels already set, nothing logged", s_logs[0] == '\0');
}

static void test_start_errors(void)
{
    s_calls[0] = '\0';
    s_init_result = ESP_ERR_NOT_FOUND;
    check("start: GT911 not found, returned, no task",
          touch_start(&s_test_panel, FAKE_LOCK, FAKE_BUS) == ESP_ERR_NOT_FOUND && strcmp(s_calls, "init; ") == 0);
    s_init_result = ESP_OK;

    s_calls[0] = '\0';
    s_levels_result = ESP_ERR_TIMEOUT;
    check("start: level write error, returned, no task",
          touch_start(&s_test_panel, FAKE_LOCK, FAKE_BUS) == ESP_ERR_TIMEOUT &&
              strcmp(s_calls, "init; levels; ") == 0);
    s_levels_result = ESP_OK;

    s_task_result = pdFAIL;
    check("start: task not created", touch_start(&s_test_panel, FAKE_LOCK, FAKE_BUS) == ESP_ERR_NO_MEM);
    s_task_result = pdPASS;
}

// Pressed after 80 ms without moving, held while the finger stays, released 40 ms after it lifts.
static void test_hold(void)
{
    uint64_t activity_before = s_test_panel.display_activity_us;
    fingers(1, 1, 200, 100);
    check("hold: not pressed at touch-down", !s_test_panel.slot_down[0]);
    check("hold: any finger restarts the display countdown", s_test_panel.display_activity_us > activity_before);
    s_now_us += 70 * MS;
    fingers(1, 1, 210, 105); // within 24 px
    check("hold: not pressed before 80 ms", !s_test_panel.slot_down[0]);
    s_now_us += 10 * MS;
    fingers(1, 1, 210, 105);
    check("hold: pressed after 80 ms", s_test_panel.slot_down[0] && button_toggled(0));
    s_now_us += 10 * MS;
    fingers(0);
    check("hold: still pressed right after the lift (debounce)", s_test_panel.slot_down[0]);
    s_now_us += 30 * MS;
    fingers(0);
    check("hold: still pressed 30 ms after the lift", s_test_panel.slot_down[0]);
    s_now_us += 10 * MS;
    fingers(0);
    check("hold: released 40 ms after the lift", !s_test_panel.slot_down[0]);
    s_test_panel.button_values = 0;
    s_now_us += 10 * MS;
    fingers(1, 1, 200, 100);
    s_now_us += 10 * MS;
    fingers(0);
    s_now_us += 20 * MS;
    fingers(1, 1, 200, 100);
    s_now_us += 60 * MS;
    fingers(1, 1, 200, 100);
    check("hold: a gap shorter than the debounce keeps the finger: pressed (as a tap), held, one press",
          s_test_panel.slot_down[0] && button_toggled(0));
    lift_all();
}

// Shorter than 80 ms: pressed as soon as the finger is gone, released after the debounce.
static void test_tap(void)
{
    s_test_panel.button_values = 0;
    fingers(1, 2, 600, 100);
    s_now_us += 30 * MS;
    fingers(1, 2, 600, 100);
    check("tap: nothing while the finger is on", !s_test_panel.slot_down[1] && !button_toggled(1));
    s_now_us += 10 * MS;
    fingers(0);
    check("tap: pressed in the first report without the finger", s_test_panel.slot_down[1] && button_toggled(1));
    s_now_us += 30 * MS;
    fingers(0);
    check("tap: held through the debounce", s_test_panel.slot_down[1]);
    s_now_us += 10 * MS;
    fingers(0);
    check("tap: released 40 ms after the finger is gone", !s_test_panel.slot_down[1] && button_toggled(1));
    lift_all();
}

// The main area's quadrants (x 0..679), the outer half of the OLED included; the middle of the
// OLED swipes only; the side fields (x 680..799, 120x120 each, top to bottom); off-screen points
// press nothing.
static void test_fields(void)
{
    static const struct {
        int x, y, field;
    } cases[] = {
        {0, 0, 0},       {339, 239, -1},   {340, 0, 1},     {679, 479, 3},   {0, 479, 2},
        {180, 240, 2},   {600, 200, 1},    {340, 240, -1},  {245, 193, -1},  {244, 240, 2},
        {340, 192, 1},   {340, 288, 3},    {680, 0, 4},     {799, 119, 4},   {680, 120, 5},
        {740, 300, 6},   {799, 479, 7},    {800, 100, -2},  {-1, 100, -2},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char name[64];
        snprintf(name, sizeof name, "fields: (%d, %d) -> %d", cases[i].x, cases[i].y, cases[i].field);
        check(name, field_at(cases[i].x, cases[i].y) == cases[i].field);
    }

    s_test_panel.button_values = 0;
    s_palm_contacts = GT911_MAX_POINTS + 1; // palm by contacts off
    fingers(5, 1, 600, 100, 2, 200, 400, 3, 600, 400, 4, 340, 240, 5, 740, 300);
    s_now_us += 80 * MS;
    fingers(5, 1, 600, 100, 2, 200, 400, 3, 600, 400, 4, 340, 240, 5, 740, 300);
    s_palm_contacts = 3;
    check("fields: four fingers press four fields at once",
          s_test_panel.slot_down[1] && s_test_panel.slot_down[2] && s_test_panel.slot_down[3] &&
              s_test_panel.slot_down[6] && !s_test_panel.slot_down[0]);
    check("fields: a side field presses its button on any page (slot 6: button 14)", button_toggled(14));
    check("fields: the middle of the OLED presses nothing", !button_toggled(0));
    lift_all();
}

// A field is held while any of its fingers is; pressed once.
static void test_fingers_share_a_field(void)
{
    s_test_panel.button_values = 0;
    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    fingers(2, 1, 200, 100, 2, 100, 150);
    s_now_us += 80 * MS;
    fingers(2, 1, 200, 100, 2, 100, 150);
    check("share: two fingers, one press", s_test_panel.slot_down[0] && button_toggled(0));
    fingers(1, 2, 100, 150);
    s_now_us += 40 * MS;
    fingers(1, 2, 100, 150);
    check("share: one finger lifted, the field still held", s_test_panel.slot_down[0]);
    lift_all();
    check("share: released with the last finger", !s_test_panel.slot_down[0] && button_toggled(0));
}

static void test_drag(void)
{
    s_test_panel.button_values = 0;
    fingers(1, 1, 200, 100);
    s_now_us += 40 * MS;
    fingers(1, 1, 220, 120); // 28 px
    s_now_us += 60 * MS;
    fingers(1, 1, 220, 120);
    check("drag: more than 24 px before 80 ms, never pressed", !s_test_panel.slot_down[0]);
    lift_all();
    check("drag: nothing on the lift either", !button_toggled(0));

    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    fingers(1, 1, 200, 100);
    check("drag: pressed first", s_test_panel.slot_down[0]);
    s_now_us += 10 * MS;
    fingers(1, 1, 200, 130);
    check("drag: then dragged, the press released", !s_test_panel.slot_down[0]);
    lift_all();
}

// More than 80 px on the main axis: one gesture per finger; left / right flip the page.
static void test_swipe(void)
{
    s_test_panel.pending_ext_flags = 0;
    s_test_panel.page = 1;
    fingers(1, 1, 340, 240); // middle of the OLED: swipes only
    s_now_us += 20 * MS;
    fingers(1, 1, 280, 250);
    check("swipe: 60 px is no gesture", s_test_panel.pending_ext_flags == 0);
    s_now_us += 20 * MS;
    fingers(1, 1, 250, 260);
    check("swipe: 90 px left, OnGestureLeft and the next page",
          s_test_panel.pending_ext_flags == 0x08 && s_test_panel.page == 2);
    s_now_us += 20 * MS;
    fingers(1, 1, 140, 260);
    check("swipe: once per finger", s_test_panel.page == 2);
    lift_all();

    static const struct {
        int x, y;
        uint8_t flag;
    } cases[] = {{440, 240, 0x10}, {340, 150, 0x02}, {340, 330, 0x04}, {430, 300, 0x10}};
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        s_test_panel.pending_ext_flags = 0;
        fingers(1, 1, 340, 240);
        s_now_us += 20 * MS;
        fingers(1, 1, cases[i].x, cases[i].y);
        char name[64];
        snprintf(name, sizeof name, "swipe: to (%d, %d), ext flag 0x%02x", cases[i].x, cases[i].y, cases[i].flag);
        check(name, s_test_panel.pending_ext_flags == cases[i].flag);
        lift_all();
    }
    check("swipe: right goes back a page (2 -> 1, then 1 -> 3)", s_test_panel.page == 3);
    s_test_panel.page = 1;
}

// Reports stop: the fingers are kept until 150 ms after the last one, then lifted. A read error is
// no new report.
static void test_stale_and_errors(void)
{
    s_test_panel.button_values = 0;
    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    fingers(1, 1, 200, 100);
    s_read_result = ESP_FAIL;
    s_next_report.point_count = 0;
    s_next_has_report = true;
    s_now_us += 10 * MS;
    poll(s_now_us);
    check("errors: a read error keeps the finger", s_test_panel.slot_down[0]);
    s_read_result = ESP_OK;
    no_new_report(139 * MS); // 149 ms after the last report
    check("stale: held while reports pause", s_test_panel.slot_down[0]);
    no_new_report(1 * MS);
    no_new_report(40 * MS);
    check("stale: released once reports stop for 150 ms (plus the debounce)", !s_test_panel.slot_down[0]);
    check("stale: no lock left held", s_lock_depth == 0);
}

// Blank: the waking touch presses nothing until all fingers are gone for 40 ms. Dimmed: it wakes
// the display and presses as usual.
static void test_waking_touch(void)
{
    s_test_panel.button_values = 0;
    s_test_panel.display_on = false;
    s_test_panel.display_off_us = s_now_us - UI_BLANK_AFTER_US;
    fingers(1, 1, 200, 100);
    check("blank: the touch wakes the display", s_test_panel.display_on);
    s_now_us += 80 * MS;
    fingers(1, 1, 200, 100);
    s_now_us += 10 * MS;
    fingers(0);
    check("blank: the waking touch presses nothing", !s_test_panel.slot_down[0] && !button_toggled(0));
    s_now_us += 30 * MS;
    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    fingers(1, 1, 200, 100);
    check("blank: a finger back within 40 ms is still swallowed", !s_test_panel.slot_down[0]);
    lift_all();
    fingers(1, 2, 200, 100);
    s_now_us += 80 * MS;
    fingers(1, 2, 200, 100);
    check("blank: the next touch presses", s_test_panel.slot_down[0] && button_toggled(0));
    lift_all();

    s_test_panel.button_values = 0;
    s_test_panel.display_on = false;
    s_test_panel.display_off_us = s_now_us - 1000 * MS;
    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    fingers(1, 1, 200, 100);
    check("dimmed: woken, and the touch presses", s_test_panel.display_on && s_test_panel.slot_down[0]);
    lift_all();
}

// A contact of 165, PALM_CONTACTS (3) contacts at once or the GT911's large-touch flag: the fingers' presses cancelled, button 1
// (monostable here) held on any page until the touch lifts, as a finger on its field; the rest of the
// touch presses nothing, the next one does.
static void test_palm(void)
{
    s_test_panel.button_mode[0] = BUTTON_MODE_MONOSTABLE;
    s_test_panel.button_values = 0;
    s_test_panel.page = 2;
    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    palm(164, false);
    check("palm: a contact of 164 (a full thumb) is a finger", s_test_panel.slot_down[0] && button_toggled(4) && !button_toggled(0));
    s_logs[0] = '\0';
    s_now_us += 10 * MS;
    fingers(3, 1, 200, 100, 2, 600, 100, 3, 600, 400);
    check("palm: the finger's press cancelled", !s_test_panel.slot_down[0]);
    check("palm: button 1 held on page 2", button_toggled(0) && s_test_panel.held_buttons == 1 && s_test_panel.page == 2);
    check("palm: logged",
          strcmp(s_logs, "I touch: palm (3 contacts, largest 0, GT911 large touch 0): button 1 held\n") == 0);
    s_now_us += 80 * MS;
    palm(300, true);
    s_now_us += 80 * MS;
    fingers(2, 1, 200, 100, 3, 600, 400);
    s_now_us += 80 * MS;
    fingers(2, 1, 200, 100, 3, 600, 400);
    check("palm: held while any of the touch stays, the fingers left press nothing",
          button_toggled(0) && !s_test_panel.slot_down[0] && !s_test_panel.slot_down[3] && !button_toggled(7));
    s_logs[0] = '\0';
    s_now_us += 10 * MS;
    fingers(0);
    s_now_us += 20 * MS;
    fingers(0);
    check("palm: still held 30 ms after the last touch (debounce)", button_toggled(0));
    s_now_us += 10 * MS;
    fingers(0);
    check("palm: released 40 ms after the lift, nothing else pressed",
          !button_toggled(0) && s_test_panel.held_buttons == 0 && !s_test_panel.slot_down[0] && !button_toggled(7));
    check("palm: release logged, then the touch: largest contact, most contacts, the flag seen in it",
          strcmp(s_logs, "I touch: palm lifted: button 1 released\n"
                         "I touch: touch ended: largest contact 300, 3 contacts at most, GT911 large touch 1\n") == 0);
    s_test_panel.button_values = 0;
    fingers(1, 1, 200, 100);
    s_now_us += 80 * MS;
    fingers(1, 1, 200, 100);
    check("palm: the next touch presses", s_test_panel.slot_down[0] && button_toggled(4) && !button_toggled(0));
    lift_all();

    s_test_panel.button_values = 0;
    s_test_panel.display_on = false;
    s_test_panel.display_off_us = s_now_us - UI_BLANK_AFTER_US;
    palm(0, true);
    check("palm: the large-touch flag alone, on a blank display: woken, button 1 held",
          s_test_panel.display_on && button_toggled(0));
    s_now_us += 30 * MS;
    palm(0, true);
    s_now_us += 30 * MS;
    fingers(0);
    check("palm: the flag counts as a touch (held 30 ms after it)", s_swallowing && button_toggled(0));
    s_now_us += 10 * MS;
    fingers(0);
    check("palm: released 40 ms after the flag", !s_swallowing && !s_palm_holding && !button_toggled(0));

    s_test_panel.button_values = 0;
    fingers(2, 1, 200, 100, 2, 600, 100);
    check("palm: two contacts are fingers", !s_palm_holding);
    s_logs[0] = '\0';
    fingers(3, 1, 200, 100, 2, 600, 100, 3, 600, 400);
    check("palm: three contacts at once (menuconfig) are a palm",
          s_palm_holding && button_toggled(0) &&
              strcmp(s_logs, "I touch: palm (3 contacts, largest 0, GT911 large touch 0): button 1 held\n") == 0);
    lift_all();
    check("palm: three contacts released with the lift", !s_palm_holding && !button_toggled(0));

    s_logs[0] = '\0';
    palm(165, false);
    check("palm: one contact of 165 is a palm",
          s_palm_holding && button_toggled(0) &&
              strcmp(s_logs, "I touch: palm (1 contacts, largest 165, GT911 large touch 0): button 1 held\n") == 0);
    lift_all();
    s_test_panel.button_mode[0] = BUTTON_MODE_BISTABLE;
    s_test_panel.page = 1;
    lift_all();
}

// Every TOUCH_POLL_MS: a poll with the time of the clock.
static void test_task(void)
{
    lift_all();
    s_next_report = (gt911_report_t){.point_count = 1, .point = {{.x = 100, .y = 100, .track_id = 9}}};
    s_next_has_report = true;
    s_delays_left = 2;
    s_read_duration_us = 3 * MS;
    s_steps = 0;
    if (setjmp(s_task_end) == 0) {
        touch_task(NULL);
    }
    s_read_duration_us = 0;
    check("task: waits 10 ms, then polls", s_last_delay == 10 && s_fingers[0].used && s_fingers[0].track_id == 9);
    check("task: each poll reported as step 'touch', the GT911 read included",
          s_steps == 2 && s_step_name && strcmp(s_step_name, "touch") == 0 && s_step_us == (int64_t)(3 * MS));
    lift_all();
}

// One new report of point_count points: track id, x, y each.
static void fingers(int point_count, ...)
{
    va_list arguments;
    va_start(arguments, point_count);
    s_next_report = (gt911_report_t){.point_count = (uint8_t)point_count};
    for (int i = 0; i < point_count; i++) {
        s_next_report.point[i].track_id = (uint8_t)va_arg(arguments, int);
        s_next_report.point[i].x = (uint16_t)va_arg(arguments, int);
        s_next_report.point[i].y = (uint16_t)va_arg(arguments, int);
    }
    va_end(arguments);
    s_next_has_report = true;
    poll(s_now_us);
}

static void no_new_report(uint64_t after_us)
{
    s_now_us += after_us;
    s_next_has_report = false;
    poll(s_now_us);
}

// All fingers off, past the debounce.
static void lift_all(void)
{
    s_now_us += 10 * MS;
    fingers(0);
    s_now_us += 40 * MS;
    fingers(0);
    s_now_us += 10 * MS;
}

static bool button_toggled(int button)
{
    return (s_test_panel.button_values >> button) & 1;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

esp_err_t gt911_init(i2c_master_bus_handle_t bus)
{
    strcat(s_calls, bus == FAKE_BUS ? "init; " : "init other bus; ");
    return s_init_result;
}

esp_err_t gt911_set_levels(uint8_t touch_level, uint8_t leave_level, bool *changed)
{
    strcat(s_calls, "levels; ");
    s_touch_level = touch_level;
    s_leave_level = leave_level;
    *changed = s_levels_result == ESP_OK && s_levels_changed;
    return s_levels_result;
}

esp_err_t gt911_read(gt911_report_t *report, bool *has_report)
{
    *has_report = false;
    s_now_us += s_read_duration_us;
    if (s_read_result != ESP_OK) {
        return s_read_result;
    }
    *report = s_next_report;
    *has_report = s_next_has_report;
    return ESP_OK;
}

BaseType_t xTaskCreatePinnedToCore(void (*task_function)(void *), const char *name, uint32_t stack_depth,
                                   void *parameters, UBaseType_t priority, TaskHandle_t *created_task,
                                   BaseType_t core_id)
{
    (void)stack_depth;
    (void)parameters;
    (void)created_task;
    strcat(s_calls, "task; ");
    s_created_task = task_function;
    s_created_task_name = name;
    s_created_task_priority = priority;
    s_created_task_core = core_id;
    return s_task_result;
}

void vTaskDelay(TickType_t ticks_to_delay)
{
    s_last_delay = ticks_to_delay;
    if (s_delays_left-- == 0) {
        longjmp(s_task_end, 1);
    }
}

int64_t esp_timer_get_time(void)
{
    return (int64_t)s_now_us;
}

void loop_stats_step_done(const char *step_name, int64_t step_start_us)
{
    s_step_name = step_name;
    s_step_us = (int64_t)s_now_us - step_start_us;
    s_steps++;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
{
    if (semaphore != FAKE_LOCK || ticks_to_wait != portMAX_DELAY) {
        check("the panel lock, waited for", 0);
    }
    s_lock_depth++;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    s_lock_depth--;
    return pdTRUE;
}

// Appended to s_logs; once full, the rest is dropped (each touch logs a line, the tests clear it
// before they check it).
void host_log(char level, const char *tag, const char *format, ...)
{
    size_t used = strlen(s_logs);
    if (used + 128 > sizeof s_logs) {
        return;
    }
    used += (size_t)snprintf(s_logs + used, sizeof s_logs - used, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    used += (size_t)vsnprintf(s_logs + used, sizeof s_logs - used, format, arguments);
    va_end(arguments);
    snprintf(s_logs + used, sizeof s_logs - used, "\n");
}
