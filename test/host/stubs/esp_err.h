// Host stub: ESP-IDF error codes. ESP_ERROR_CHECK aborts as on the target.
#pragma once
#include <stdlib.h>

typedef int esp_err_t;
#define ESP_OK   0
#define ESP_FAIL -1
#define ESP_ERROR_CHECK(expression)        \
    do {                                   \
        if ((expression) != ESP_OK) {      \
            abort();                       \
        }                                  \
    } while (0)
