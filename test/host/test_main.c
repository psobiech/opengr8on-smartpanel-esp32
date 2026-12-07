// Host tests for the firmware entry point (main/main.c, included for its static functions) with the
// real panel core: serial number (menuconfig or derived from the MAC), start-up order, console
// lines, board IO (I2C bus, CH422G levels), icons, display start, UI, touch, temperature, core log
// levels. The bus (main/panel_bus.c), the expander driver (main/ch422g.c), the icons (main/icons.c),
// the display (main/display.c), the UI (main/ui.c), the touch (main/touch.c) and the temperature
// (main/temperature.c) are faked: their own tests cover them.
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t s_config_panel_sn; // CONFIG_PANEL_SN, set per test
#define CONFIG_PANEL_SN s_config_panel_sn

#include "../../main/main.c"

#define FAKE_LOCK ((SemaphoreHandle_t)0x10)
#define FAKE_BUS  ((i2c_master_bus_handle_t)0x20)

static int failures;

static uint8_t s_mac_address[6] = {0x24, 0x0a, 0xc4, 0x12, 0x34, 0x56};
static int s_mac_reads;
static char s_calls[256];
static panel_t *s_started_panel;
static SemaphoreHandle_t s_started_lock;
static char s_logs[2048];
static i2c_master_bus_config_t s_bus_config;
static esp_err_t s_bus_result = ESP_OK;
static esp_err_t s_expander_result = ESP_OK;
static esp_err_t s_icons_result = ESP_OK;
static esp_err_t s_display_result = ESP_OK;
static panel_t *s_ui_panel;
static SemaphoreHandle_t s_ui_lock;
static esp_err_t s_touch_result = ESP_OK;
static panel_t *s_touch_panel;
static SemaphoreHandle_t s_touch_lock;
static i2c_master_bus_handle_t s_touch_bus;
static esp_err_t s_temperature_result = ESP_OK;
static panel_t *s_temperature_panel;
static SemaphoreHandle_t s_temperature_lock;
static i2c_master_bus_handle_t s_expander_bus;
static uint8_t s_expander_outputs;

static void test_serial_number_from_menuconfig(void);
static void test_serial_number_from_mac(void);
static void test_derived_serial_numbers_in_block(void);
static void test_app_main(void);
static void test_start_up_errors(void);
static void test_core_log_levels(void);
static void check(const char *name, int condition);

