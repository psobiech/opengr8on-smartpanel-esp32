// Host stub: the ESP-IDF GPIO driver calls of main/; the test defines them.
#pragma once
#include <stdint.h>

#include "esp_err.h"

typedef int gpio_num_t;
#define GPIO_NUM_8  8
#define GPIO_NUM_9  9
#define GPIO_NUM_15 15
#define GPIO_NUM_16 16
typedef enum { GPIO_MODE_INPUT = 1, GPIO_MODE_OUTPUT = 2 } gpio_mode_t;
typedef struct {
    uint64_t pin_bit_mask;
    gpio_mode_t mode;
} gpio_config_t;

esp_err_t gpio_config(const gpio_config_t *gpio_configuration);
esp_err_t gpio_set_level(gpio_num_t gpio_num, uint32_t level);
