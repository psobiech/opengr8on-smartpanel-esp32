// Host stub: the SDMMC slot configuration of main/icons.c.
#pragma once
#include <stdint.h>

#include "driver/gpio.h"
#include "sdmmc_cmd.h"

typedef struct {
    gpio_num_t clk;
    gpio_num_t cmd;
    gpio_num_t d0;
    gpio_num_t d1;
    gpio_num_t d2;
    gpio_num_t d3;
    uint8_t width;
    uint32_t flags;
} sdmmc_slot_config_t;

#define SDMMC_HOST_SLOT_1               1
#define SDMMC_SLOT_FLAG_INTERNAL_PULLUP (1u << 0)
#define SDMMC_HOST_DEFAULT()            {.slot = SDMMC_HOST_SLOT_1}
// The ESP32-S3 defaults (D1 = GPIO 4)
#define SDMMC_SLOT_CONFIG_DEFAULT() {.clk = 14, .cmd = 15, .d0 = 2, .d1 = 4, .d2 = 12, .d3 = 13, .width = 0, .flags = 0}
