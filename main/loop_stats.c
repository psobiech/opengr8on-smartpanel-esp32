// The steps run on both cores: the longest one is kept under a spinlock, and the report is taken
// out of the window by the step that closes it and logged after the lock is released.
#include "loop_stats.h"

#include <stddef.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "loop";

static portMUX_TYPE s_stats_lock = portMUX_INITIALIZER_UNLOCKED;
static const char *s_longest_step_name;
static int64_t s_longest_step_us;
static int64_t s_next_report_us; // 0: the first step closes the first window

void loop_stats_step_done(const char *step_name, int64_t step_start_us)
{
    int64_t now_us = esp_timer_get_time();
    int64_t step_duration_us = now_us - step_start_us;
    const char *reported_step_name = NULL;
    int64_t reported_step_us = 0;

    portENTER_CRITICAL(&s_stats_lock);
    if (step_duration_us > s_longest_step_us) {
        s_longest_step_us = step_duration_us;
        s_longest_step_name = step_name;
    }
    if (now_us >= s_next_report_us) {
        s_next_report_us = now_us + LOOP_REPORT_INTERVAL_US;
        reported_step_name = s_longest_step_name;
        reported_step_us = s_longest_step_us;
        s_longest_step_us = 0;
    }
    portEXIT_CRITICAL(&s_stats_lock);

    if (reported_step_us >= LOOP_STALL_REPORT_US) {
        ESP_LOGW(TAG, "longest step in the last %d s: %s, %lu ms", LOOP_REPORT_INTERVAL_US / 1000000,
                 reported_step_name, (unsigned long)(reported_step_us / 1000));
    }
}
