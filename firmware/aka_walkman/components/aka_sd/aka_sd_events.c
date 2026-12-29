#include "aka_sd_priv.h"
#include "esp_event.h"
#include "esp_log.h"

void aka_sd_post(aka_event_id_t id, esp_err_t err)
{
    const aka_event_sd_t payload = {.err = err};
    // No wait: this runs inside file reads, which must not stall on a full queue.
    esp_err_t rc = esp_event_post(AKA_EVENT, id, &payload, sizeof(payload), 0);
    if (rc != ESP_OK) {
        ESP_LOGW(AKA_SD_TAG, "event %d not posted rc=%s", (int)id, esp_err_to_name(rc));
    }
}
