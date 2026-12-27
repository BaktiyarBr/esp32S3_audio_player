// What the upstream sources get from the player instead of the plain C library
// and FreeRTOS. CMakeLists.txt forces this header into each of them.
//
// Internal RAM is scarce: their memory comes from PSRAM, and their tasks have
// their stacks there. Such a task must not touch flash (no NVS), which only
// hap_init() does, and aka_ap_ctrl.c calls that from a task of its own.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// PSRAM, else whatever there is. free() releases them.
void *aka_ap_malloc(size_t size);
void *aka_ap_calloc(size_t count, size_t size);
void *aka_ap_realloc(void *memory, size_t size);

// As xTaskCreatePinnedToCore, with `depth` in bytes and some to spare.
BaseType_t aka_ap_task_create(TaskFunction_t fn, const char *name, uint32_t depth, void *param,
                              UBaseType_t priority, TaskHandle_t *handle, BaseType_t core);
// As vTaskDelete. A task that ends itself is only parked here: its stack is
// freed by the next aka_ap_tasks_reap().
void aka_ap_task_delete(TaskHandle_t task);

// Frees the tasks that have ended. From one task only, never one of them.
void aka_ap_tasks_reap(void);
// How many are alive, or ended and not yet reaped.
unsigned aka_ap_tasks_alive(void);
// Of those, the RTSP server's own: the listener, the clients, the event port.
unsigned aka_ap_rtsp_tasks_alive(void);

#ifdef AKA_AP_REDIRECT
#define malloc(size) aka_ap_malloc(size)
#define calloc(count, size) aka_ap_calloc(count, size)
#define realloc(memory, size) aka_ap_realloc(memory, size)
#define xTaskCreate(fn, name, depth, param, priority, handle) \
    aka_ap_task_create(fn, name, depth, param, priority, handle, tskNO_AFFINITY)
#define xTaskCreatePinnedToCore(fn, name, depth, param, priority, handle, core) \
    aka_ap_task_create(fn, name, depth, param, priority, handle, core)
#define vTaskDelete(task) aka_ap_task_delete(task)
#endif
