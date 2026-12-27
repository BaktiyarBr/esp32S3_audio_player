#pragma once

#include <unistd.h>

#include "freertos/FreeRTOS.h"

typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *arg);

static inline void vTaskDelay(TickType_t ticks)
{
    usleep(ticks * 1000u);
}

// A task here suspends itself only as its last act: returning does it.
#define vTaskSuspend(task) ((void)0)
