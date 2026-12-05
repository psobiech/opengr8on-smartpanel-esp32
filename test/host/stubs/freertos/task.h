// Host stub: task creation; the test defines it (the task function is called by the test).
#pragma once
#include "FreeRTOS.h"

typedef struct host_task *TaskHandle_t;

BaseType_t xTaskCreatePinnedToCore(void (*task_function)(void *), const char *name, uint32_t stack_depth,
                                   void *parameters, UBaseType_t priority, TaskHandle_t *created_task,
                                   BaseType_t core_id);
void vTaskDelay(TickType_t ticks_to_delay);
