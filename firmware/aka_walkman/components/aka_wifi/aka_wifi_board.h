// What the board's own files of aka_wifi share. Nothing here is built on the
// host.
#pragma once

#include "esp_err.h"
#include "esp_netif.h"

// Takes over the results of a finished scan (aka_wifi_driver.c).
void aka_wifi_driver_collect(void);

// The portal of the access point: web page and name server (aka_wifi_portal_server.c).
// `announce` before the access point starts, `start` once it has.
void aka_wifi_portal_announce(esp_netif_t *ap);
esp_err_t aka_wifi_portal_start(void);
void aka_wifi_portal_stop(void);
