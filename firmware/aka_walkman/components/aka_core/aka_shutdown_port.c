// FreeRTOS version of the shutdown runner's port layer: each handler runs in its
// own task so that one that hangs can be left behind.
#include <stdlib.h>

#include "aka_shutdown_port.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define HANDLER_STACK_BYTES 4096
#define US_PER_MS 1000

typedef struct {
    SemaphoreHandle_t idle; // taken while the handler task runs
    aka_shutdown_fn fn;
    esp_err_t rc;
} job_t;

static StaticSemaphore_t lock_storage;
static SemaphoreHandle_t lock;

// Created before app_main so that the first callers cannot race for it.
__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_storage);
}

void aka_shutdown_port_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void aka_shutdown_port_unlock(void)
{
    xSemaphoreGive(lock);
}

uint32_t aka_shutdown_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

static void run_job(void *arg)
{
    job_t *job = arg;
    job->rc = job->fn();
    xSemaphoreGive(job->idle);
    vTaskDelete(NULL);
}

static job_t *job_of(aka_shutdown_t *handler)
{
    if (handler->port != NULL) {
        return handler->port;
    }
    job_t *job = calloc(1, sizeof(*job));
    if (job == NULL) {
        return NULL;
    }
    job->idle = xSemaphoreCreateBinary();
    if (job->idle == NULL) {
        free(job);
        return NULL;
    }
    xSemaphoreGive(job->idle);
    job->fn = handler->fn;
    handler->port = job;
    return job;
}

bool aka_shutdown_port_call(aka_shutdown_t *handler, uint32_t budget_ms, esp_err_t *rc)
{
    job_t *job = job_of(handler);
    if (job == NULL) {
        *rc = ESP_ERR_NO_MEM;
        return true;
    }
    // Still running from an earlier call that timed out.
    if (xSemaphoreTake(job->idle, 0) != pdTRUE) {
        return false;
    }
    if (xTaskCreate(run_job, handler->name, HANDLER_STACK_BYTES, job,
                    uxTaskPriorityGet(NULL), NULL) != pdPASS) {
        xSemaphoreGive(job->idle);
        *rc = ESP_ERR_NO_MEM;
        return true;
    }
    if (xSemaphoreTake(job->idle, pdMS_TO_TICKS(budget_ms)) != pdTRUE) {
        return false;
    }
    *rc = job->rc;
    xSemaphoreGive(job->idle);
    return true;
}
