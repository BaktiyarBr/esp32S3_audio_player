// Wi-Fi for other components: ask for it, and it is on until given back.
//
//   static esp_err_t radio_start(void) { return aka_wifi_acquire("radio"); }
//   static esp_err_t radio_stop(void)  { aka_wifi_release("radio"); return ESP_OK; }
//
// and list aka_wifi in PRIV_REQUIRES. A network mode takes its hold in start_fn
// and gives it back in stop_fn; a background job does the same around its work.
// AKA_EVENT_WIFI_UP, AKA_EVENT_WIFI_DOWN and AKA_EVENT_TIME_SYNCED
// (aka_events.h) tell what happens. All calls may come from any task and return
// at once. A build without CONFIG_AKA_WIFI has none of this.
#pragma once

#include <stdbool.h>

#include "esp_err.h"

// `reason` is a short name of the caller, at most 15 characters. Wi-Fi is on
// while anyone holds it; the same reason may hold it more than once.
// ESP_ERR_INVALID_ARG: no or too long a reason. ESP_ERR_NO_MEM: Wi-Fi's own
// task could not be told. At most 8 different reasons hold it at once; one more
// is logged and ignored.
esp_err_t aka_wifi_acquire(const char *reason);
esp_err_t aka_wifi_release(const char *reason);

// Joined to a network with an address.
bool aka_wifi_is_up(void);

// Around a stream: modem sleep is off while anyone streams. Calls are counted.
void aka_wifi_streaming(bool on);
