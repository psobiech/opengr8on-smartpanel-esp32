// GT911 (Goodix programming guide). 16-bit register addresses, high byte first. Polled: the status
// register's ready bit says a new report is waiting; clearing the status starts the next one. Not
// esp_lcd_touch_gt911: the finger handling needs the track id per point, and reading the report is
// a few registers.
#include "gt911.h"

#include <string.h>

#include "ch422g.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define GT911_ADDRESS        0x5d // INT low while the reset is released
#define GT911_INT_GPIO       GPIO_NUM_4
#define GT911_SCL_HZ         400000
#define GT911_TIMEOUT_MS     50
#define GT911_RESET_LOW_MS   10
#define GT911_INT_HOLD_MS    60 // INT kept low after the reset (address latched, >= 55 ms), then released
#define GT911_BOOT_MS        50 // firmware up before the first register access
#define GT911_CONFIG_SAVE_MS 100

#define GT911_REG_CONFIG     0x8047 // config block, GT911_CONFIG_LENGTH bytes, then checksum and "fresh"
#define GT911_REG_PRODUCT_ID 0x8140
#define GT911_REG_STATUS     0x814e
#define GT911_REG_POINTS     0x814f

#define GT911_STATUS_READY      0x80
#define GT911_STATUS_LARGE      0x40 // large touch detected
#define GT911_STATUS_POINT_MASK 0x0f
#define GT911_POINT_BYTES       8 // track id, x (2), y (2), size (2), reserved
#define GT911_CONFIG_LENGTH     184
#define GT911_CONFIG_TOUCH      12 // offsets in the config block: 0x8053, 0x8054
#define GT911_CONFIG_LEAVE      13

static i2c_master_dev_handle_t s_device;

static esp_err_t reset(void);
static esp_err_t read_registers(uint16_t address, uint8_t *data, size_t length);
static esp_err_t write_registers(uint16_t address, const uint8_t *data, size_t length);

esp_err_t gt911_init(i2c_master_bus_handle_t bus)
{
    esp_err_t result = reset();
    if (result != ESP_OK) {
        return result;
    }
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = GT911_ADDRESS,
        .scl_speed_hz = GT911_SCL_HZ,
    };
    result = i2c_master_bus_add_device(bus, &device_config, &s_device);
    if (result != ESP_OK) {
        return result;
    }
    char product_id[4];
    result = read_registers(GT911_REG_PRODUCT_ID, (uint8_t *)product_id, sizeof product_id);
    if (result == ESP_OK && memcmp(product_id, "911", 3) != 0) {
        result = ESP_ERR_NOT_FOUND;
    }
    return result;
}

// The config version (first byte) is kept: the GT911 refuses a lower one. Checksum: two's
// complement of the byte sum; "fresh" = 1 makes the GT911 apply and store the block.
esp_err_t gt911_set_levels(uint8_t touch_level, uint8_t leave_level, bool *changed)
{
    *changed = false;
    uint8_t config[GT911_CONFIG_LENGTH + 2];
    esp_err_t result = read_registers(GT911_REG_CONFIG, config, GT911_CONFIG_LENGTH);
    if (result != ESP_OK ||
        (config[GT911_CONFIG_TOUCH] == touch_level && config[GT911_CONFIG_LEAVE] == leave_level)) {
        return result;
    }
    config[GT911_CONFIG_TOUCH] = touch_level;
    config[GT911_CONFIG_LEAVE] = leave_level;
    uint8_t sum = 0;
    for (size_t i = 0; i < GT911_CONFIG_LENGTH; i++) {
        sum += config[i];
    }
    config[GT911_CONFIG_LENGTH] = (uint8_t)(~sum + 1);
    config[GT911_CONFIG_LENGTH + 1] = 1;
    result = write_registers(GT911_REG_CONFIG, config, sizeof config);
    vTaskDelay(pdMS_TO_TICKS(GT911_CONFIG_SAVE_MS));
    *changed = result == ESP_OK;
    return result;
}

esp_err_t gt911_read(gt911_report_t *report, bool *has_report)
{
    *has_report = false;
    uint8_t status;
    esp_err_t result = read_registers(GT911_REG_STATUS, &status, 1);
    if (result != ESP_OK || !(status & GT911_STATUS_READY)) {
        return result;
    }
    uint8_t point_count = status & GT911_STATUS_POINT_MASK;
    if (point_count > GT911_MAX_POINTS) {
        point_count = GT911_MAX_POINTS;
    }
    uint8_t points[GT911_MAX_POINTS * GT911_POINT_BYTES];
    if (point_count) {
        result = read_registers(GT911_REG_POINTS, points, (size_t)point_count * GT911_POINT_BYTES);
    }
    const uint8_t clear = 0;
    if (result == ESP_OK) {
        result = write_registers(GT911_REG_STATUS, &clear, 1); // next report
    }
    if (result != ESP_OK) {
        return result;
    }
    report->large_touch = (status & GT911_STATUS_LARGE) != 0;
    report->point_count = point_count;
    for (int i = 0; i < point_count; i++) {
        const uint8_t *bytes = &points[i * GT911_POINT_BYTES];
        report->point[i] = (gt911_point_t){
            .track_id = bytes[0],
            .x = (uint16_t)(bytes[1] | bytes[2] << 8),
            .y = (uint16_t)(bytes[3] | bytes[4] << 8),
            .size = (uint16_t)(bytes[5] | bytes[6] << 8),
        };
    }
    *has_report = true;
    return ESP_OK;
}

// INT low through the reset release selects 0x5D (high: 0x14), then INT is the GT911's output:
// gpio_reset_pin() releases the pin (an input again, the output reservation dropped).
static esp_err_t reset(void)
{
    gpio_set_level(GT911_INT_GPIO, 0);
    gpio_config(&(gpio_config_t){.pin_bit_mask = 1ULL << GT911_INT_GPIO, .mode = GPIO_MODE_OUTPUT});
    esp_err_t result = ch422g_set(CH422G_EXIO_TOUCH_RESET, false);
    vTaskDelay(pdMS_TO_TICKS(GT911_RESET_LOW_MS));
    if (result == ESP_OK) {
        result = ch422g_set(CH422G_EXIO_TOUCH_RESET, true);
    }
    vTaskDelay(pdMS_TO_TICKS(GT911_INT_HOLD_MS));
    gpio_reset_pin(GT911_INT_GPIO);
    vTaskDelay(pdMS_TO_TICKS(GT911_BOOT_MS));
    return result;
}

static esp_err_t read_registers(uint16_t address, uint8_t *data, size_t length)
{
    const uint8_t register_address[2] = {(uint8_t)(address >> 8), (uint8_t)address};
    return i2c_master_transmit_receive(s_device, register_address, sizeof register_address, data, length,
                                       GT911_TIMEOUT_MS);
}

static esp_err_t write_registers(uint16_t address, const uint8_t *data, size_t length)
{
    uint8_t buffer[2 + GT911_CONFIG_LENGTH + 2];
    buffer[0] = (uint8_t)(address >> 8);
    buffer[1] = (uint8_t)address;
    memcpy(buffer + 2, data, length);
    return i2c_master_transmit(s_device, buffer, 2 + length, GT911_TIMEOUT_MS);
}
