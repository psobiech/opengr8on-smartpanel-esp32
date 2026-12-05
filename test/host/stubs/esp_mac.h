// Host stub: the factory MAC address read of main/main.c; the test defines it.
#pragma once
#include <stdint.h>

#include "esp_err.h"

esp_err_t esp_efuse_mac_get_default(uint8_t *mac);
