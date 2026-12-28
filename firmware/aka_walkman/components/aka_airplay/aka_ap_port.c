// Memory and tasks of the upstream sources: see aka_ap_port.h.
#include <string.h>

#include "aka_ap_port.h"
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"

#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
// Upstream's stacks are sized for internal RAM; PSRAM is not short.
#define STACK_SPARE_BYTES 2048u
// Server, two clients, event port, two receivers, decoder, two clocks, DACP.
#define ENDED_MAX 16

void *aka_ap_malloc(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, PSRAM, MALLOC_CAP_DEFAULT);
}

void *aka_ap_calloc(size_t count, size_t size)
{
    return heap_caps_calloc_prefer(count, size, 2, PSRAM, MALLOC_CAP_DEFAULT);
}

void *aka_ap_realloc(void *memory, size_t size)
{
    return heap_caps_realloc_prefer(memory, size, 2, PSRAM, MALLOC_CAP_DEFAULT);
}

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
// Behind `lock`.
static unsigned alive;
static unsigned rtsp_alive;
static TaskHandle_t ended[ENDED_MAX];
static size_t ended_count;

static bool is_rtsp(const char *name)
{
    return strncmp(name, "rtsp", 4) == 0 || strcmp(name, "event_port") == 0;
}

static void count(const char *name, int step)
{
    taskENTER_CRITICAL(&lock);
    alive += step;
    rtsp_alive += is_rtsp(name) ? step : 0;
    taskEXIT_CRITICAL(&lock);
}

BaseType_t aka_ap_task_create(TaskFunction_t fn, const char *name, uint32_t depth, void *param,
                              UBaseType_t priority, TaskHandle_t *handle, BaseType_t core)
{
    count(name, 1); // first: the task may end before this returns
    const BaseType_t made = xTaskCreatePinnedToCoreWithCaps(fn, name, depth + STACK_SPARE_BYTES,
                                                            param, priority, handle, core, PSRAM);
    if (made != pdPASS) {
        count(name, -1);
    }
    return made;
}

static void add_ended(TaskHandle_t task)
{
    for (;;) {
        taskENTER_CRITICAL(&lock);
        const bool room = ended_count < ENDED_MAX;
        if (room) {
            ended[ended_count++] = task;
        }
        taskEXIT_CRITICAL(&lock);
        if (room) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10)); // until the next reap
    }
}

void aka_ap_task_delete(TaskHandle_t task)
{
    if (task != NULL && task != xTaskGetCurrentTaskHandle()) {
        vTaskSuspend(task);
        add_ended(task);
        return;
    }
    add_ended(xTaskGetCurrentTaskHandle());
    for (;;) {
        vTaskSuspend(NULL);
    }
}

static TaskHandle_t take_ended(void)
{
    taskENTER_CRITICAL(&lock);
    const TaskHandle_t task = ended_count > 0 ? ended[--ended_count] : NULL;
    taskEXIT_CRITICAL(&lock);
    return task;
}

void aka_ap_tasks_reap(void)
{
    for (TaskHandle_t task = take_ended(); task != NULL; task = take_ended()) {
        count(pcTaskGetName(task), -1);
        vTaskDeleteWithCaps(task); // waits until it is off its core
    }
}

unsigned aka_ap_tasks_alive(void)
{
    taskENTER_CRITICAL(&lock);
    const unsigned now = alive;
    taskEXIT_CRITICAL(&lock);
    return now;
}

unsigned aka_ap_rtsp_tasks_alive(void)
{
    taskENTER_CRITICAL(&lock);
    const unsigned now = rtsp_alive;
    taskEXIT_CRITICAL(&lock);
    return now;
}
