#include <string.h>

#include "aka_events.h"
#include "esp_event.h"

static int counts[AKA_EVENT_COUNT];
static esp_err_t errors[AKA_EVENT_COUNT];

esp_err_t esp_event_post(esp_event_base_t base, int32_t id, const void *data, size_t size,
                         uint32_t ticks)
{
    (void)ticks;
    if (strcmp(base, AKA_EVENT) != 0 || id < 0 || id >= AKA_EVENT_COUNT
        || size != sizeof(aka_event_sd_t)) {
        return ESP_ERR_INVALID_ARG;
    }
    counts[id]++;
    errors[id] = ((const aka_event_sd_t *)data)->err;
    return ESP_OK;
}

int fake_event_count(int32_t id)
{
    return counts[id];
}

esp_err_t fake_event_last_err(int32_t id)
{
    return counts[id] > 0 ? errors[id] : ESP_FAIL;
}

void fake_events_reset(void)
{
    memset(counts, 0, sizeof(counts));
}
