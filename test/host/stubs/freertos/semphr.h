// Host stub: the mutex calls of main/; the test defines them (and can check the lock is held).
#pragma once
#include "FreeRTOS.h"

typedef struct host_semaphore *SemaphoreHandle_t;
typedef struct {
    int storage;
} StaticSemaphore_t;

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *mutex_buffer);
BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks_to_wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore);
