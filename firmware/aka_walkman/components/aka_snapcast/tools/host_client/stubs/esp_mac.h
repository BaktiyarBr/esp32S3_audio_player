// A made-up, locally administered address.
#pragma once

#include <stdint.h>
#include <string.h>

#include "esp_err.h"

#define ESP_MAC_WIFI_STA 0

static inline esp_err_t esp_read_mac(uint8_t *mac, int type)
{
    (void)type;
    memcpy(mac, (const uint8_t[6]){2, 0, 0, 0, 0x43, 1}, 6);
    return ESP_OK;
}
