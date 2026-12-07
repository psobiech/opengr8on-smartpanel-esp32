// Host tests for the temperature (main/temperature.c, included) with the real panel core and a
// scripted sensor: start-up (range, enable, task on core 1) and its errors, the median of the last 5
// good samples (a glitch never reaches the panel), dropped samples (read error, out of range), the
// menuconfig offset (bound to a variable here) and the 0 C floor, the periodic log line, the task loop.
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_offset_deci; // CONFIG_PANEL_TEMPERATURE_OFFSET_DECI, set per test
#define CONFIG_PANEL_TEMPERATURE_OFFSET_DECI s_offset_deci

#include "../../main/temperature.c"

#define FAKE_LOCK   ((SemaphoreHandle_t)0x10)
#define FAKE_SENSOR ((temperature_sensor_handle_t)0x20)

static int failures;

static panel_t s_test_panel;
static char s_calls[256];
static char s_logs[512];
static temperature_sensor_config_t s_installed_config;
static esp_err_t s_install_result = ESP_OK;
static esp_err_t s_enable_result = ESP_OK;
static BaseType_t s_task_result = pdPASS;
static void (*s_created_task)(void *);
static const char *s_created_task_name;
static UBaseType_t s_created_task_priority;
static BaseType_t s_created_task_core;
static float s_reading;
static esp_err_t s_read_result = ESP_OK;
static int s_lock_depth;
static int s_lock_takes;
static bool s_wrong_lock;
static TickType_t s_last_delay;
static jmp_buf s_task_end;

static void test_start(void);
static void test_start_errors(void);
static void test_nothing_before_a_good_sample(void);
static void test_median(void);
static void test_dropped(void);
static void test_offset(void);
static void test_log(void);
static void test_task(void);
static void reset_filter(void);
static void read_sample(float celsius);
static bool panel_shows(int16_t centi);
static void check(const char *name, int condition);