int main(void)
{
    test_serial_number_from_menuconfig();
    test_serial_number_from_mac();
    test_derived_serial_numbers_in_block();
    test_app_main();
    test_start_up_errors();
    test_core_log_levels();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_serial_number_from_menuconfig(void)
{
    s_config_panel_sn = 0x0f057b79;
    s_mac_reads = 0;
    check("SN: CONFIG_PANEL_SN as set, MAC not read", panel_serial_number() == 0x0f057b79 && s_mac_reads == 0);
    s_config_panel_sn = 0;
}

// FNV-1a of 24:0a:c4:12:34:56 = 0x...737 (computed independently)
static void test_serial_number_from_mac(void)
{
    s_mac_reads = 0;
    check("SN: derived from the factory MAC", panel_serial_number() == 0x0f05e737 && s_mac_reads == 1);
}

// Every MAC lands in 0x0f05e000..0x0f05efff: away from real panels (0x0f057bxx) and the RP2350
// panels (0x0f05f000..0x0f05ffff).
static void test_derived_serial_numbers_in_block(void)
{
    bool all_in_block = true;
    uint32_t first = 0;
    bool spread = false;
    for (int last_byte = 0; last_byte < 256; last_byte++) {
        s_mac_address[5] = (uint8_t)last_byte;
        uint32_t serial_number = panel_serial_number();
        all_in_block &= serial_number >= 0x0f05e000 && serial_number <= 0x0f05efff;
        if (last_byte == 0) {
            first = serial_number;
        }
        spread |= serial_number != first;
    }
    s_mac_address[5] = 0x56;
    check("SN: every derived SN in 0x0f05e000..0x0f05efff", all_in_block);
    check("SN: the MAC changes the derived SN", spread);
}

static void test_app_main(void)
{
    s_calls[0] = '\0';
    s_logs[0] = '\0';
    app_main();
    check("app_main: bus held idle first, then lock, bus started, board IO, icons, display, UI, touch",
          strcmp(s_calls, "hold_idle; mutex; start; i2c; ch422g; icons; display; ui; touch; temperature; ") == 0);
    check("app_main: temperature into the panel, with the lock",
          s_temperature_panel == &s_panel && s_temperature_lock == FAKE_LOCK);
    check("app_main: touch on the board bus, changes the panel with the lock",
          s_touch_panel == &s_panel && s_touch_lock == FAKE_LOCK && s_touch_bus == FAKE_BUS);
    check("app_main: the UI shows the panel, read with the lock",
          s_ui_panel == &s_panel && s_ui_lock == FAKE_LOCK);
    check("app_main: board I2C on port 0, SDA 8, SCL 9, pull-ups",
          s_bus_config.i2c_port == 0 && s_bus_config.sda_io_num == 8 && s_bus_config.scl_io_num == 9 &&
              s_bus_config.flags.enable_internal_pullup);
    check("app_main: expander on that bus, touch and LCD out of reset, backlight off, SD D3 (CS) high: SD mode",
          s_expander_bus == FAKE_BUS && s_expander_outputs == 0x1a);
    check("app_main: no error logged", strstr(s_logs, "E main") == NULL);
    check("app_main: the bus runs the panel with the lock", s_started_panel == &s_panel && s_started_lock == FAKE_LOCK);
    check("app_main: panel initialised with the derived SN, core log connected",
          s_panel.serial_number == 0x0f05e737 && s_panel.log == on_panel_log);
    check("app_main: identity line",
          strstr(s_logs, "I main: SMART_PANEL_FM_4 emulator  SN=0x0f05e737 (252045111)  hwType 3 fwType 3 "
                         "fwApiVer 4\n") != NULL);
    check("app_main: OM.LUA line to paste into the CLU project",
          strstr(s_logs, "I main: OM.LUA: mm_252045111 = OBJECT:new(2, 0x0f05e737, 0x03, \"0f05e737\")\n") != NULL);
}

// Logged, not fatal: the TFBUS module keeps running headless; no display without the expander.
static void test_start_up_errors(void)
{
    s_calls[0] = '\0';
    s_logs[0] = '\0';
    s_bus_result = ESP_FAIL;
    app_main();
    check("I2C bus error: logged, no expander, no display",
          strcmp(s_calls, "hold_idle; mutex; start; i2c; temperature; ") == 0 &&
              strstr(s_logs, "E main: board IO (I2C, CH422G): ESP_FAIL\n") != NULL);
    s_bus_result = ESP_OK;

    s_calls[0] = '\0';
    s_logs[0] = '\0';
    s_expander_result = ESP_ERR_TIMEOUT;
    app_main();
    check("expander error: logged, no display",
          strcmp(s_calls, "hold_idle; mutex; start; i2c; ch422g; temperature; ") == 0 &&
              strstr(s_logs, "E main: board IO (I2C, CH422G): ESP_ERR_TIMEOUT\n") != NULL);
    s_expander_result = ESP_OK;

    s_calls[0] = '\0';
    s_logs[0] = '\0';
    s_icons_result = ESP_ERR_NO_MEM;
    app_main();
    check("icons error: logged, the display and the UI still started",
          strcmp(s_calls, "hold_idle; mutex; start; i2c; ch422g; icons; display; ui; touch; temperature; ") == 0 &&
              strstr(s_logs, "E main: icons: ESP_ERR_NO_MEM\n") != NULL && strstr(s_logs, "E main: display") == NULL);
    s_icons_result = ESP_OK;

    s_calls[0] = '\0';
    s_logs[0] = '\0';
    s_display_result = ESP_FAIL;
    app_main();
    check("display error: logged, no UI, backlight off, touch still started",
          strcmp(s_calls, "hold_idle; mutex; start; i2c; ch422g; icons; display; touch; temperature; ") == 0 &&
              strstr(s_logs, "E main: display: ESP_FAIL\n") != NULL && strstr(s_logs, "board IO") == NULL);
    s_display_result = ESP_OK;

    s_calls[0] = '\0';
    s_logs[0] = '\0';
    s_touch_result = ESP_ERR_NOT_FOUND;
    app_main();
    check("touch error: logged, the display unaffected",
          strstr(s_logs, "E main: touch: ESP_ERR_NOT_FOUND\n") != NULL && strstr(s_logs, "E main: display") == NULL);
    s_touch_result = ESP_OK;

    s_calls[0] = '\0';
    s_logs[0] = '\0';
    s_temperature_result = ESP_FAIL;
    app_main();
    check("temperature error: logged", strstr(s_logs, "E main: temperature: ESP_FAIL\n") != NULL);
    s_temperature_result = ESP_OK;
}

static void test_core_log_levels(void)
{
    s_logs[0] = '\0';
    on_panel_log(PANEL_LOG_WARNING, "change queue full", NULL);
    on_panel_log(PANEL_LOG_INFO, "addressed: 0x12", NULL);
    check("core log: warnings as W, the rest as I, tag tfbus",
          strcmp(s_logs, "W tfbus: change queue full\nI tfbus: addressed: 0x12\n") == 0);
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

void panel_bus_hold_idle(void)
{
    strcat(s_calls, "hold_idle; ");
}

void panel_bus_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    strcat(s_calls, "start; ");
    s_started_panel = panel;
    s_started_lock = panel_lock;
}

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *mutex_buffer)
{
    (void)mutex_buffer;
    strcat(s_calls, "mutex; ");
    return FAKE_LOCK;
}

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *bus_config, i2c_master_bus_handle_t *ret_bus_handle)
{
    strcat(s_calls, "i2c; ");
    s_bus_config = *bus_config;
    *ret_bus_handle = FAKE_BUS;
    return s_bus_result;
}

esp_err_t ch422g_init(i2c_master_bus_handle_t bus, uint8_t outputs)
{
    strcat(s_calls, "ch422g; ");
    s_expander_bus = bus;
    s_expander_outputs = outputs;
    return s_expander_result;
}

esp_err_t icons_start(void)
{
    strcat(s_calls, "icons; ");
    return s_icons_result;
}

esp_err_t display_start(void)
{
    strcat(s_calls, "display; ");
    return s_display_result;
}

void ui_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    strcat(s_calls, "ui; ");
    s_ui_panel = panel;
    s_ui_lock = panel_lock;
}

esp_err_t temperature_start(panel_t *panel, SemaphoreHandle_t panel_lock)
{
    strcat(s_calls, "temperature; ");
    s_temperature_panel = panel;
    s_temperature_lock = panel_lock;
    return s_temperature_result;
}

esp_err_t touch_start(panel_t *panel, SemaphoreHandle_t panel_lock, i2c_master_bus_handle_t bus)
{
    strcat(s_calls, "touch; ");
    s_touch_panel = panel;
    s_touch_lock = panel_lock;
    s_touch_bus = bus;
    return s_touch_result;
}


esp_err_t esp_efuse_mac_get_default(uint8_t *mac)
{
    memcpy(mac, s_mac_address, sizeof s_mac_address);
    s_mac_reads++;
    return ESP_OK;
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
