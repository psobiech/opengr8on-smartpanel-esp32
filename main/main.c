// Grenton SMART_PANEL_FM_4 emulator on the Waveshare ESP32-S3-Touch-LCD-4.3 (800x480 RGB LCD, GT911
// touch, RS485 on UART1 TX GPIO16 / RX GPIO15 with an auto-direction SP3485 transceiver).
//
// The TFBUS module logic is components/panel_core (from the RP2350 panel). This file is the board
// glue:
//   panel_bus.c -> RS485 RX, panel_tick(), replies after the bus turnaround
//   ch422g.c    -> IO expander on the I2C bus: touch / LCD reset, backlight, SD CS
//   display.c   -> RGB LCD and LVGL (core 1)
//   ui.c        -> the screen: status bar and button fields from the panel state (ui_model.c)
//   touch.c     -> GT911 fingers (gt911.c) -> field presses and gestures (core 1)
//   temperature.c -> internal sensor, median of 5, offset -> panel temperature (core 1)
//   icons.c     -> button icons (IconA / IconB) from the SD card, loaded by their own task (core 1)
#include <stddef.h>
#include <stdint.h>

#include "ch422g.h"
#include "display.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "icons.h"
#include "panel_bus.h"
#include "panel_core.h"
#include "sdkconfig.h"
#include "temperature.h"
#include "touch.h"
#include "ui.h"

// Derived serial numbers: 0x0f05e000..0x0f05efff, away from the range real panels were seen in
// (0x0f057bxx) and from the RP2350 panels (0x0f05f000..0x0f05ffff), so an ESP32 and an RP2350 panel
// on one bus never get the same derived SN.
#define DERIVED_SN_BLOCK 0xe000u
#define DERIVED_SN_MASK  0x0fffu

// Board I2C: CH422G, GT911 (and the RTC, unused)
#define BOARD_I2C_PORT     I2C_NUM_0
#define BOARD_I2C_SDA_GPIO GPIO_NUM_8
#define BOARD_I2C_SCL_GPIO GPIO_NUM_9
// Expander levels at boot: touch and LCD out of reset, backlight off until the display runs
// (TODO.md step 2), SD CS high: it is the card's D3, high keeps the card in SD mode (icons.c).
#define BOARD_EXIO_AT_BOOT (CH422G_EXIO_TOUCH_RESET | CH422G_EXIO_LCD_RESET | CH422G_EXIO_SD_CS)

static const char *TAG = "main";

static panel_t s_panel;

static uint32_t panel_serial_number(void);
static esp_err_t board_io_start(i2c_master_bus_handle_t *bus);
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
    // After the bus: the panel answers the CLU whatever happens on the I2C bus or the display. A
    // failure is logged, not fatal: the TFBUS module keeps working headless.
    i2c_master_bus_handle_t board_bus;
    if (board_io_start(&board_bus) == ESP_OK) {
        esp_err_t result = icons_start(); // the card's D3 is high from board_io_start(); before the UI looks icons up
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "icons: %s", esp_err_to_name(result));
        }
        result = display_start();
        if (result == ESP_OK) {
            ui_start(&s_panel, panel_lock); // turns the backlight on: LVGL's empty white screen never shows
        }
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "display: %s", esp_err_to_name(result));
        }
        result = touch_start(&s_panel, panel_lock, board_bus); // also without a display: the fields work blind
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "touch: %s", esp_err_to_name(result));
        }
    }
    esp_err_t temperature_result = temperature_start(&s_panel, panel_lock); // on the chip: no board IO needed
    if (temperature_result != ESP_OK) {
        ESP_LOGE(TAG, "temperature: %s", esp_err_to_name(temperature_result));
    }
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

static esp_err_t board_io_start(i2c_master_bus_handle_t *bus)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t result = i2c_new_master_bus(&bus_config, bus);
    if (result == ESP_OK) {
        result = ch422g_init(*bus, BOARD_EXIO_AT_BOOT);
    }
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "board IO (I2C, CH422G): %s", esp_err_to_name(result));
    }
    return result;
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
