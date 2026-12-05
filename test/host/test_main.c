// Host tests for the firmware entry point (main/main.c, included for its static functions) with the
// real panel core: serial number (menuconfig or derived from the MAC), start-up order, console
// lines, core log levels. The bus (main/panel_bus.c) is faked: test_bus.c covers it.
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

static int failures;

static uint8_t s_mac_address[6] = {0x24, 0x0a, 0xc4, 0x12, 0x34, 0x56};
static int s_mac_reads;
static char s_calls[256];
static panel_t *s_started_panel;
static SemaphoreHandle_t s_started_lock;
static char s_logs[2048];

static void test_serial_number_from_menuconfig(void);
static void test_serial_number_from_mac(void);
static void test_derived_serial_numbers_in_block(void);
static void test_app_main(void);
static void test_core_log_levels(void);
static void check(const char *name, int condition);

int main(void)
{
    test_serial_number_from_menuconfig();
    test_serial_number_from_mac();
    test_derived_serial_numbers_in_block();
    test_app_main();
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
    check("app_main: bus held idle first, then lock, then the bus started",
          strcmp(s_calls, "hold_idle; mutex; start; ") == 0);
    check("app_main: the bus runs the panel with the lock", s_started_panel == &s_panel && s_started_lock == FAKE_LOCK);
    check("app_main: panel initialised with the derived SN, core log connected",
          s_panel.serial_number == 0x0f05e737 && s_panel.log == on_panel_log);
    check("app_main: identity line",
          strstr(s_logs, "I main: SMART_PANEL_FM_4 emulator  SN=0x0f05e737 (252045111)  hwType 3 fwType 3 "
                         "fwApiVer 4\n") != NULL);
    check("app_main: OM.LUA line to paste into the CLU project",
          strstr(s_logs, "I main: OM.LUA: mm_252045111 = OBJECT:new(2, 0x0f05e737, 0x03, \"0f05e737\")\n") != NULL);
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
