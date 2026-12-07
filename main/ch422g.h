// CH422G IO expander on the board's I2C bus: EXIO0..EXIO7 as push-pull outputs.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

// EXIO lines of the ESP32-S3-Touch-LCD-4.3 (Waveshare schematic / demo)
#define CH422G_EXIO_TOUCH_RESET (1u << 1) // GT911 reset, active low
#define CH422G_EXIO_BACKLIGHT   (1u << 2) // backlight enable (on/off only, no PWM)
#define CH422G_EXIO_LCD_RESET   (1u << 3) // LCD reset, active low
#define CH422G_EXIO_SD_CS       (1u << 4) // SD card chip select (SPI mode, active low) = D3 (SD mode)
#define CH422G_EXIO_USB_SELECT  (1u << 5) // native USB / CAN on GPIO 19/20

// Add the expander to the bus and switch EXIO0..7 to outputs at the given levels (bit n = EXIOn).
esp_err_t ch422g_init(i2c_master_bus_handle_t bus, uint8_t outputs);

// Drive the lines in exio_mask to level; the other lines keep theirs. ESP_ERR_INVALID_STATE before
// ch422g_init(). On an I2C error the remembered levels stay as before (the next call rewrites them).
esp_err_t ch422g_set(uint8_t exio_mask, bool level);
