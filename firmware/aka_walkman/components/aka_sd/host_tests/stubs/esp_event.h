// Host stand-in for esp_event.h: keeps what was posted (fake_events.c).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event_base.h"

esp_err_t esp_event_post(esp_event_base_t base, int32_t id, const void *data, size_t size,
                         uint32_t ticks);

int fake_event_count(int32_t id);
esp_err_t fake_event_last_err(int32_t id); // ESP_FAIL if none was posted
void fake_events_reset(void);
