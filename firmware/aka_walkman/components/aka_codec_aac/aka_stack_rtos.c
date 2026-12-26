// A task with its stack in PSRAM that runs one call at a time for the caller,
// on the caller's core and at its priority.
#include "aka_aac_priv.h"
#include "aka_stack.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

struct aka_stack {
    TaskHandle_t task;
    SemaphoreHandle_t start;
    SemaphoreHandle_t done;
    void (*fn)(void *arg); // of the call that `start` announces
    void *arg;
};

static void stack_task(void *arg)
{
    aka_stack_t *stack = arg;
    for (;;) {
        xSemaphoreTake(stack->start, portMAX_DELAY);
        stack->fn(stack->arg);
        xSemaphoreGive(stack->done);
    }
}

aka_stack_t *aka_stack_create(size_t bytes)
{
    aka_stack_t *stack = aka_aac_alloc(sizeof(*stack));
    if (stack == NULL) {
        return NULL;
    }
    *stack = (aka_stack_t){.start = xSemaphoreCreateBinary(), .done = xSemaphoreCreateBinary()};
    if (stack->start == NULL || stack->done == NULL
        || xTaskCreatePinnedToCoreWithCaps(stack_task, "aac", bytes, stack,
                                           uxTaskPriorityGet(NULL), &stack->task,
                                           xPortGetCoreID(),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(AKA_AAC_TAG, "no memory for the decoder stack");
        stack->task = NULL;
        aka_stack_destroy(stack);
        return NULL;
    }
    return stack;
}

void aka_stack_run(aka_stack_t *stack, void (*fn)(void *arg), void *arg)
{
    stack->fn = fn;
    stack->arg = arg;
    vTaskPrioritySet(stack->task, uxTaskPriorityGet(NULL));
    xSemaphoreGive(stack->start);
    xSemaphoreTake(stack->done, portMAX_DELAY);
}

void aka_stack_destroy(aka_stack_t *stack)
{
    if (stack == NULL) {
        return;
    }
    if (stack->task != NULL) {
        vTaskDeleteWithCaps(stack->task);
    }
    if (stack->start != NULL) {
        vSemaphoreDelete(stack->start);
    }
    if (stack->done != NULL) {
        vSemaphoreDelete(stack->done);
    }
    heap_caps_free(stack);
}