int main(void)
{
    panel_init(&s_test_panel, 0x0f05e9ca);

    test_start();
    test_start_errors();
    test_nothing_before_a_good_sample();
    test_median();
    test_dropped();
    test_offset();
    test_log();
    test_task();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_start(void)
{
    s_calls[0] = '\0';
    check("start: ok", temperature_start(&s_test_panel, FAKE_LOCK) == ESP_OK);
    check("start: sensor installed for -10..80 C, enabled, then the task",
          strcmp(s_calls, "install; enable; task; ") == 0 && s_installed_config.range_min == -10 &&
              s_installed_config.range_max == 80);
    check("start: task 'temp' on core 1, priority 2",
          s_created_task == temperature_task && strcmp(s_created_task_name, "temp") == 0 && s_created_task_core == 1 &&
              s_created_task_priority == 2);
}

static void test_start_errors(void)
{
    s_calls[0] = '\0';
    s_install_result = ESP_FAIL;
    check("start: install error returned, nothing else",
          temperature_start(&s_test_panel, FAKE_LOCK) == ESP_FAIL && strcmp(s_calls, "install; ") == 0);
    s_install_result = ESP_OK;

    s_calls[0] = '\0';
    s_enable_result = ESP_ERR_INVALID_STATE;
    check("start: enable error returned, no task",
          temperature_start(&s_test_panel, FAKE_LOCK) == ESP_ERR_INVALID_STATE &&
              strcmp(s_calls, "install; enable; ") == 0);
    s_enable_result = ESP_OK;

    s_task_result = pdFAIL;
    check("start: task not created", temperature_start(&s_test_panel, FAKE_LOCK) == ESP_ERR_NO_MEM);
    s_task_result = pdPASS;
}

static void test_nothing_before_a_good_sample(void)
{
    reset_filter();
    s_read_result = ESP_FAIL;
    sample();
    s_read_result = ESP_OK;
    read_sample(120.0f);
    check("before a good sample: the panel has no temperature", !s_test_panel.has_temperature);
    read_sample(21.5f);
    check("first good sample: reported", s_test_panel.has_temperature && panel_shows(2150));
}

// One glitch among 5 samples never shows; the median of an even count takes the upper middle.
static void test_median(void)
{
    reset_filter();
    static const struct {
        float celsius;
        int16_t shown_centi;
    } samples[] = {{20.0f, 2000}, {21.0f, 2100}, {50.0f, 2100}, {22.0f, 2200}, {19.0f, 2100}, {20.5f, 2100},
                   {20.5f, 2050}};
    int takes_before = s_lock_takes;
    bool ok = true;
    for (size_t i = 0; i < sizeof samples / sizeof samples[0]; i++) {
        read_sample(samples[i].celsius);
        ok = ok && panel_shows(samples[i].shown_centi);
    }
    check("median: of the last 5 good samples, the glitch never shown", ok);
    check("median: each report under the panel lock, released",
          s_lock_takes - takes_before == 7 && !s_wrong_lock && s_lock_depth == 0);
}

// Out of -30..85 C or a failed read: dropped, the median of the good ones stays.
static void test_dropped(void)
{
    reset_filter();
    read_sample(22.0f);
    read_sample(-40.0f);
    read_sample(90.0f);
    read_sample(NAN);
    s_read_result = ESP_FAIL;
    sample();
    s_read_result = ESP_OK;
    check("dropped: out of range, not a number, read error", panel_shows(2200) && s_dropped == 4);
    read_sample(-29.0f);
    read_sample(84.0f);
    check("dropped: just inside the range counts (median of 22, -29, 84)", panel_shows(2200) && s_dropped == 4);
}

static void test_offset(void)
{
    reset_filter();
    s_offset_deci = -85;
    read_sample(21.0f);
    check("offset: added (-8.5 C)", panel_shows(1250));
    s_offset_deci = -300;
    read_sample(21.0f);
    check("offset: never below 0 C", panel_shows(0));
    s_offset_deci = 0;
}

// Every 30th sample: the last raw value, the dropped count and the offset.
static void test_log(void)
{
    reset_filter();
    s_logs[0] = '\0';
    for (int i = 0; i < 29; i++) {
        read_sample(i % 10 == 0 ? 99.0f : 21.0f);
    }
    check("log: nothing before the 30th sample", s_logs[0] == '\0');
    read_sample(21.25f);
    check("log: the 30th sample",
          strcmp(s_logs, "I temp: raw 21.25, 3/30 samples dropped (read error / out of range), offset 0.0\n") == 0);
}

// A sample, then TEMPERATURE_PERIOD_MS.
static void test_task(void)
{
    reset_filter();
    s_reading = 23.0f;
    if (setjmp(s_task_end) == 0) {
        temperature_task(NULL);
    }
    check("task: a sample, then 1 s", panel_shows(2300) && s_last_delay == 1000);
}

static void reset_filter(void)
{
    s_history_count = 0;
    s_history_write = 0;
    s_samples = 0;
    s_dropped = 0;
    s_test_panel.has_temperature = false;
}

static void read_sample(float celsius)
{
    s_reading = celsius;
    sample();
}

static bool panel_shows(int16_t centi)
{
    return s_test_panel.has_temperature && abs(s_test_panel.temperature_centi - centi) <= 1;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

esp_err_t temperature_sensor_install(const temperature_sensor_config_t *tsens_config,
                                     temperature_sensor_handle_t *ret_tsens)
{
    strcat(s_calls, "install; ");
    s_installed_config = *tsens_config;
    *ret_tsens = FAKE_SENSOR;
    return s_install_result;
}

esp_err_t temperature_sensor_enable(temperature_sensor_handle_t tsens)
{
    strcat(s_calls, tsens == FAKE_SENSOR ? "enable; " : "enable other; ");
    return s_enable_result;
}

esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t tsens, float *out_celsius)
{
    if (tsens != FAKE_SENSOR || s_read_result != ESP_OK) {
        return ESP_FAIL;
    }
    *out_celsius = s_reading;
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
    longjmp(s_task_end, 1);
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
{
    if (semaphore != FAKE_LOCK || ticks_to_wait != portMAX_DELAY) {
        s_wrong_lock = true;
    }
    s_lock_depth++;
    s_lock_takes++;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    s_lock_depth--;
    return pdTRUE;
}

void host_log(char level, const char *tag, const char *format, ...)
{
    size_t used = strlen(s_logs);
    used += (size_t)snprintf(s_logs + used, sizeof s_logs - used, "%c %s: ", level, tag);
    va_list arguments;
    va_start(arguments, format);
    used += (size_t)vsnprintf(s_logs + used, sizeof s_logs - used, format, arguments);
    va_end(arguments);
    snprintf(s_logs + used, sizeof s_logs - used, "\n");
}
