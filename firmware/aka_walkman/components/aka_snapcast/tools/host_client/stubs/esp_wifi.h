// Host stand-in: the one event that the client listens for, which never comes.
#pragma once

#include "esp_event_base.h"

static const esp_event_base_t WIFI_EVENT = "WIFI_EVENT";

#define WIFI_EVENT_STA_DISCONNECTED 5
