// Host tests for the GT911 driver (main/gt911.c, included) against a fake register map: reset with
// INT low (address 0x5D) through the CH422G line, product id check, touch / leave levels written
// only when they differ (config checksum, "fresh"), reports (ready bit, track id, coordinates and size,
// the large-touch flag, status cleared, at most 5 points), every I2C / expander error returned.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../main/gt911.c"

#define FAKE_BUS    ((i2c_master_bus_handle_t)0x10)
#define FAKE_DEVICE ((i2c_master_dev_handle_t)0x20)

static int failures;

static uint8_t s_registers[0x10000];
static char s_calls[1024];
static int s_call_count;
static int s_fail_at; // 1-based call that fails (0: none)
static uint16_t s_added_address;
static uint32_t s_added_speed;

static void test_init(void);
static void test_init_errors(void);
static void test_levels(void);
static void test_read(void);
static void test_read_errors(void);
static void reset_calls(void);
static void set_point(int index, uint8_t track_id, uint16_t x, uint16_t y, uint16_t size);
static esp_err_t record(const char *call);
static void check(const char *name, int condition);

int main(void)
{
    test_init();
    test_init_errors();
    test_levels();
    test_read();
    test_read_errors();

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

static void test_init(void)
{
    memcpy(&s_registers[GT911_REG_PRODUCT_ID], "911\0", 4);
    reset_calls();
    check("init: ok", gt911_init(FAKE_BUS) == ESP_OK);
    check("init: INT low and an output, reset pulse, INT released (no output reservation left) after 60 ms, then the product id",
          strcmp(s_calls, "int=0; int output; exio 02=0; delay 10; exio 02=1; delay 60; int released; delay 50; "
                          "add; read 8140+4; ") == 0);
    check("init: device 0x5D at 400 kHz", s_added_address == 0x5d && s_added_speed == 400000);

    memcpy(&s_registers[GT911_REG_PRODUCT_ID], "1158", 4);
    check("init: another product id is not found", gt911_init(FAKE_BUS) == ESP_ERR_NOT_FOUND);
    memcpy(&s_registers[GT911_REG_PRODUCT_ID], "911\0", 4);
}

// Each failing call in turn (the GPIO calls and delays cannot fail): returned, nothing after it but
// the rest of the reset timing.
static void test_init_errors(void)
{
    static const struct {
        int call;
        const char *calls;
    } cases[] = {
        {3, "int=0; int output; exio 02=0; delay 10; delay 60; int released; delay 50; "},
        {5, "int=0; int output; exio 02=0; delay 10; exio 02=1; delay 60; int released; delay 50; "},
        {9, "int=0; int output; exio 02=0; delay 10; exio 02=1; delay 60; int released; delay 50; add; "},
        {10, "int=0; int output; exio 02=0; delay 10; exio 02=1; delay 60; int released; delay 50; add; read 8140+4; "},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_calls();
        s_fail_at = cases[i].call;
        esp_err_t result = gt911_init(FAKE_BUS);
        char name[64];
        snprintf(name, sizeof name, "init error at call %d: returned", cases[i].call);
        check(name, result == ESP_FAIL && strcmp(s_calls, cases[i].calls) == 0);
    }
    s_fail_at = 0;
    check("init: device usable again", gt911_init(FAKE_BUS) == ESP_OK);
}

static void test_levels(void)
{
    for (int i = 0; i < GT911_CONFIG_LENGTH; i++) {
        s_registers[GT911_REG_CONFIG + i] = (uint8_t)(i * 7);
    }
    s_registers[GT911_REG_CONFIG + GT911_CONFIG_TOUCH] = 80;
    s_registers[GT911_REG_CONFIG + GT911_CONFIG_LEAVE] = 60;
    bool changed = true;
    reset_calls();
    check("levels: written", gt911_set_levels(60, 40, &changed) == ESP_OK && changed);
    check("levels: config read, block + checksum + fresh written, then 100 ms to store it",
          strcmp(s_calls, "read 8047+184; write 8047+186; delay 100; ") == 0);
    uint8_t sum = 0;
    for (int i = 0; i <= GT911_CONFIG_LENGTH; i++) {
        sum += s_registers[GT911_REG_CONFIG + i];
    }
    check("levels: touch 60 / leave 40, the rest kept, checksum makes the sum 0, fresh = 1",
          s_registers[0x8053] == 60 && s_registers[0x8054] == 40 && s_registers[0x8047] == 0 &&
              s_registers[0x8048] == 7 && sum == 0 && s_registers[0x8100] == 1);

    reset_calls();
    check("levels: already set, not written", gt911_set_levels(60, 40, &changed) == ESP_OK && !changed &&
                                                  strcmp(s_calls, "read 8047+184; ") == 0);
    reset_calls();
    s_fail_at = 1;
    check("levels: read error returned, nothing written", gt911_set_levels(70, 40, &changed) == ESP_FAIL &&
                                                              !changed && strcmp(s_calls, "read 8047+184; ") == 0);
    reset_calls();
    s_fail_at = 2;
    check("levels: write error returned, not changed", gt911_set_levels(70, 40, &changed) == ESP_FAIL && !changed);
    s_fail_at = 0;
}

static void test_read(void)
{
    gt911_report_t report = {.point_count = 9};
    bool has_report = true;
    s_registers[GT911_REG_STATUS] = 0x02; // points, but not ready
    reset_calls();
    check("read: not ready, no report, the status left alone",
          gt911_read(&report, &has_report) == ESP_OK && !has_report && report.point_count == 9 &&
              strcmp(s_calls, "read 814e+1; ") == 0);

    s_registers[GT911_REG_STATUS] = 0x82;
    set_point(0, 3, 0x123, 0x1e0, 0x0135);
    set_point(1, 7, 799, 5, 30);
    reset_calls();
    check("read: two points, status cleared for the next report",
          gt911_read(&report, &has_report) == ESP_OK && has_report && report.point_count == 2 &&
              strcmp(s_calls, "read 814e+1; read 814f+16; write 814e+1; ") == 0 && s_registers[GT911_REG_STATUS] == 0);
    check("read: track id, x, y and size (little-endian)",
          report.point[0].track_id == 3 && report.point[0].x == 0x123 && report.point[0].y == 0x1e0 &&
              report.point[0].size == 0x135 && report.point[1].track_id == 7 && report.point[1].x == 799 &&
              report.point[1].y == 5 && report.point[1].size == 30);
    check("read: no large touch", !report.large_touch);

    s_registers[GT911_REG_STATUS] = 0xc1;
    check("read: large touch flag (status bit 6)",
          gt911_read(&report, &has_report) == ESP_OK && has_report && report.large_touch && report.point_count == 1);

    s_registers[GT911_REG_STATUS] = 0x80;
    reset_calls();
    check("read: all fingers lifted, a report of none",
          gt911_read(&report, &has_report) == ESP_OK && has_report && report.point_count == 0 &&
              strcmp(s_calls, "read 814e+1; write 814e+1; ") == 0);

    s_registers[GT911_REG_STATUS] = 0x8a;
    reset_calls();
    check("read: at most 5 points", gt911_read(&report, &has_report) == ESP_OK && report.point_count == 5 &&
                                        strstr(s_calls, "read 814f+40; ") != NULL);
}

static void test_read_errors(void)
{
    gt911_report_t report = {.point_count = 4};
    bool has_report = true;
    for (int call = 1; call <= 3; call++) {
        s_registers[GT911_REG_STATUS] = 0x81;
        reset_calls();
        s_fail_at = call;
        char name[64];
        snprintf(name, sizeof name, "read error at call %d: returned, no report", call);
        check(name, gt911_read(&report, &has_report) == ESP_FAIL && !has_report && report.point_count == 4);
    }
    s_fail_at = 0;
}

static void reset_calls(void)
{
    s_calls[0] = '\0';
    s_call_count = 0;
}

static void set_point(int index, uint8_t track_id, uint16_t x, uint16_t y, uint16_t size)
{
    uint8_t *bytes = &s_registers[GT911_REG_POINTS + index * GT911_POINT_BYTES];
    bytes[0] = track_id;
    bytes[1] = (uint8_t)x;
    bytes[2] = (uint8_t)(x >> 8);
    bytes[3] = (uint8_t)y;
    bytes[4] = (uint8_t)(y >> 8);
    bytes[5] = (uint8_t)size;
    bytes[6] = (uint8_t)(size >> 8);
}

// Appends the call; returns an error if it is the one that fails.
static esp_err_t record(const char *call)
{
    size_t used = strlen(s_calls);
    snprintf(s_calls + used, sizeof s_calls - used, "%s; ", call);
    return ++s_call_count == s_fail_at ? ESP_FAIL : ESP_OK;
}

static void check(const char *name, int condition)
{
    printf("%s %s\n", condition ? "ok  " : "FAIL", name);
    if (!condition) {
        failures++;
    }
}

// ---- fakes -----------------------------------------------------------------------------------

esp_err_t ch422g_set(uint8_t exio_mask, bool level)
{
    char call[32];
    snprintf(call, sizeof call, "exio %02x=%d", exio_mask, level);
    return record(call);
}

esp_err_t gpio_set_level(gpio_num_t gpio_num, uint32_t level)
{
    char call[32];
    snprintf(call, sizeof call, "%s=%lu", gpio_num == GPIO_NUM_4 ? "int" : "other", (unsigned long)level);
    record(call);
    return ESP_OK;
}

esp_err_t gpio_config(const gpio_config_t *gpio_configuration)
{
    record(gpio_configuration->pin_bit_mask != 1ULL << 4    ? "other config"
           : gpio_configuration->mode == GPIO_MODE_OUTPUT ? "int output"
                                                          : "int input");
    return ESP_OK;
}

esp_err_t gpio_reset_pin(gpio_num_t gpio_num)
{
    record(gpio_num == GPIO_NUM_4 ? "int released" : "other released");
    return ESP_OK;
}

void vTaskDelay(TickType_t ticks_to_delay)
{
    char call[32];
    snprintf(call, sizeof call, "delay %lu", (unsigned long)ticks_to_delay);
    record(call);
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus_handle, const i2c_device_config_t *dev_config,
                                    i2c_master_dev_handle_t *ret_handle)
{
    s_added_address = dev_config->device_address;
    s_added_speed = dev_config->scl_speed_hz;
    *ret_handle = FAKE_DEVICE;
    return bus_handle == FAKE_BUS ? record("add") : ESP_FAIL;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t i2c_dev, const uint8_t *write_buffer, size_t write_size,
                                      uint8_t *read_buffer, size_t read_size, int xfer_timeout_ms)
{
    (void)xfer_timeout_ms;
    uint16_t address = (uint16_t)(write_buffer[0] << 8 | write_buffer[1]);
    char call[32];
    snprintf(call, sizeof call, "read %04x+%zu", address, read_size);
    if (i2c_dev != FAKE_DEVICE || write_size != 2 || record(call) != ESP_OK) {
        return ESP_FAIL;
    }
    memcpy(read_buffer, &s_registers[address], read_size);
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t i2c_dev, const uint8_t *write_buffer, size_t write_size,
                              int xfer_timeout_ms)
{
    (void)xfer_timeout_ms;
    uint16_t address = (uint16_t)(write_buffer[0] << 8 | write_buffer[1]);
    char call[32];
    snprintf(call, sizeof call, "write %04x+%zu", address, write_size - 2);
    if (i2c_dev != FAKE_DEVICE || record(call) != ESP_OK) {
        return ESP_FAIL;
    }
    memcpy(&s_registers[address], write_buffer + 2, write_size - 2);
    return ESP_OK;
}
