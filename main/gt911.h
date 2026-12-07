// GT911 touch controller on the board's I2C bus: reset with the address select, touch / leave
// levels, reports of up to GT911_MAX_POINTS fingers with the controller's track id and contact size,
// and its large-touch (palm) flag.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#define GT911_MAX_POINTS 5

typedef struct {
    uint16_t x;
    uint16_t y;
    uint16_t size;    // contact area (the controller's units): a palm is far larger than a fingertip
    uint8_t track_id; // the same finger keeps its id while it stays on the glass
} gt911_point_t;

typedef struct {
    bool large_touch; // the controller saw a large contact (a palm)
    uint8_t point_count;
    gt911_point_t point[GT911_MAX_POINTS];
} gt911_report_t;

// Reset (CH422G line, INT low: address 0x5D), add the device, check the product id ("911").
// Needs ch422g_init(). ESP_ERR_NOT_FOUND: another chip (or none) answers.
esp_err_t gt911_init(i2c_master_bus_handle_t bus);

// Write the touch / leave levels into the GT911's config (it keeps them) only when they differ;
// *changed tells whether they did.
esp_err_t gt911_set_levels(uint8_t touch_level, uint8_t leave_level, bool *changed);

// The latest report. *has_report false: no new one since the last call (the fingers are as before).
esp_err_t gt911_read(gt911_report_t *report, bool *has_report);
