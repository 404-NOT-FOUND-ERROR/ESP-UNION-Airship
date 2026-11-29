#pragma once
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack,
                      void *arg, UBaseType_t priority, TaskHandle_t *out);
void vTaskDelay(TickType_t ticks);
void vTaskDelayUntil(TickType_t *last, TickType_t period);
void vTaskDelete(TaskHandle_t task);
TickType_t xTaskGetTickCount(void);
