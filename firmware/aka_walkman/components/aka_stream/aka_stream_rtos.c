// The stream on the board: its task and what aka_stream_port.h asks for, the
// network apart.
#include "aka_stream_core.h"
#include "aka_wifi.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// On the network's core, below the Wi-Fi and TCP tasks.
#define TASK_CORE 0
#define TASK_PRIORITY 5
#define TASK_STACK_BYTES (12 * 1024) // the TLS handshake is the deepest
#define US_PER_MS 1000

void *aka_stream_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_stream_port_free(void *memory)
{
    heap_caps_free(memory);
}

uint32_t aka_stream_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

void aka_stream_port_sleep(uint32_t ms)
{
    const TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

void *aka_stream_port_mutex_new(void)
{
    return xSemaphoreCreateMutex();
}

void aka_stream_port_mutex_delete(void *mutex)
{
    vSemaphoreDelete(mutex);
}

void aka_stream_port_lock(void *mutex)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
}

void aka_stream_port_unlock(void *mutex)
{
    xSemaphoreGive(mutex);
}

static void stream_task(void *arg)
{
    aka_stream_t *stream = arg;
    aka_wifi_streaming(true);
    while (aka_stream_core_step(stream)) {
    }
    aka_wifi_streaming(false);
    ESP_LOGD(AKA_STREAM_TAG, "stream task stack free=%u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    aka_stream_core_task_done(stream); // may free the stream
    vTaskDeleteWithCaps(NULL);
}

bool aka_stream_port_start(aka_stream_t *stream)
{
    // The stack is in PSRAM: internal RAM is scarce. This task writes no flash.
    return xTaskCreatePinnedToCoreWithCaps(stream_task, "stream", TASK_STACK_BYTES, stream,
                                           TASK_PRIORITY, NULL, TASK_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
           == pdPASS;
}
