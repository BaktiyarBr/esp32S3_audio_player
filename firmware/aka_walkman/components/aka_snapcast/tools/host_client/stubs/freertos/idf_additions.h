#pragma once

#include <stdint.h>

#include "freertos/task.h"

BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name, uint32_t stack,
                                           void *arg, int priority, TaskHandle_t *task, int core,
                                           uint32_t caps);
void vTaskDeleteWithCaps(TaskHandle_t task); // joins
