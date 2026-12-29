// Only as the "I am done" signal of a task, which joining the thread gives too.
#pragma once

#include "freertos/FreeRTOS.h"

typedef void *SemaphoreHandle_t;
typedef int StaticSemaphore_t;

#define xSemaphoreCreateBinaryStatic(memory) ((void *)(memory))
#define xSemaphoreGive(semaphore) ((void)(semaphore))
#define xSemaphoreTake(semaphore, ticks) ((void)(semaphore))
