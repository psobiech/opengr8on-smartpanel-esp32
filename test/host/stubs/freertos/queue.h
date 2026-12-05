// Host stub: the queue calls of main/panel_bus.c; the test defines them.
#pragma once
#include "FreeRTOS.h"

typedef struct host_queue *QueueHandle_t;

BaseType_t xQueueReceive(QueueHandle_t queue, void *item, TickType_t ticks_to_wait);
BaseType_t xQueueReset(QueueHandle_t queue);
