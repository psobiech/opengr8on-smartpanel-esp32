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

// Spinlock critical sections: nothing to exclude in a single-threaded test; the depth shows whether
// code runs inside one.
typedef struct {
    int unused;
} portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {0}
extern int host_critical_depth;
#define portENTER_CRITICAL(mux) ((void)(mux), host_critical_depth++)
#define portEXIT_CRITICAL(mux)  ((void)(mux), host_critical_depth--)
