// Ordered shutdown registry. The OS part is behind aka_shutdown_port.h.
#include <string.h>

#include "aka_shutdown.h"
#include "aka_shutdown_port.h"
#include "esp_log.h"

#define CORE_TAG "core"
// Time a handler still gets once the shared budget is used up.
#define MIN_SLICE_MS 50

// Sorted by (priority, name). Written only by constructors, before any task.
static aka_shutdown_t *handlers;

static int compare(const aka_shutdown_t *a, const aka_shutdown_t *b)
{
    if (a->priority != b->priority) {
        return a->priority < b->priority ? -1 : 1;
    }
    return strcmp(a->name, b->name);
}

void aka_shutdown_register(aka_shutdown_t *handler)
{
    aka_shutdown_t **slot = &handlers;
    while (*slot != NULL && compare(*slot, handler) <= 0) {
        slot = &(*slot)->next;
    }
    handler->next = *slot;
    *slot = handler;
}

void aka_shutdown_run(uint32_t timeout_ms)
{
    // A second caller waits: it must not reach "hardware off" (and then cut the
    // power) while the first one is still saving state.
    aka_shutdown_port_lock();
    const uint32_t start = aka_shutdown_port_now_ms();

    for (aka_shutdown_t *handler = handlers; handler != NULL; handler = handler->next) {
        const uint32_t used = aka_shutdown_port_now_ms() - start;
        uint32_t budget = used < timeout_ms ? timeout_ms - used : 0;
        if (budget < MIN_SLICE_MS) {
            budget = MIN_SLICE_MS;
        }

        esp_err_t rc = ESP_OK;
        if (!aka_shutdown_port_call(handler, budget, &rc)) {
            ESP_LOGW(CORE_TAG, "shutdown timeout %s", handler->name);
        } else if (rc == ESP_OK) {
            ESP_LOGI(CORE_TAG, "shutdown %s rc=%s", handler->name, esp_err_to_name(rc));
        } else {
            ESP_LOGE(CORE_TAG, "shutdown %s rc=%s", handler->name, esp_err_to_name(rc));
        }
    }
    aka_shutdown_port_unlock();
}
