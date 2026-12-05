// Grenton SMART_PANEL_FM_4 emulator on the Waveshare ESP32-S3-Touch-LCD-4.3 (800x480 RGB LCD, GT911
// touch, RS485 on UART1 GPIO15/16 with an auto-direction SP3485 transceiver).
//
// The TFBUS module logic is components/panel_core (from the RP2350 panel). This file is the board
// glue; so far the panel runs headless (TODO.md step 1):
//   panel_bus.c -> RS485 RX, panel_tick(), replies after the bus turnaround
#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "panel_bus.h"
#include "panel_core.h"
#include "sdkconfig.h"

// Derived serial numbers: 0x0f05e000..0x0f05efff, away from the range real panels were seen in
// (0x0f057bxx) and from the RP2350 panels (0x0f05f000..0x0f05ffff), so an ESP32 and an RP2350 panel
// on one bus never get the same derived SN.
#define DERIVED_SN_BLOCK 0xe000u
#define DERIVED_SN_MASK  0x0fffu

static const char *TAG = "main";

static panel_t s_panel;

static uint32_t panel_serial_number(void);
static void on_panel_log(panel_log_level_t level, const char *message, void *context);

void app_main(void)
{
    panel_bus_hold_idle(); // first: the bus is jammed while TX is low (bootloader_components/rs485_idle)

    static StaticSemaphore_t panel_lock_storage;
    SemaphoreHandle_t panel_lock = xSemaphoreCreateMutexStatic(&panel_lock_storage);
    s_panel.log = on_panel_log;
    panel_init(&s_panel, panel_serial_number());
    ESP_LOGI(TAG, "SMART_PANEL_FM_4 emulator  SN=0x%08lx (%lu)  hwType 3 fwType 3 fwApiVer 4",
             (unsigned long)s_panel.serial_number, (unsigned long)s_panel.serial_number);
    ESP_LOGI(TAG, "OM.LUA: mm_%lu = OBJECT:new(2, 0x%08lx, 0x03, \"%08lx\")", (unsigned long)s_panel.serial_number,
             (unsigned long)s_panel.serial_number, (unsigned long)s_panel.serial_number);
    panel_bus_start(&s_panel, panel_lock);
}

// CONFIG_PANEL_SN, else an FNV-1a hash of the factory MAC address in the derived SN block.
static uint32_t panel_serial_number(void)
{
    if (CONFIG_PANEL_SN) {
        return CONFIG_PANEL_SN;
    }
    uint8_t mac_address[6];
    ESP_ERROR_CHECK(esp_efuse_mac_get_default(mac_address));
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof mac_address; i++) {
        hash = (hash ^ mac_address[i]) * 16777619u;
    }
    return PANEL_SN_PREFIX | DERIVED_SN_BLOCK | (hash & DERIVED_SN_MASK);
}

// Core log lines (addressing, unhandled frames, ...). Called with the panel lock held, from the bus task.
static void on_panel_log(panel_log_level_t level, const char *message, void *context)
{
    (void)context;
    if (level == PANEL_LOG_WARNING) {
        ESP_LOGW("tfbus", "%s", message);
    } else {
        ESP_LOGI("tfbus", "%s", message);
    }
}
