// Host stub: the FreeRTOS types and constants the firmware uses (single-threaded tests).
#pragma once
#include <stdint.h>

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
#define pdTRUE               1
#define pdFALSE              0
#define pdPASS               pdTRUE
#define pdFAIL               pdFALSE
#define portMAX_DELAY        0xffffffffu
#define configMAX_PRIORITIES 25
#define portTICK_PERIOD_MS   1
#define pdMS_TO_TICKS(milliseconds) ((TickType_t)(milliseconds))
