// CH422G IO expander. The chip has no register addresses: each function is its own I2C address
// (ESP-IDF esp_io_expander_ch422g: WR_SET 0x48 >> 1, WR_IO 0x70 >> 1), one data byte per write.
// Not esp_io_expander_ch422g itself: two writes do not need a dependency (TODO.md step 2).
#include "ch422g.h"

#define CH422G_MODE_ADDRESS   0x24 // system parameters: bit 0 IO_OE (EXIO0..7 push-pull outputs)
#define CH422G_OUTPUT_ADDRESS 0x38 // EXIO0..7 output levels
#define CH422G_MODE_OUTPUTS   0x01
#define CH422G_SCL_HZ         400000
#define CH422G_TIMEOUT_MS     50

static i2c_master_dev_handle_t s_mode_device;
static i2c_master_dev_handle_t s_output_device;
static uint8_t s_outputs;

static esp_err_t add_device(i2c_master_bus_handle_t bus, uint16_t address, i2c_master_dev_handle_t *device);
static esp_err_t write_byte(i2c_master_dev_handle_t device, uint8_t value);

// Mode first, then the levels (as the Waveshare demo): until the mode write the lines are inputs.
esp_err_t ch422g_init(i2c_master_bus_handle_t bus, uint8_t outputs)
{
    esp_err_t result = add_device(bus, CH422G_MODE_ADDRESS, &s_mode_device);
    if (result == ESP_OK) {
        result = add_device(bus, CH422G_OUTPUT_ADDRESS, &s_output_device);
    }
    if (result == ESP_OK) {
        result = write_byte(s_mode_device, CH422G_MODE_OUTPUTS);
    }
    if (result == ESP_OK) {
        result = write_byte(s_output_device, outputs);
    }
    if (result != ESP_OK) {
        s_output_device = NULL; // ch422g_set() refuses until a successful init
        return result;
    }
    s_outputs = outputs;
    return ESP_OK;
}

esp_err_t ch422g_set(uint8_t exio_mask, bool level)
{
    if (!s_output_device) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t outputs = level ? (uint8_t)(s_outputs | exio_mask) : (uint8_t)(s_outputs & ~exio_mask);
    esp_err_t result = write_byte(s_output_device, outputs);
    if (result == ESP_OK) {
        s_outputs = outputs;
    }
    return result;
}

static esp_err_t add_device(i2c_master_bus_handle_t bus, uint16_t address, i2c_master_dev_handle_t *device)
{
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = CH422G_SCL_HZ,
    };
    return i2c_master_bus_add_device(bus, &device_config, device);
}

static esp_err_t write_byte(i2c_master_dev_handle_t device, uint8_t value)
{
    return i2c_master_transmit(device, &value, 1, CH422G_TIMEOUT_MS);
}
