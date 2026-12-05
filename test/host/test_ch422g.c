// Host tests for the CH422G IO expander driver (main/ch422g.c, included) on a fake I2C bus that
// records every write as "<address><-<byte>".
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/ch422g.c"

#define FAKE_BUS ((i2c_master_bus_handle_t)0x10)

static int failures;

static char s_writes[512];
static uint32_t s_device_speeds[2];
static int s_devices_added;
static int s_fail_add_at;      // 1-based device add that fails (0: none)
static int s_fail_transmit_at; // 1-based transmit that fails (0: none)
static int s_transmits;

static void test_set_before_init(void);
static void test_init_fails_on_add(void);
static void test_init_fails_on_write(void);
static void test_init(void);
static void test_set(void);
static void test_set_fails(void);
static void reset_bus(void);
static void check(const char *name, int condition);

int main(void)
{
    test_set_before_init();
    test_init_fails_on_add();
    test_init_fails_on_write();
    test_init();
    test_set();
    test_set_fails();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_set_before_init(void)
{
    reset_bus();
    check("set before init: refused, nothing written",
          ch422g_set(CH422G_EXIO_BACKLIGHT, true) == ESP_ERR_INVALID_STATE && s_writes[0] == '\0');
}

static void test_init_fails_on_add(void)
{
    reset_bus();
    s_fail_add_at = 2;
    check("init: device add error returned, nothing written",
          ch422g_init(FAKE_BUS, 0x0a) == ESP_FAIL && s_writes[0] == '\0');
    check("init failed: set still refused", ch422g_set(CH422G_EXIO_BACKLIGHT, true) == ESP_ERR_INVALID_STATE);
}

static void test_init_fails_on_write(void)
{
    reset_bus();
    s_fail_transmit_at = 1;
    check("init: mode write error returned, levels not written",
          ch422g_init(FAKE_BUS, 0x0a) == ESP_ERR_TIMEOUT && s_writes[0] == '\0');
    check("init failed: set still refused", ch422g_set(CH422G_EXIO_BACKLIGHT, true) == ESP_ERR_INVALID_STATE);
}

static void test_init(void)
{
    reset_bus();
    check("init: ok", ch422g_init(FAKE_BUS, CH422G_EXIO_TOUCH_RESET | CH422G_EXIO_LCD_RESET) == ESP_OK);
    check("init: mode (0x24) to push-pull outputs, then the levels (0x38)",
          strcmp(s_writes, "24<-01; 38<-0a; ") == 0);
    check("init: both devices at 400 kHz", s_devices_added == 2 && s_device_speeds[0] == 400000 &&
                                               s_device_speeds[1] == 400000);
}

static void test_set(void)
{
    reset_bus();
    check("set: backlight on, other lines kept",
          ch422g_set(CH422G_EXIO_BACKLIGHT, true) == ESP_OK && strcmp(s_writes, "38<-0e; ") == 0);
    reset_bus();
    check("set: touch and LCD reset low together",
          ch422g_set(CH422G_EXIO_TOUCH_RESET | CH422G_EXIO_LCD_RESET, false) == ESP_OK &&
              strcmp(s_writes, "38<-04; ") == 0);
    reset_bus();
    check("set: a line already at the level is written again (same byte)",
          ch422g_set(CH422G_EXIO_SD_CS, false) == ESP_OK && strcmp(s_writes, "38<-04; ") == 0);
}

static void test_set_fails(void)
{
    reset_bus();
    s_fail_transmit_at = 1;
    check("set: I2C error returned", ch422g_set(CH422G_EXIO_USB_SELECT, true) == ESP_ERR_TIMEOUT);
    reset_bus();
    check("set after an error: the failed change is not kept",
          ch422g_set(CH422G_EXIO_BACKLIGHT, false) == ESP_OK && strcmp(s_writes, "38<-00; ") == 0);
}

static void reset_bus(void)
{
    s_writes[0] = '\0';
    s_devices_added = 0;
    s_transmits = 0;
    s_fail_add_at = 0;
    s_fail_transmit_at = 0;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes: a device handle is its 7-bit address ---------------------------------------------

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus_handle, const i2c_device_config_t *dev_config,
                                    i2c_master_dev_handle_t *ret_handle)
{
    if (bus_handle != FAKE_BUS || dev_config->dev_addr_length != I2C_ADDR_BIT_LEN_7) {
        check("device added on the board bus, 7-bit address", 0);
    }
    if (++s_devices_added == s_fail_add_at) {
        return ESP_FAIL;
    }
    s_device_speeds[(s_devices_added - 1) % 2] = dev_config->scl_speed_hz;
    *ret_handle = (i2c_master_dev_handle_t)(uintptr_t)dev_config->device_address;
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t i2c_dev, const uint8_t *write_buffer, size_t write_size,
                              int xfer_timeout_ms)
{
    if (write_size != 1 || xfer_timeout_ms <= 0) {
        check("one byte per write, bounded timeout", 0);
    }
    if (++s_transmits == s_fail_transmit_at) {
        return ESP_ERR_TIMEOUT;
    }
    size_t used = strlen(s_writes);
    snprintf(s_writes + used, sizeof s_writes - used, "%02x<-%02x; ", (unsigned)(uintptr_t)i2c_dev, write_buffer[0]);
    return ESP_OK;
}
