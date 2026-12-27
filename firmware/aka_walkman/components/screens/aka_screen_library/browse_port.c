// The device half: memory, the file lock, and a redraw when the player moves
// on, so that the queue screen marks the right entry.
#include <stdint.h>

#include "aka_events.h"
#include "aka_module.h"
#include "aka_sd.h"
#include "aka_ui.h"
#include "browse_port.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// A feature: after the services it uses.
#define MODULE_PRIORITY 320

static const char *TAG = "browse";

static StaticSemaphore_t lock_storage;
static SemaphoreHandle_t lock;

__attribute__((constructor)) static void create_lock(void)
{
    lock = xSemaphoreCreateMutexStatic(&lock_storage);
}

const char *aka_browse_port_root(void)
{
    return AKA_SD_MOUNT_POINT;
}

bool aka_browse_port_card(void)
{
    return aka_sd_is_mounted();
}

void *aka_browse_port_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_browse_port_free(void *pointer)
{
    heap_caps_free(pointer);
}

void aka_browse_port_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void aka_browse_port_unlock(void)
{
    xSemaphoreGive(lock);
}

static void on_play(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    aka_ui_redraw();
}

static esp_err_t setup(void)
{
    static const int32_t EVENTS[] = {AKA_EVENT_PLAY_STARTED, AKA_EVENT_PLAY_STOPPED,
                                     AKA_EVENT_PLAY_TRACK_CHANGED};
    for (size_t i = 0; i < sizeof(EVENTS) / sizeof(EVENTS[0]); i++) {
        const esp_err_t err = esp_event_handler_register(AKA_EVENT, EVENTS[i], on_play, NULL);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
            return err;
        }
    }
    return ESP_OK;
}

AKA_MODULE(aka_screen_library, setup, MODULE_PRIORITY);
