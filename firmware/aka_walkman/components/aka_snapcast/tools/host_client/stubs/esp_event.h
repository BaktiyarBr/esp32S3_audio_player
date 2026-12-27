#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "esp_event_base.h"

typedef void (*esp_event_handler_t)(void *arg, esp_event_base_t base, int32_t id, void *data);

static inline esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id,
                                                   esp_event_handler_t handler, void *arg)
{
    (void)base;
    (void)id;
    (void)handler;
    (void)arg;
    return ESP_OK;
}

static inline esp_err_t esp_event_handler_unregister(esp_event_base_t base, int32_t id,
                                                     esp_event_handler_t handler)
{
    (void)base;
    (void)id;
    (void)handler;
    return ESP_OK;
}
