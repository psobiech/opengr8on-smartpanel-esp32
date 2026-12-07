// Panel temperature from the ESP32-S3's internal sensor: one sample per second, the median of the
// last TEMPERATURE_MEDIAN good samples plus the menuconfig offset, so a single glitch never reaches
// the CLU. It measures the chip (load, backlight heat): the offset brings it near the room.
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_core.h"

#define TEMPERATURE_MEDIAN    5
#define TEMPERATURE_PERIOD_MS 1000

// Install and enable the sensor, then the temperature task (core 1). The panel is changed with
// panel_lock held. An error leaves the panel without a temperature.
esp_err_t temperature_start(panel_t *panel, SemaphoreHandle_t panel_lock);
