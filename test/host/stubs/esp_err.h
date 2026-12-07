// Host stub: ESP-IDF error codes. ESP_ERROR_CHECK aborts as on the target.
#pragma once
#include <stdlib.h>

typedef int esp_err_t;
#define ESP_OK   0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM        0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND     0x105
#define ESP_ERR_TIMEOUT       0x107
#define ESP_ERROR_CHECK(expression)        \
    do {                                   \
        if ((expression) != ESP_OK) {      \
            abort();                       \
        }                                  \
    } while (0)

static inline const char *esp_err_to_name(esp_err_t code)
{
    return code == ESP_OK              ? "ESP_OK"
           : code == ESP_ERR_TIMEOUT   ? "ESP_ERR_TIMEOUT"
           : code == ESP_ERR_NOT_FOUND ? "ESP_ERR_NOT_FOUND"
           : code == ESP_ERR_NO_MEM    ? "ESP_ERR_NO_MEM"
                                       : "ESP_FAIL";
}
