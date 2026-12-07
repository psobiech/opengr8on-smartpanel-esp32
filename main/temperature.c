// Temperature: as the RP2350 panel (read_temp()), from the internal sensor. Samples outside
// -30..85 C or failed reads are dropped (counted, logged every TEMPERATURE_LOG_SAMPLES samples).
#include "temperature.h"

#include <math.h>
#include <string.h>

#include "driver/temperature_sensor.h"
#include "esp_log.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define TEMPERATURE_RANGE_MIN    -10 // sensor range (C): the most accurate one covering a room
#define TEMPERATURE_RANGE_MAX    80
#define TEMPERATURE_VALID_MIN    -30.0f
#define TEMPERATURE_VALID_MAX    85.0f
#define TEMPERATURE_OFFSET       (CONFIG_PANEL_TEMPERATURE_OFFSET_DECI / 10.0f)
#define TEMPERATURE_LOG_SAMPLES  30
#define TEMPERATURE_TASK_STACK   3072
#define TEMPERATURE_TASK_PRIORITY 2
#define TEMPERATURE_TASK_CORE    1 // core 0 runs the TFBUS task

static const char *TAG = "temp";

static panel_t *s_panel;
static SemaphoreHandle_t s_panel_lock;
static temperature_sensor_handle_t s_sensor;
static float s_history[TEMPERATURE_MEDIAN]; // last good samples, a ring
static int s_history_count;
static int s_history_write;
static uint32_t s_samples;
static uint32_t s_dropped;

static void temperature_task(void *argument);
static void sample(void);
static float filtered(float raw);
static float median(void);

esp_err_t temperature_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    s_panel = panel;
    s_panel_lock = panel_lock;
    const temperature_sensor_config_t config =
        TEMPERATURE_SENSOR_CONFIG_DEFAULT(TEMPERATURE_RANGE_MIN, TEMPERATURE_RANGE_MAX);
    esp_err_t result = temperature_sensor_install(&config, &s_sensor);
    if (result == ESP_OK) {
        result = temperature_sensor_enable(s_sensor);
    }
    if (result != ESP_OK) {
        return result;
    }
    BaseType_t created = xTaskCreatePinnedToCore(temperature_task, "temp", TEMPERATURE_TASK_STACK, NULL,
                                                 TEMPERATURE_TASK_PRIORITY, NULL, TEMPERATURE_TASK_CORE);
    return created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

static void temperature_task(void *argument)
{
    (void)argument;
    for (;;) {
        sample();
        vTaskDelay(pdMS_TO_TICKS(TEMPERATURE_PERIOD_MS));
    }
}

// Nothing reaches the panel until the first good sample.
static void sample(void)
{
    float raw;
    if (temperature_sensor_get_celsius(s_sensor, &raw) != ESP_OK) {
        raw = NAN;
    }
    float celsius = filtered(raw);
    if (isnan(celsius)) {
        return;
    }
    xSemaphoreTake(s_panel_lock, portMAX_DELAY);
    panel_set_temp(s_panel, celsius);
    xSemaphoreGive(s_panel_lock);
}

// The median of the good samples so far plus the offset, never below 0 C (an indoor panel: the
// offset must not make it negative); NAN before the first good sample.
static float filtered(float raw)
{
    bool valid = !isnan(raw) && raw > TEMPERATURE_VALID_MIN && raw < TEMPERATURE_VALID_MAX;
    s_dropped += !valid;
    if (++s_samples % TEMPERATURE_LOG_SAMPLES == 0) {
        ESP_LOGI(TAG, "raw %.2f, %lu/%lu samples dropped (read error / out of range), offset %.1f", (double)raw,
                 (unsigned long)s_dropped, (unsigned long)s_samples, (double)TEMPERATURE_OFFSET);
    }
    if (valid) {
        s_history[s_history_write] = raw;
        s_history_write = (s_history_write + 1) % TEMPERATURE_MEDIAN;
        if (s_history_count < TEMPERATURE_MEDIAN) {
            s_history_count++;
        }
    }
    if (!s_history_count) {
        return NAN;
    }
    float celsius = median() + TEMPERATURE_OFFSET;
    return celsius < 0.0f ? 0.0f : celsius;
}

// Of the s_history_count good samples (insertion sort of at most TEMPERATURE_MEDIAN)
static float median(void)
{
    float sorted[TEMPERATURE_MEDIAN];
    memcpy(sorted, s_history, sizeof sorted);
    for (int i = 1; i < s_history_count; i++) {
        float value = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > value) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = value;
    }
    return sorted[s_history_count / 2];
}
